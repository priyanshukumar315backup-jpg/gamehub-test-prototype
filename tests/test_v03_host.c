// Host unit test suite for GameHub v0.3-dev (Stage A + Stage B).
// NOTE: Host tests validate parser/decoder/LRU/policy logic on x86-64 Linux only.
// They are NOT a substitute for real Xbox 360 powerpc-xsdk-elf builds or hardware testing.

#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "covers.h"
#include "log_view.h"
#include "net_catalog.h"
#include "xex_meta.h"

static void write_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8)  & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static void write_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void write_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void write_file_bytes(const char *path, const void *data, size_t len)
{
    FILE *fp = fopen(path, "wb");
    assert(fp != NULL);
    assert(fwrite(data, 1, len, fp) == len);
    fclose(fp);
}

// Helper that writes a realistic XEX2 fixed 24-byte header matching Xbox 360 layout:
// +0x00 "XEX2", +0x04 module_flags, +0x08 pe_data_offset, +0x0C reserved(0),
// +0x10 security_info_offset, +0x14 opt_count.
static void init_xex2_header(uint8_t *buf, uint32_t pe_off, uint32_t sec_off, uint32_t opt_count)
{
    memcpy(&buf[0], "XEX2", 4);
    write_be32(&buf[4], 0x00000001u); // Title module
    write_be32(&buf[8], pe_off);
    write_be32(&buf[12], 0u);         // reserved = 0
    write_be32(&buf[16], sec_off);
    write_be32(&buf[20], opt_count);
}

static void test_xex2_valid_execution_info(const char *real_xex_path)
{
    // Realistic 256-byte XEX2 layout:
    // 24B base header + 2 optional headers (16B) -> opt_table_end = 40 (0x28)
    // security_info_offset = 0x40, Execution Info (24B) at 0x60, pe_data_offset = 0x80
    uint8_t buf[256];
    memset(buf, 0, sizeof(buf));
    init_xex2_header(buf, 0x80u, 0x40u, 2u);
    write_be32(&buf[24], 0x00010100u); // Entry point (inline value)
    write_be32(&buf[28], 0x82000000u);
    write_be32(&buf[32], 0x00040006u); // Execution Info (24 bytes at offset 0x60)
    write_be32(&buf[36], 0x60u);

    // Full 24-byte XEX2 Execution Info structure at 0x60
    write_be32(&buf[0x60], 0x11223344u); // media_id
    write_be32(&buf[0x64], 0x12000503u); // version: 1.2.5.3
    write_be32(&buf[0x68], 0x10000000u); // base_version
    write_be32(&buf[0x6C], 0x545407F2u); // title_id
    buf[0x70] = 0x00u;                   // platform
    buf[0x71] = 0x00u;                   // executable_type
    buf[0x72] = 0x01u;                   // disc_number
    buf[0x73] = 0x02u;                   // disc_count
    write_be32(&buf[0x74], 0x545407F2u); // savegame_id

    const char *p = "/tmp/test_xex2_valid.xex";
    write_file_bytes(p, buf, sizeof(buf));

    XexMetadata meta;
    assert(gh_xex_parse_metadata_readonly(p, &meta));
    assert(meta.is_valid_xex2);
    assert(meta.has_execution_info);
    assert(meta.media_id == 0x11223344u);
    assert(meta.version == 0x12000503u);
    assert(meta.base_version == 0x10000000u);
    assert(meta.title_id == 0x545407F2u);
    assert(meta.disc_number == 1u && meta.disc_count == 2u);
    assert(meta.savegame_id == 0x545407F2u);

    char tid_s[16], ver_s[24];
    gh_format_title_id(meta.title_id, tid_s, sizeof(tid_s));
    gh_xex_format_version(meta.version, ver_s, sizeof(ver_s));
    assert(strcmp(tid_s, "545407F2") == 0);
    assert(strcmp(ver_s, "1.2.5.3") == 0);
    remove(p);

    if (real_xex_path != NULL) {
        assert(gh_xex_parse_metadata_readonly(real_xex_path, &meta));
        assert(meta.is_valid_xex2);
        assert(meta.has_execution_info);
        assert(meta.title_id == 0x5853444Bu); // Real xsdk build/gamehub.xex TID "XSDK"
        assert(meta.disc_number == 1u && meta.disc_count == 1u);
        printf("PASS: test_xex2_valid_execution_info (synthetic 24B + real %s -> TID %08X)\n",
               real_xex_path, (unsigned)meta.title_id);
    } else {
        printf("PASS: test_xex2_valid_execution_info (synthetic 24B Execution Info)\n");
    }
}

