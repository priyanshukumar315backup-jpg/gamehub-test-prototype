#include "covers.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#ifndef GAMEHUB_HOST_TEST
#include "gamehub_shaders.h"
#include "xsdk/gpu.h"
#include "xsdk/log.h"
#include "xsdk/shader.h"
#include "xsdk/texture.h"
#endif

// Static BSS scratch buffer for decoded cover pixels (max 256x384x4 = 384 KiB, off the 1 MB stack).
#ifndef GAMEHUB_HOST_TEST
static uint32_t g_decode_pixels[GH_COVER_MAX_WIDTH * GH_COVER_MAX_HEIGHT];
#endif
static CoverLruCache g_lru;

static uint16_t read_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read_le32(const uint8_t *p)
{
    return ((uint32_t)p[0])       |
           ((uint32_t)p[1] << 8)  |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static bool file_exists_readonly(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) {
        return false;
    }
    return S_ISREG(st.st_mode);
}

void gh_cover_lru_init(CoverLruCache *cache)
{
    memset(cache, 0, sizeof(*cache));
    for (int i = 0; i < GH_COVER_CACHE_SLOTS; i++) {
        cache->slots[i].gpu_slot_index = i;
    }
}

int32_t gh_cover_lru_find(CoverLruCache *cache, const char *key)
{
    for (int32_t i = 0; i < GH_COVER_CACHE_SLOTS; i++) {
        if (cache->slots[i].used && strcmp(cache->slots[i].key, key) == 0) {
            cache->slots[i].last_used_tick = ++cache->tick;
            cache->hits++;
            return i;
        }
    }
    return -1;
}

int32_t gh_cover_lru_select_slot(const CoverLruCache *cache, bool *would_evict)
{
    if (would_evict != NULL) {
        *would_evict = false;
    }
    for (int32_t i = 0; i < GH_COVER_CACHE_SLOTS; i++) {
        if (!cache->slots[i].used) {
            return i;
        }
    }

    int32_t victim = 0;
    uint64_t oldest = cache->slots[0].last_used_tick;
    for (int32_t i = 1; i < GH_COVER_CACHE_SLOTS; i++) {
        if (cache->slots[i].last_used_tick < oldest) {
            oldest = cache->slots[i].last_used_tick;
            victim = i;
        }
    }
    if (would_evict != NULL) {
        *would_evict = true;
    }
    return victim;
}

void gh_cover_lru_commit_slot(CoverLruCache *cache, int32_t slot, const char *key, bool is_eviction)
{
    if (slot < 0 || slot >= GH_COVER_CACHE_SLOTS) {
        return;
    }
    cache->misses++;
    if (is_eviction) {
        cache->evictions++;
    }
    CoverLruSlot *s = &cache->slots[slot];
    s->used = true;
    s->loaded_ok = false;
    s->width = 0u;
    s->height = 0u;
    snprintf(s->key, sizeof(s->key), "%s", key);
    s->last_used_tick = ++cache->tick;
}

int32_t gh_cover_lru_acquire_slot(CoverLruCache *cache, const char *key, bool *was_evicted)
{
    bool will_evict = false;
    const int32_t slot = gh_cover_lru_select_slot(cache, &will_evict);
    if (was_evicted != NULL) {
        *was_evicted = will_evict;
    }
    gh_cover_lru_commit_slot(cache, slot, key, will_evict);
    return slot;
}

