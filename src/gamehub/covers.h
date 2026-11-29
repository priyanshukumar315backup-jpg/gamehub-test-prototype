#ifndef GAMEHUB_COVERS_H
#define GAMEHUB_COVERS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    GH_COVER_CACHE_SLOTS = 10, // Strictly within 8-12 GPU texture LRU limit
    GH_COVER_MAX_WIDTH = 256,
    GH_COVER_MAX_HEIGHT = 384,
    GH_COVER_MAX_FILE_BYTES = 2 * 1024 * 1024, // 2 MiB hard upper bound for cover files
    GH_COVER_KEY_LEN = 32,
};

typedef struct {
    bool used;
    bool loaded_ok;
    char key[GH_COVER_KEY_LEN];
    uint32_t width;
    uint32_t height;
    uint64_t last_used_tick;
    int32_t gpu_slot_index; // Index into GPU texture array on Xbox 360
} CoverLruSlot;

typedef struct {
    CoverLruSlot slots[GH_COVER_CACHE_SLOTS];
    uint64_t tick;
    uint32_t hits;
    uint32_t misses;
    uint32_t evictions;
} CoverLruCache;

// Pure host-testable LRU cache helpers (zero GPU dependency)
void gh_cover_lru_init(CoverLruCache *cache);
int32_t gh_cover_lru_find(CoverLruCache *cache, const char *key);
int32_t gh_cover_lru_select_slot(const CoverLruCache *cache, bool *would_evict);
void gh_cover_lru_commit_slot(CoverLruCache *cache, int32_t slot, const char *key, bool is_eviction);
int32_t gh_cover_lru_acquire_slot(CoverLruCache *cache, const char *key, bool *was_evicted);

// Pure host-testable read-only image decoder (24/32-bit uncompressed BMP and TGA).
// Decodes into caller-provided uint32_t ARGB8888 words (0xAARRGGBB).
bool gh_cover_decode_file_readonly(const char *path,
                                   uint32_t *out_argb,
                                   size_t max_pixels,
                                   uint32_t *out_w,
                                   uint32_t *out_h);

// Resolves a local USB/game cover path for a title (strictly read-only).
bool gh_cover_find_local_path(uint32_t title_id,
                              const char *game_path,
                              char *out_path,
                              size_t out_size);

// Xbox 360 GPU cover renderer lifecycle (xsdk_shader_* + xsdk_texture_*).
bool gh_covers_gpu_open(void);
void gh_covers_gpu_close(void);
void gh_covers_cache_clear(void);

// Attempts to draw cover art inside pixel rectangle (x, y, w, h) on screen (screen_w x screen_h).
// Returns true if a real cover texture was drawn, or false if missing (caller draws placeholder).
bool gh_covers_draw(uint32_t title_id,
                    const char *game_path,
                    int32_t x,
                    int32_t y,
                    int32_t w,
                    int32_t h,
                    uint32_t screen_w,
                    uint32_t screen_h);

void gh_covers_get_stats(uint32_t *loaded_slots, uint32_t *hits, uint32_t *misses, uint32_t *evictions);

#endif // GAMEHUB_COVERS_H