static void test_xex2_missing_and_invalid_cases(void)
{
    XexMetadata meta;
    char tid_s[16], ver_s[24];

    // 1. Valid XEX2 with MISSING Execution Info -> Title ID & Version must be Unknown
    uint8_t no_exec[128];
    memset(no_exec, 0, sizeof(no_exec));
    init_xex2_header(no_exec, 0x60u, 0x30u, 1u);
    write_be32(&no_exec[24], 0x00010100u);
    write_be32(&no_exec[28], 0x82000000u);
    const char *p_no_exec = "/tmp/test_xex2_no_exec.xex";
    write_file_bytes(p_no_exec, no_exec, sizeof(no_exec));
    assert(gh_xex_parse_metadata_readonly(p_no_exec, &meta));
    assert(meta.is_valid_xex2 && !meta.has_execution_info);
    assert(meta.title_id == 0u && meta.version == 0u);
    gh_format_title_id(meta.title_id, tid_s, sizeof(tid_s));
    gh_xex_format_version(meta.version, ver_s, sizeof(ver_s));
    assert(strcmp(tid_s, "Unknown") == 0 && strcmp(ver_s, "Unknown") == 0);
    remove(p_no_exec);

    // 2. Truncated optional header table -> MUST return false (fail-closed)
    uint8_t trunc_opt[40];
    memset(trunc_opt, 0, sizeof(trunc_opt));
    init_xex2_header(trunc_opt, 0x100u, 0x80u, 8u); // Claims 8 opt headers (64B) in 40B file
    const char *p_trunc = "/tmp/test_xex2_trunc_opt.xex";
    write_file_bytes(p_trunc, trunc_opt, sizeof(trunc_opt));
    assert(!gh_xex_parse_metadata_readonly(p_trunc, &meta));
    assert(!meta.is_valid_xex2);
    remove(p_trunc);

    // 3. Invalid Execution Info offsets:
    //    (a) offset overlaps optional header table (< opt_table_end)
    //    (b) offset past pe_data_offset / near UINT32_MAX overflow
    //    (c) only 16 bytes left before pe_data_offset (truncated < 24 bytes)
    const uint32_t bad_offsets[3] = { 16u, 0xFFFFFFF8u, 0x70u };
    for (size_t i = 0; i < 3; i++) {
        uint8_t bad_exec[160];
        memset(bad_exec, 0, sizeof(bad_exec));
        init_xex2_header(bad_exec, 0x80u, 0x40u, 1u);
        write_be32(&bad_exec[24], 0x00040006u);
        write_be32(&bad_exec[28], bad_offsets[i]);
        const char *p_bad = "/tmp/test_xex2_bad_exec_off.xex";
        write_file_bytes(p_bad, bad_exec, sizeof(bad_exec));
        assert(gh_xex_parse_metadata_readonly(p_bad, &meta));
        assert(meta.is_valid_xex2);
        assert(!meta.has_execution_info);
        assert(meta.title_id == 0u && meta.version == 0u);
        remove(p_bad);
    }

    // 4. Invalid fixed header bounds: pe_data_offset > file_size or security_info_offset >= pe_data_offset
    uint8_t bad_hdr[128];
    memset(bad_hdr, 0, sizeof(bad_hdr));
    init_xex2_header(bad_hdr, 0x200u, 0x30u, 0u); // pe_data_offset past 128B EOF
    const char *p_hdr = "/tmp/test_xex2_bad_hdr.xex";
    write_file_bytes(p_hdr, bad_hdr, sizeof(bad_hdr));
    assert(!gh_xex_parse_metadata_readonly(p_hdr, &meta));

    init_xex2_header(bad_hdr, 0x60u, 0x60u, 0u); // security_info_offset == pe_data_offset (invalid)
    write_file_bytes(p_hdr, bad_hdr, sizeof(bad_hdr));
    assert(!gh_xex_parse_metadata_readonly(p_hdr, &meta));
    remove(p_hdr);

    printf("PASS: test_xex2_missing_and_invalid_cases (missing, truncated opt table, invalid exec offsets)\n");
}