static bool decode_bmp_fp(FILE *fp, uint64_t file_size, uint32_t *out_argb, size_t max_pixels,
                          uint32_t *out_w, uint32_t *out_h)
{
    if (file_size < 54ULL || file_size > (uint64_t)GH_COVER_MAX_FILE_BYTES) {
        return false;
    }
    uint8_t hdr[54];
    if (fread(hdr, 1, sizeof(hdr), fp) != sizeof(hdr)) {
        return false;
    }
    if (hdr[0] != 'B' || hdr[1] != 'M') {
        return false;
    }

    const uint32_t data_off = read_le32(&hdr[10]);
    const uint32_t dib_size = read_le32(&hdr[14]);
    const int32_t raw_w = (int32_t)read_le32(&hdr[18]);
    const int32_t raw_h = (int32_t)read_le32(&hdr[22]);
    const uint16_t planes = read_le16(&hdr[26]);
    const uint16_t bpp = read_le16(&hdr[28]);
    const uint32_t compression = read_le32(&hdr[30]);

    if (dib_size < 40u || planes != 1u || compression != 0u || (bpp != 24u && bpp != 32u)) {
        return false;
    }
    if (raw_w <= 0 || raw_h == 0 || raw_h == INT32_MIN) {
        return false;
    }
    const bool top_down = (raw_h < 0);
    const uint32_t w = (uint32_t)raw_w;
    const uint32_t h = (uint32_t)(top_down ? -raw_h : raw_h);

    if (w > GH_COVER_MAX_WIDTH || h > GH_COVER_MAX_HEIGHT) {
        return false;
    }
    const uint64_t total_pixels = (uint64_t)w * (uint64_t)h;
    if (total_pixels == 0ULL || total_pixels > (uint64_t)max_pixels) {
        return false;
    }

    const uint32_t bytes_per_px = (uint32_t)(bpp / 8u);
    const uint64_t raw_row_bytes = (uint64_t)w * (uint64_t)bytes_per_px;
    const uint64_t row_stride64 = (raw_row_bytes + 3ULL) & ~3ULL;
    static uint8_t row_buf[GH_COVER_MAX_WIDTH * 4 + 4];
    if (row_stride64 == 0ULL || row_stride64 > sizeof(row_buf)) {
        return false;
    }

    const uint64_t pixel_bytes = row_stride64 * (uint64_t)h;
    if (data_off < 54u ||
        (uint64_t)data_off > file_size ||
        file_size - (uint64_t)data_off < pixel_bytes) {
        return false;
    }
    if (fseek(fp, (long)data_off, SEEK_SET) != 0) {
        return false;
    }

    const size_t row_stride = (size_t)row_stride64;
    for (uint32_t y = 0; y < h; y++) {
        if (fread(row_buf, 1, row_stride, fp) != row_stride) {
            return false;
        }
        const uint32_t dst_y = top_down ? y : (h - 1u - y);
        uint32_t *dst_row = &out_argb[dst_y * w];
        for (uint32_t x = 0; x < w; x++) {
            const uint8_t b = row_buf[x * bytes_per_px + 0u];
            const uint8_t g = row_buf[x * bytes_per_px + 1u];
            const uint8_t r = row_buf[x * bytes_per_px + 2u];
            const uint8_t a = (bytes_per_px == 4u) ? row_buf[x * bytes_per_px + 3u] : 0xFFu;
            // Packed 32-bit ARGB word (0xAARRGGBB -> big-endian bytes [A,R,G,B] on Xbox 360 PowerPC).
            dst_row[x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }

    *out_w = w;
    *out_h = h;
    return true;
}

static bool decode_tga_fp(FILE *fp, uint64_t file_size, uint32_t *out_argb, size_t max_pixels,
                          uint32_t *out_w, uint32_t *out_h)
{
    if (file_size < 18ULL || file_size > (uint64_t)GH_COVER_MAX_FILE_BYTES) {
        return false;
    }
    uint8_t hdr[18];
    if (fread(hdr, 1, sizeof(hdr), fp) != sizeof(hdr)) {
        return false;
    }
    const uint8_t id_len = hdr[0];
    const uint8_t color_map = hdr[1];
    const uint8_t img_type = hdr[2];
    const uint16_t w = read_le16(&hdr[12]);
    const uint16_t h = read_le16(&hdr[14]);
    const uint8_t bpp = hdr[16];
    const uint8_t desc = hdr[17];

    // Uncompressed true-color TGA (type 2), 24 or 32 bpp
    if (color_map != 0u || img_type != 2u || (bpp != 24u && bpp != 32u)) {
        return false;
    }
    if (w == 0u || h == 0u || w > GH_COVER_MAX_WIDTH || h > GH_COVER_MAX_HEIGHT) {
        return false;
    }
    const uint64_t total_pixels = (uint64_t)w * (uint64_t)h;
    if (total_pixels > (uint64_t)max_pixels) {
        return false;
    }

    const uint32_t bytes_per_px = (uint32_t)(bpp / 8u);
    const uint64_t row_bytes64 = (uint64_t)w * (uint64_t)bytes_per_px;
    static uint8_t row_buf[GH_COVER_MAX_WIDTH * 4];
    if (row_bytes64 == 0ULL || row_bytes64 > sizeof(row_buf)) {
        return false;
    }

    const uint64_t data_off = 18ULL + (uint64_t)id_len;
    const uint64_t pixel_bytes = row_bytes64 * (uint64_t)h;
    if (data_off > file_size || file_size - data_off < pixel_bytes) {
        return false;
    }
    if (id_len > 0u && fseek(fp, (long)id_len, SEEK_CUR) != 0) {
        return false;
    }

    const bool top_down = (desc & 0x20u) != 0u;
    const size_t row_bytes = (size_t)row_bytes64;
    for (uint32_t y = 0; y < h; y++) {
        if (fread(row_buf, 1, row_bytes, fp) != row_bytes) {
            return false;
        }
        const uint32_t dst_y = top_down ? y : ((uint32_t)h - 1u - y);
        uint32_t *dst_row = &out_argb[dst_y * w];
        for (uint32_t x = 0; x < w; x++) {
            const uint8_t b = row_buf[x * bytes_per_px + 0u];
            const uint8_t g = row_buf[x * bytes_per_px + 1u];
            const uint8_t r = row_buf[x * bytes_per_px + 2u];
            const uint8_t a = (bytes_per_px == 4u) ? row_buf[x * bytes_per_px + 3u] : 0xFFu;
            dst_row[x] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }
    }

    *out_w = w;
    *out_h = h;
    return true;
}

bool gh_cover_decode_file_readonly(const char *path,
                                   uint32_t *out_argb,
                                   size_t max_pixels,
                                   uint32_t *out_w,
                                   uint32_t *out_h)
{
    if (path == NULL || out_argb == NULL || out_w == NULL || out_h == NULL || max_pixels == 0) {
        return false;
    }
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return false;
    }

    if (fseek(fp, 0L, SEEK_END) != 0) {
        fclose(fp);
        return false;
    }
    const long raw_size = ftell(fp);
    if (raw_size < 18L || (uint64_t)raw_size > (uint64_t)GH_COVER_MAX_FILE_BYTES) {
        fclose(fp);
        return false;
    }
    const uint64_t file_size = (uint64_t)raw_size;
    if (fseek(fp, 0L, SEEK_SET) != 0) {
        fclose(fp);
        return false;
    }

    bool ok = decode_bmp_fp(fp, file_size, out_argb, max_pixels, out_w, out_h);
    if (!ok) {
        rewind(fp);
        ok = decode_tga_fp(fp, file_size, out_argb, max_pixels, out_w, out_h);
    }
    fclose(fp);
    return ok;
}

bool gh_cover_find_local_path(uint32_t title_id,
                              const char *game_path,
                              char *out_path,
                              size_t out_size)
{
    if (out_path == NULL || out_size == 0) {
        return false;
    }
    out_path[0] = '\0';

    if (title_id != 0u) {
        static const char *k_roots[] = {
            "usb0:/GameHub/covers",
            "game:/covers",
        };
        static const char *k_exts[] = { "bmp", "tga" };
        for (size_t r = 0; r < sizeof(k_roots) / sizeof(k_roots[0]); r++) {
            for (size_t e = 0; e < sizeof(k_exts) / sizeof(k_exts[0]); e++) {
                snprintf(out_path, out_size, "%s/%08X.%s", k_roots[r], (unsigned)title_id, k_exts[e]);
                if (file_exists_readonly(out_path)) {
                    return true;
                }
            }
        }
    }

    // Check alongside extracted XEX folder (e.g., cover.bmp / icon.bmp / cover.tga)
    if (game_path != NULL && game_path[0] != '\0') {
        const char *slash = strrchr(game_path, '/');
        if (slash != NULL) {
            const size_t dir_len = (size_t)(slash - game_path);
            if (dir_len + 16u < out_size) {
                static const char *k_local_names[] = { "cover.bmp", "icon.bmp", "cover.tga" };
                for (size_t i = 0; i < sizeof(k_local_names) / sizeof(k_local_names[0]); i++) {
                    memcpy(out_path, game_path, dir_len);
                    snprintf(out_path + dir_len, out_size - dir_len, "/%s", k_local_names[i]);
                    if (file_exists_readonly(out_path)) {
                        return true;
                    }
                }
            }
        }
    }

    out_path[0] = '\0';
    return false;
}

void gh_covers_get_stats(uint32_t *loaded_slots, uint32_t *hits, uint32_t *misses, uint32_t *evictions)
{
    uint32_t loaded = 0;
    for (int i = 0; i < GH_COVER_CACHE_SLOTS; i++) {
        if (g_lru.slots[i].used && g_lru.slots[i].loaded_ok) {
            loaded++;
        }
    }
    if (loaded_slots != NULL) { *loaded_slots = loaded; }
    if (hits != NULL)         { *hits = g_lru.hits; }
    if (misses != NULL)       { *misses = g_lru.misses; }
    if (evictions != NULL)    { *evictions = g_lru.evictions; }
}

#ifndef GAMEHUB_HOST_TEST

typedef struct {
    float x, y, z;
    float u, v;
} CoverVertex;

static struct {
    bool open;
    XsdkShader vs;
    XsdkShader ps;
    XsdkSamplerState sampler;
    volatile uint32_t *vertices;
    volatile uint32_t *indices;
    XsdkTexture textures[GH_COVER_CACHE_SLOTS];
    bool texture_allocated[GH_COVER_CACHE_SLOTS];
} g_gpu_covers;

bool gh_covers_gpu_open(void)
{
    memset(&g_gpu_covers, 0, sizeof(g_gpu_covers));
    gh_cover_lru_init(&g_lru);

    NTSTATUS st = xsdk_shader_load(&g_gpu_covers.vs, cover_vert.container, cover_vert.container_bytes);
    if (!NT_SUCCESS(st)) {
        xsdk_log_write("gamehub: cover vertex shader load failed: 0x%08X", (unsigned)st);
        return false;
    }
    st = xsdk_shader_load(&g_gpu_covers.ps, cover_frag.container, cover_frag.container_bytes);
    if (!NT_SUCCESS(st)) {
        xsdk_log_write("gamehub: cover pixel shader load failed: 0x%08X", (unsigned)st);
        xsdk_shader_free(&g_gpu_covers.vs);
        return false;
    }

    static const XsdkVertexElement layout[2] = {
        { .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT3, .offset_bytes = 0 },
        { .usage = XSDK_USAGE_TEXCOORD, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 12 },
    };
    const uint32_t strides[1] = { sizeof(CoverVertex) };
    xsdk_shader_set_vertex_layout(&g_gpu_covers.vs, layout, 2u, strides);

    // Unit quad (0..1, 0..1)
    static const CoverVertex quad_verts[4] = {
        { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
        { 1.0f, 0.0f, 0.0f, 1.0f, 0.0f },
        { 1.0f, 1.0f, 0.0f, 1.0f, 1.0f },
        { 0.0f, 1.0f, 0.0f, 0.0f, 1.0f },
    };
    static const uint16_t quad_indices[6] = { 0, 1, 2, 0, 2, 3 };

    g_gpu_covers.vertices = xsdk_gpu_alloc(sizeof(quad_verts));
    g_gpu_covers.indices = xsdk_gpu_alloc(sizeof(quad_indices));
    if (g_gpu_covers.vertices == NULL || g_gpu_covers.indices == NULL) {
        xsdk_log_write("gamehub: cover quad GPU alloc failed");
        gh_covers_gpu_close();
        return false;
    }

    memcpy((void *)g_gpu_covers.vertices, quad_verts, sizeof(quad_verts));
    memcpy((void *)g_gpu_covers.indices, quad_indices, sizeof(quad_indices));
    xsdk_gpu_invalidate(xsdk_gpu_address(g_gpu_covers.vertices), sizeof(quad_verts));
    xsdk_gpu_invalidate(xsdk_gpu_address(g_gpu_covers.indices), sizeof(quad_indices));

    XsdkSampler sampler = {
        .mag_filter = XSDK_FILTER_LINEAR,
        .min_filter = XSDK_FILTER_LINEAR,
        .mip_filter = XSDK_FILTER_POINT,
        .address_u = XSDK_ADDRESS_CLAMP,
        .address_v = XSDK_ADDRESS_CLAMP,
    };
    xsdk_texture_sampler_state(&g_gpu_covers.sampler, &sampler);

    g_gpu_covers.open = true;
    xsdk_log_write("gamehub: cover GPU renderer ready (LRU cap=%d slots)", GH_COVER_CACHE_SLOTS);
    return true;
}

void gh_covers_cache_clear(void)
{
    bool any_allocated = false;
    for (int i = 0; i < GH_COVER_CACHE_SLOTS; i++) {
        if (g_gpu_covers.texture_allocated[i]) {
            any_allocated = true;
            break;
        }
    }
    if (any_allocated) {
        const NTSTATUS wait_st = xsdk_gpu_wait(xsdk_gpu_fence(), 500u);
        if (!NT_SUCCESS(wait_st)) {
            // Never free textures while GPU may still be sampling them.
            xsdk_log_write("gamehub: cover cache clear aborted; GPU fence wait failed: 0x%08X",
                           (unsigned)wait_st);
            return;
        }
        for (int i = 0; i < GH_COVER_CACHE_SLOTS; i++) {
            if (g_gpu_covers.texture_allocated[i]) {
                xsdk_texture_free(&g_gpu_covers.textures[i]);
                g_gpu_covers.texture_allocated[i] = false;
            }
        }
    }
    gh_cover_lru_init(&g_lru);
}

void gh_covers_gpu_close(void)
{
    gh_covers_cache_clear();
    if (g_gpu_covers.indices != NULL) {
        xsdk_gpu_free(g_gpu_covers.indices);
        g_gpu_covers.indices = NULL;
    }
    if (g_gpu_covers.vertices != NULL) {
        xsdk_gpu_free(g_gpu_covers.vertices);
        g_gpu_covers.vertices = NULL;
    }
    if (g_gpu_covers.open) {
        xsdk_shader_free(&g_gpu_covers.ps);
        xsdk_shader_free(&g_gpu_covers.vs);
    }
    g_gpu_covers.open = false;
}

bool gh_covers_draw(uint32_t title_id,
                    const char *game_path,
                    int32_t x,
                    int32_t y,
                    int32_t w,
                    int32_t h,
                    uint32_t screen_w,
                    uint32_t screen_h)
{
    if (!g_gpu_covers.open || w <= 0 || h <= 0 || screen_w == 0u || screen_h == 0u) {
        return false;
    }

    char key[GH_COVER_KEY_LEN];
    if (title_id != 0u) {
        snprintf(key, sizeof(key), "%08X", (unsigned)title_id);
    } else if (game_path != NULL) {
        // Simple FNV-1a 32-bit hash of path for XEX without Title ID
        uint32_t hash = 2166136261u;
        for (const char *p = game_path; *p != '\0'; p++) {
            hash ^= (uint8_t)*p;
            hash *= 16777619u;
        }
        snprintf(key, sizeof(key), "P%08X", (unsigned)hash);
    } else {
        return false;
    }

    int32_t slot = gh_cover_lru_find(&g_lru, key);
    if (slot < 0) {
        bool would_evict = false;
        slot = gh_cover_lru_select_slot(&g_lru, &would_evict);
        if (g_gpu_covers.texture_allocated[slot]) {
            // Check GPU fence wait result BEFORE freeing or evicting an in-use texture.
            const NTSTATUS wait_st = xsdk_gpu_wait(xsdk_gpu_fence(), 500u);
            if (!NT_SUCCESS(wait_st)) {
                xsdk_log_write("gamehub: cover LRU eviction aborted; GPU fence wait failed: 0x%08X",
                               (unsigned)wait_st);
                return false;
            }
            xsdk_texture_free(&g_gpu_covers.textures[slot]);
            g_gpu_covers.texture_allocated[slot] = false;
        }
        gh_cover_lru_commit_slot(&g_lru, slot, key, would_evict);

        char cover_path[256];
        uint32_t img_w = 0;
        uint32_t img_h = 0;
        if (gh_cover_find_local_path(title_id, game_path, cover_path, sizeof(cover_path)) &&
            gh_cover_decode_file_readonly(cover_path, g_decode_pixels,
                                          GH_COVER_MAX_WIDTH * GH_COVER_MAX_HEIGHT, &img_w, &img_h)) {
            const NTSTATUS create_st = xsdk_texture_create(&g_gpu_covers.textures[slot], XSDK_FORMAT_A8R8G8B8,
                                                           img_w, img_h, 1u, true);
            if (NT_SUCCESS(create_st)) {
                const NTSTATUS upload_st = xsdk_texture_upload(&g_gpu_covers.textures[slot], 0u,
                                                               g_decode_pixels, img_w * 4u);
                if (NT_SUCCESS(upload_st)) {
                    xsdk_gpu_invalidate(g_gpu_covers.textures[slot].address,
                                        g_gpu_covers.textures[slot].size_bytes);
                    g_gpu_covers.texture_allocated[slot] = true;
                    g_lru.slots[slot].width = img_w;
                    g_lru.slots[slot].height = img_h;
                    g_lru.slots[slot].loaded_ok = true;
                } else {
                    xsdk_log_write("gamehub: cover texture upload failed: 0x%08X", (unsigned)upload_st);
                    xsdk_texture_free(&g_gpu_covers.textures[slot]);
                }
            } else {
                xsdk_log_write("gamehub: cover texture create failed: 0x%08X", (unsigned)create_st);
            }
        }
    }

    if (!g_lru.slots[slot].loaded_ok || !g_gpu_covers.texture_allocated[slot]) {
        return false;
    }

    // Convert pixel rect to NDC (-1..+1, top-down Y flipped)
    const float x_ndc = ((2.0f * (float)x) / (float)screen_w) - 1.0f;
    const float y_ndc = 1.0f - ((2.0f * (float)y) / (float)screen_h);
    const float w_ndc = (2.0f * (float)w) / (float)screen_w;
    const float h_ndc = -((2.0f * (float)h) / (float)screen_h);
    const float push_rect[4] = { x_ndc, y_ndc, w_ndc, h_ndc };

    xsdk_gpu_set_shaders(&g_gpu_covers.vs, &g_gpu_covers.ps);
    xsdk_built_shader_set_literals(&cover_vert);
    xsdk_built_shader_set_literals(&cover_frag);
    xsdk_gpu_set_vertex_constants(COVER_VERT_PUSH, push_rect, COVER_VERT_PUSH_REGISTERS);
    xsdk_gpu_set_texture(COVER_FRAG_SAMPLER_0_0, &g_gpu_covers.textures[slot], &g_gpu_covers.sampler);
    xsdk_gpu_set_vertices(0u, xsdk_gpu_address(g_gpu_covers.vertices), sizeof(CoverVertex) * 4u);
    xsdk_gpu_draw_indexed(XSDK_PRIMITIVE_TRIANGLE_LIST, xsdk_gpu_address(g_gpu_covers.indices), 6u, false);
    return true;
}

#else

bool gh_covers_gpu_open(void) { gh_cover_lru_init(&g_lru); return true; }
void gh_covers_gpu_close(void) {}
void gh_covers_cache_clear(void) { gh_cover_lru_init(&g_lru); }
bool gh_covers_draw(uint32_t title_id, const char *game_path, int32_t x, int32_t y,
                    int32_t w, int32_t h, uint32_t screen_w, uint32_t screen_h)
{
    (void)title_id; (void)game_path; (void)x; (void)y; (void)w; (void)h; (void)screen_w; (void)screen_h;
    return false;
}

#endif // GAMEHUB_HOST_TEST