static void test_cover_bmp_tga_and_lru(void)
{
    // 1. Valid 2x2 24-bit uncompressed BMP
    uint8_t bmp[54 + 16];
    memset(bmp, 0, sizeof(bmp));
    bmp[0] = 'B'; bmp[1] = 'M';
    write_le32(&bmp[2], sizeof(bmp));
    write_le32(&bmp[10], 54u);
    write_le32(&bmp[14], 40u);
    write_le32(&bmp[18], 2u);
    write_le32(&bmp[22], 2u);
    write_le16(&bmp[26], 1u);
    write_le16(&bmp[28], 24u);
    bmp[54] = 255; bmp[55] = 0;   bmp[56] = 0;   // Blue
    bmp[57] = 0;   bmp[58] = 255; bmp[59] = 0;   // Green
    bmp[62] = 0;   bmp[63] = 0;   bmp[64] = 255; // Red
    bmp[65] = 255; bmp[66] = 255; bmp[67] = 255; // White

    const char *bmp_path = "/tmp/test_cover_ok.bmp";
    write_file_bytes(bmp_path, bmp, sizeof(bmp));
    uint32_t px[16];
    uint32_t w = 0, h = 0;
    assert(gh_cover_decode_file_readonly(bmp_path, px, 16, &w, &h));
    assert(w == 2u && h == 2u);
    assert(px[0] == 0xFFFF0000u && px[1] == 0xFFFFFFFFu);
    assert(px[2] == 0xFF0000FFu && px[3] == 0xFF00FF00u);
    remove(bmp_path);

    // 2. Malformed BMP: INT32_MIN height (signed negation overflow), invalid data_off, truncated data
    uint8_t bad_bmp[54 + 16];
    memcpy(bad_bmp, bmp, sizeof(bmp));
    write_le32(&bad_bmp[22], 0x80000000u); // INT32_MIN height
    const char *p_bad_bmp = "/tmp/test_cover_bad.bmp";
    write_file_bytes(p_bad_bmp, bad_bmp, sizeof(bad_bmp));
    assert(!gh_cover_decode_file_readonly(p_bad_bmp, px, 16, &w, &h));

    memcpy(bad_bmp, bmp, sizeof(bmp));
    write_le32(&bad_bmp[10], 0xFFFFFF00u); // Invalid huge data_off
    write_file_bytes(p_bad_bmp, bad_bmp, sizeof(bad_bmp));
    assert(!gh_cover_decode_file_readonly(p_bad_bmp, px, 16, &w, &h));

    // Truncated BMP pixel data (claims 2x2 but file ends at 60 bytes)
    write_file_bytes(p_bad_bmp, bmp, 60);
    assert(!gh_cover_decode_file_readonly(p_bad_bmp, px, 16, &w, &h));

    // 3. Oversized dimensions BMP (> 256x384)
    memcpy(bad_bmp, bmp, sizeof(bmp));
    write_le32(&bad_bmp[18], 512u);
    write_le32(&bad_bmp[22], 512u);
    write_file_bytes(p_bad_bmp, bad_bmp, sizeof(bad_bmp));
    assert(!gh_cover_decode_file_readonly(p_bad_bmp, px, 16, &w, &h));
    remove(p_bad_bmp);

    // 4. Malformed & oversized TGA
    uint8_t bad_tga[32];
    memset(bad_tga, 0, sizeof(bad_tga));
    bad_tga[0] = 200u; // id_len exceeds file size
    bad_tga[2] = 2u;   // uncompressed true-color
    write_le16(&bad_tga[12], 2u);
    write_le16(&bad_tga[14], 2u);
    bad_tga[16] = 24u;
    const char *p_bad_tga = "/tmp/test_cover_bad.tga";
    write_file_bytes(p_bad_tga, bad_tga, sizeof(bad_tga));
    assert(!gh_cover_decode_file_readonly(p_bad_tga, px, 16, &w, &h));

    bad_tga[0] = 0u;
    write_le16(&bad_tga[12], 1024u); // oversized width
    write_le16(&bad_tga[14], 1024u); // oversized height
    write_file_bytes(p_bad_tga, bad_tga, sizeof(bad_tga));
    assert(!gh_cover_decode_file_readonly(p_bad_tga, px, 16, &w, &h));
    remove(p_bad_tga);

    // 5. Two-phase LRU select/commit & 10-slot eviction order
    CoverLruCache cache;
    gh_cover_lru_init(&cache);
    for (int i = 0; i < GH_COVER_CACHE_SLOTS; i++) {
        char key[16];
        snprintf(key, sizeof(key), "TID%02d", i);
        bool evicted = false;
        const int32_t slot = gh_cover_lru_acquire_slot(&cache, key, &evicted);
        assert(slot == i && !evicted);
    }
    // Touch TID00 (slot 0) so TID01 (slot 1) becomes the least-recently-used slot.
    assert(gh_cover_lru_find(&cache, "TID00") == 0);
    // Simulate aborted eviction: select_slot picks victim slot 1 (TID01) without committing,
    // so TID01 remains in slot 1.
    bool would_evict = false;
    const int32_t cand = gh_cover_lru_select_slot(&cache, &would_evict);
    assert(would_evict && cand == 1);
    // Calling find("TID01") both verifies TID01 was not evicted AND refreshes TID01's LRU tick,
    // which makes TID02 (slot 2) the new least-recently-used slot.
    assert(gh_cover_lru_find(&cache, "TID01") == 1);

    // Committing an eviction now must evict slot 2 (TID02), preserving TID00 and TID01.
    bool evicted = false;
    const int32_t slot = gh_cover_lru_acquire_slot(&cache, "TID_NEW", &evicted);
    assert(evicted && slot == 2);
    assert(gh_cover_lru_find(&cache, "TID00") == 0);
    assert(gh_cover_lru_find(&cache, "TID01") == 1);
    assert(gh_cover_lru_find(&cache, "TID02") == -1);
    assert(cache.evictions == 1u);

    printf("PASS: test_cover_bmp_tga_and_lru (BMP/TGA bounds, oversized, INT32_MIN, two-phase LRU)\n");
}

static void test_json_catalog_and_network_security(void)
{
    CatalogEntry entries[GH_MAX_CATALOG];

    // 1. Valid JSON with escaped strings -> entries MUST remain unverified (authorized_source == false)
    const char *escaped_json =
        "{\"version\":1,\"items\":["
        "{\"title\":\"Heretic \\\"360\\\" \\\\ Port\",\"category\":\"Homebrew\","
        "\"license\":\"GPL\\u0020v2\",\"source\":\"GitHub\","
        "\"url\":\"https://example.org/app.zip\",\"notes\":\"Line1\\nLine2\\tOK\"}"
        "]}";
    const uint32_t n = gh_net_parse_catalog_json(escaped_json, strlen(escaped_json), entries, GH_MAX_CATALOG);
    assert(n == 1u);
    assert(strcmp(entries[0].title, "Heretic \"360\" \\ Port") == 0);
    assert(strcmp(entries[0].license, "GPL v2") == 0);
    assert(!entries[0].authorized_source); // Unverified until signature/allowlist exists

    // 2. Reject Markdown / README containing "items" substring
    const char *md_doc = "# xsdk README\nSome text mentioning \"items\": [{\"title\":\"Fake\"}]\n";
    assert(gh_net_parse_catalog_json(md_doc, strlen(md_doc), entries, GH_MAX_CATALOG) == 0u);

    // 3. Reject invalid JSON escapes, unescaped control chars, trailing garbage, http:// URL
    const char *bad_esc = "{\"items\":[{\"title\":\"Bad\\x20Escape\"}]}";
    assert(gh_net_parse_catalog_json(bad_esc, strlen(bad_esc), entries, GH_MAX_CATALOG) == 0u);

    const char *bad_ctrl = "{\"items\":[{\"title\":\"Bad\nRawNewline\"}]}";
    assert(gh_net_parse_catalog_json(bad_ctrl, strlen(bad_ctrl), entries, GH_MAX_CATALOG) == 0u);

    const char *bad_trail = "{\"items\":[{\"title\":\"OK\"}]} GARBAGE";
    assert(gh_net_parse_catalog_json(bad_trail, strlen(bad_trail), entries, GH_MAX_CATALOG) == 0u);

    const char *bad_http = "{\"items\":[{\"title\":\"Insecure\",\"url\":\"http://example.org/a.zip\"}]}";
    assert(gh_net_parse_catalog_json(bad_http, strlen(bad_http), entries, GH_MAX_CATALOG) == 0u);

    // 3b. Reject duplicate "items" keys in root object
    const char *dup_items = "{\"items\":[{\"title\":\"A\"}],\"items\":[{\"title\":\"B\"}]}";
    assert(gh_net_parse_catalog_json(dup_items, strlen(dup_items), entries, GH_MAX_CATALOG) == 0u);

    // 3c. Strict RFC 8259 JSON number grammar: accept valid numbers, reject invalid ones
    const char *good_nums =
        "{\"a\":0,\"b\":-0,\"c\":42,\"d\":-12.34,\"e\":1e5,\"f\":1.5E-3,\"g\":2e+10,"
        "\"items\":[{\"title\":\"NumOK\"}]}";
    assert(gh_net_parse_catalog_json(good_nums, strlen(good_nums), entries, GH_MAX_CATALOG) == 1u);

    static const char *k_bad_nums[] = {
        "{\"v\":1-2,\"items\":[{\"title\":\"A\"}]}",
        "{\"v\":1..2,\"items\":[{\"title\":\"A\"}]}",
        "{\"v\":+1,\"items\":[{\"title\":\"A\"}]}",
        "{\"v\":01,\"items\":[{\"title\":\"A\"}]}",
        "{\"v\":1.,\"items\":[{\"title\":\"A\"}]}",
        "{\"v\":.5,\"items\":[{\"title\":\"A\"}]}",
        "{\"v\":1e,\"items\":[{\"title\":\"A\"}]}",
        "{\"v\":1e+,\"items\":[{\"title\":\"A\"}]}",
    };
    for (size_t i = 0; i < sizeof(k_bad_nums) / sizeof(k_bad_nums[0]); i++) {
        assert(gh_net_parse_catalog_json(k_bad_nums[i], strlen(k_bad_nums[i]), entries, GH_MAX_CATALOG) == 0u);
    }

    // 4. Oversized network response & multiplication overflow in callback
    static char resp_storage[GH_NET_MAX_RESP_BYTES + 1];
    NetRespBuffer rbuf = { .data = resp_storage, .cap = GH_NET_MAX_RESP_BYTES, .len = 0, .overflowed = false };
    char chunk[1024];
    memset(chunk, 'A', sizeof(chunk));
    // Fill exactly up to 64 KiB
    for (int i = 0; i < 64; i++) {
        assert(gh_net_resp_append(&rbuf, chunk, 1u, sizeof(chunk)) == sizeof(chunk));
    }
    assert(!rbuf.overflowed && rbuf.len == GH_NET_MAX_RESP_BYTES);
    // 1 extra byte must fail closed and set overflowed
    assert(gh_net_resp_append(&rbuf, "X", 1u, 1u) == 0u);
    assert(rbuf.overflowed);

    // Multiplication overflow check (size * nmemb > SIZE_MAX)
    NetRespBuffer mbuf = { .data = resp_storage, .cap = GH_NET_MAX_RESP_BYTES, .len = 0, .overflowed = false };
    assert(gh_net_resp_append(&mbuf, chunk, (SIZE_MAX / 2u) + 1u, 2u) == 0u);
    assert(mbuf.overflowed);

    // 5. HTTPS redirect & URL truncation policy
    assert(gh_net_redirect_policy_allows("https://example.org/catalog.json"));
    assert(!gh_net_redirect_policy_allows("http://example.org/catalog.json"));
    assert(!gh_net_redirect_policy_allows("file:///etc/passwd"));
    assert(!gh_net_redirect_policy_allows("ftp://example.org/catalog.json"));
    assert(!gh_net_redirect_policy_allows("https:///nohost"));
    assert(!gh_net_redirect_policy_allows("https://example.org/bad url"));

    char overlong_url[GH_NET_MAX_URL_LEN + 32];
    memcpy(overlong_url, "https://example.org/", 20);
    memset(overlong_url + 20, 'a', sizeof(overlong_url) - 21);
    overlong_url[sizeof(overlong_url) - 1] = '\0';
    assert(!gh_net_url_is_allowed_https(overlong_url, GH_NET_MAX_URL_LEN));

    printf("PASS: test_json_catalog_and_network_security (escapes, unverified, overflow, HTTPS redirect policy)\n");
}

static void test_log_viewer(void)
{
    const char *log_path = "/tmp/test_gamehub.log";
    FILE *fp = fopen(log_path, "wb");
    assert(fp != NULL);
    for (int i = 1; i <= 80; i++) {
        fprintf(fp, "line %02d: ok\n", i);
    }
    fclose(fp);

    LogViewerState view;
    assert(gh_log_view_load_readonly(&view, log_path));
    assert(view.loaded);
    assert(view.line_count == GH_LOG_VIEW_MAX_LINES);
    assert(strcmp(view.lines[0], "line 17: ok") == 0);
    assert(strcmp(view.lines[GH_LOG_VIEW_MAX_LINES - 1], "line 80: ok") == 0);
    remove(log_path);

    printf("PASS: test_log_viewer (tail %d of 80 lines read-only)\n", GH_LOG_VIEW_MAX_LINES);
}

int main(int argc, char **argv)
{
    const char *real_xex = (argc > 1) ? argv[1] : NULL;
    test_xex2_valid_execution_info(real_xex);
    test_xex2_missing_and_invalid_cases();
    test_cover_bmp_tga_and_lru();
    test_json_catalog_and_network_security();
    test_log_viewer();
    printf("ALL V0.3-DEV HOST UNIT TESTS PASSED (5/5 suites)\n");
    return 0;
}
