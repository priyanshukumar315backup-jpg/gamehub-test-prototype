#include "library.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "xsdk/log.h"
#include "xsdk/xam.h"

// Keep STFS header read buffer static (off the 1 MB main thread stack per xsdk docs/PITFALLS.md).
enum {
    STFS_READ_BYTES = 0x1712,
    STFS_OFF_CONTENT_TYPE = 0x0344,
    STFS_OFF_TITLE_ID = 0x0360,
    STFS_OFF_DISPLAY_NAME = 0x0411,
    STFS_OFF_TITLE_NAME = 0x1691,
    STFS_NAME_BYTES = 0x80,
};

static uint8_t g_stfs_hdr[STFS_READ_BYTES];

static uint32_t read_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |
           ((uint32_t)p[3]);
}

static void copy_str_trunc(char *dst, size_t dst_size, const char *src)
{
    if (dst_size == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= dst_size) {
        len = dst_size - 1;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

// Safely joins "dir/child" without silent truncation; returns false if it exceeds dst_size.
static bool join_path_safe(char *dst, size_t dst_size, const char *dir, const char *child)
{
    const size_t dlen = strlen(dir);
    const size_t clen = strlen(child);
    if (dlen + 1u + clen + 1u > dst_size) {
        return false;
    }
    memcpy(dst, dir, dlen);
    dst[dlen] = '/';
    memcpy(dst + dlen + 1u, child, clen);
    dst[dlen + 1u + clen] = '\0';
    return true;
}

static bool has_ci_suffix(const char *str, const char *suffix)
{
    const size_t slen = strlen(str);
    const size_t suflen = strlen(suffix);
    if (slen < suflen) {
        return false;
    }
    const char *tail = str + (slen - suflen);
    for (size_t i = 0; i < suflen; i++) {
        if (tolower((unsigned char)tail[i]) != tolower((unsigned char)suffix[i])) {
            return false;
        }
    }
    return true;
}

static bool str_eq_ci(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return false;
        }
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

static bool str_contains_ci(const char *haystack, const char *needle)
{
    if (needle == NULL || needle[0] == '\0') {
        return true;
    }
    const size_t nlen = strlen(needle);
    for (const char *h = haystack; *h != '\0'; h++) {
        size_t i = 0;
        while (i < nlen && h[i] != '\0' &&
               tolower((unsigned char)h[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen) {
            return true;
        }
    }
    return false;
}

static bool is_dot_entry(const char *name)
{
    return (strcmp(name, ".") == 0 || strcmp(name, "..") == 0);
}

static bool is_directory_path(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) {
        return false;
    }
    return S_ISDIR(st.st_mode);
}

static bool is_regular_file_path(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) {
        return false;
    }
    return S_ISREG(st.st_mode);
}

// Decodes UTF-16BE string from STFS metadata into clean ASCII/UTF-8 text.
static bool decode_utf16be_name(const uint8_t *src, size_t max_bytes, char *dst, size_t dst_size)
{
    if (dst_size == 0) {
        return false;
    }
    size_t out_idx = 0;
    for (size_t i = 0; i + 1 < max_bytes && out_idx + 1 < dst_size; i += 2) {
        const uint16_t ch = (uint16_t)(((uint16_t)src[i] << 8) | src[i + 1]);
        if (ch == 0u) {
            break;
        }
        if (ch >= 0x20u && ch <= 0x7Eu) {
            dst[out_idx++] = (char)ch;
        } else if (ch >= 0xA0u && ch <= 0xFFu) {
            dst[out_idx++] = '?';
        }
    }
    dst[out_idx] = '\0';

    while (out_idx > 0 && dst[out_idx - 1] == ' ') {
        dst[--out_idx] = '\0';
    }
    return out_idx > 0;
}

static bool verify_xex2_magic_readonly(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return false;
    }
    uint8_t magic[4] = { 0 };
    const size_t n = fread(magic, 1, sizeof(magic), fp);
    fclose(fp);
    return (n == 4 && magic[0] == 'X' && magic[1] == 'E' && magic[2] == 'X' && magic[3] == '2');
}

static bool parse_stfs_header_readonly(const char *path,
                                       uint32_t *out_title_id,
                                       uint32_t *out_content_type,
                                       char *out_name,
                                       size_t out_name_size)
{
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return false;
    }
    const size_t n = fread(g_stfs_hdr, 1, sizeof(g_stfs_hdr), fp);
    fclose(fp);
    if (n < STFS_OFF_DISPLAY_NAME + STFS_NAME_BYTES) {
        return false;
    }

    const bool is_live = (memcmp(g_stfs_hdr, "LIVE", 4) == 0);
    const bool is_pirs = (memcmp(g_stfs_hdr, "PIRS", 4) == 0);
    const bool is_con  = (memcmp(g_stfs_hdr, "CON ", 4) == 0);
    if (!is_live && !is_pirs && !is_con) {
        return false;
    }

    *out_content_type = read_be32(&g_stfs_hdr[STFS_OFF_CONTENT_TYPE]);
    *out_title_id = read_be32(&g_stfs_hdr[STFS_OFF_TITLE_ID]);

    if (!decode_utf16be_name(&g_stfs_hdr[STFS_OFF_DISPLAY_NAME], STFS_NAME_BYTES, out_name, out_name_size)) {
        if (n >= STFS_OFF_TITLE_NAME + STFS_NAME_BYTES) {
            (void)decode_utf16be_name(&g_stfs_hdr[STFS_OFF_TITLE_NAME], STFS_NAME_BYTES, out_name, out_name_size);
        }
    }
    return true;
}

static bool add_game_entry(AppState *app,
                           const char *title,
                           const char *path,
                           const char *drive_label,
                           uint32_t title_id,
                           uint32_t content_type,
                           GameFormat format,
                           bool can_launch_xex)
{
    if (app->game_count >= GH_MAX_GAMES) {
        return false;
    }

    for (uint32_t i = 0; i < app->game_count; i++) {
        if (str_eq_ci(app->games[i].path, path)) {
            return false;
        }
    }

    GameEntry *e = &app->games[app->game_count++];
    memset(e, 0, sizeof(*e));
    copy_str_trunc(e->title, sizeof(e->title), (title != NULL && title[0] != '\0') ? title : "Untitled");
    copy_str_trunc(e->path, sizeof(e->path), path);
    copy_str_trunc(e->drive_label, sizeof(e->drive_label), drive_label);
    e->title_id = title_id;
    e->content_type = content_type;
    e->format = format;
    e->can_launch_xex = can_launch_xex;
    app->count_by_format[format]++;
    return true;
}

// Scans <drive>/Content/0000000000000000/<TitleID>/{00007000,000D0000}/<container>
static void scan_content_root_readonly(AppState *app, const char *drive_prefix, const char *drive_label)
{
    char base_dir[GH_MAX_PATH_LEN];
    snprintf(base_dir, sizeof(base_dir), "%sContent/0000000000000000", drive_prefix);

    DIR *root_dir = opendir(base_dir);
    if (root_dir == NULL) {
        return;
    }

    static const struct {
        const char *subdir;
        GameFormat format;
    } k_content_types[2] = {
        { "00007000", GH_FORMAT_GOD  },
        { "000D0000", GH_FORMAT_XBLA },
    };

    struct dirent *tid_ent;
    while ((tid_ent = readdir(root_dir)) != NULL && app->game_count < GH_MAX_GAMES) {
        if (is_dot_entry(tid_ent->d_name)) {
            continue;
        }
        char tid_dir[GH_MAX_PATH_LEN];
        if (!join_path_safe(tid_dir, sizeof(tid_dir), base_dir, tid_ent->d_name) ||
            !is_directory_path(tid_dir)) {
            continue;
        }

        for (size_t c = 0; c < 2 && app->game_count < GH_MAX_GAMES; c++) {
            char type_dir[GH_MAX_PATH_LEN];
            if (!join_path_safe(type_dir, sizeof(type_dir), tid_dir, k_content_types[c].subdir)) {
                continue;
            }
            DIR *td = opendir(type_dir);
            if (td == NULL) {
                continue;
            }
            struct dirent *pkg_ent;
            while ((pkg_ent = readdir(td)) != NULL && app->game_count < GH_MAX_GAMES) {
                if (is_dot_entry(pkg_ent->d_name) || has_ci_suffix(pkg_ent->d_name, ".data")) {
                    continue;
                }
                char pkg_path[GH_MAX_PATH_LEN];
                if (!join_path_safe(pkg_path, sizeof(pkg_path), type_dir, pkg_ent->d_name) ||
                    !is_regular_file_path(pkg_path)) {
                    continue;
                }

                uint32_t title_id = 0;
                uint32_t content_type = 0;
                char display_name[GH_MAX_TITLE_LEN];
                display_name[0] = '\0';

                if (parse_stfs_header_readonly(pkg_path, &title_id, &content_type,
                                               display_name, sizeof(display_name))) {
                    if (display_name[0] == '\0') {
                        snprintf(display_name, sizeof(display_name), "Title %.16s", tid_ent->d_name);
                    }
                    (void)add_game_entry(app, display_name, pkg_path, drive_label,
                                         title_id, content_type, k_content_types[c].format, false);
                }
            }
            closedir(td);
        }
    }
    closedir(root_dir);
}

// Scans a directory up to depth 2 for default.xex (or *.xex in Homebrew/Apps folders).
static void scan_xex_dir_readonly(AppState *app,
                                  const char *dir_path,
                                  const char *folder_name,
                                  const char *drive_label,
                                  GameFormat default_fmt,
                                  bool allow_any_xex,
                                  int depth)
{
    if (depth > 2 || app->game_count >= GH_MAX_GAMES) {
        return;
    }

    DIR *dir = opendir(dir_path);
    if (dir == NULL) {
        return;
    }

    bool found_default_xex = false;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL && app->game_count < GH_MAX_GAMES) {
        if (is_dot_entry(ent->d_name)) {
            continue;
        }
        char full_path[GH_MAX_PATH_LEN];
        if (!join_path_safe(full_path, sizeof(full_path), dir_path, ent->d_name)) {
            continue;
        }

        if (is_regular_file_path(full_path) && has_ci_suffix(ent->d_name, ".xex")) {
            const bool is_default = str_eq_ci(ent->d_name, "default.xex");
            if ((is_default || allow_any_xex) && verify_xex2_magic_readonly(full_path)) {
                char title_buf[GH_MAX_TITLE_LEN];
                if (is_default && folder_name != NULL && folder_name[0] != '\0') {
                    copy_str_trunc(title_buf, sizeof(title_buf), folder_name);
                } else {
                    copy_str_trunc(title_buf, sizeof(title_buf), ent->d_name);
                    const size_t len = strlen(title_buf);
                    if (len > 4 && has_ci_suffix(title_buf, ".xex")) {
                        title_buf[len - 4] = '\0';
                    }
                }
                (void)add_game_entry(app, title_buf, full_path, drive_label,
                                     0u, 0u, default_fmt, true);
                if (is_default) {
                    found_default_xex = true;
                }
            }
        }
    }
    closedir(dir);

    if (found_default_xex || depth >= 2) {
        return;
    }

    dir = opendir(dir_path);
    if (dir == NULL) {
        return;
    }
    while ((ent = readdir(dir)) != NULL && app->game_count < GH_MAX_GAMES) {
        if (is_dot_entry(ent->d_name)) {
            continue;
        }
        char sub_path[GH_MAX_PATH_LEN];
        if (!join_path_safe(sub_path, sizeof(sub_path), dir_path, ent->d_name)) {
            continue;
        }
        if (is_directory_path(sub_path)) {
            scan_xex_dir_readonly(app, sub_path, ent->d_name, drive_label,
                                  default_fmt, allow_any_xex, depth + 1);
        }
    }
    closedir(dir);
}

static int compare_games_by_title(const void *a, const void *b)
{
    const GameEntry *ga = (const GameEntry *)a;
    const GameEntry *gb = (const GameEntry *)b;
    const char *sa = ga->title;
    const char *sb = gb->title;
    while (*sa != '\0' && *sb != '\0') {
        const int ca = tolower((unsigned char)*sa);
        const int cb = tolower((unsigned char)*sb);
        if (ca != cb) {
            return ca - cb;
        }
        sa++;
        sb++;
    }
    return (int)(unsigned char)*sa - (int)(unsigned char)*sb;
}

void gh_library_scan_readonly(AppState *app)
{
    app->game_count = 0;
    for (int i = 0; i < GH_FORMAT_COUNT; i++) {
        app->count_by_format[i] = 0;
    }
    app->library_cursor = 0;
    app->library_scroll = 0;

    static const struct {
        const char *prefix;
        const char *label;
    } k_scan_drives[] = {
        { "hdd:/",  "HDD"  },
        { "usb0:/", "USB0" },
        { "usb1:/", "USB1" },
        { "usb2:/", "USB2" },
    };

    static const struct {
        const char *folder;
        GameFormat fmt;
        bool any_xex;
    } k_xex_roots[] = {
        { "Games",         GH_FORMAT_XEX,      false },
        { "Content/Games", GH_FORMAT_XEX,      false },
        { "XEX",           GH_FORMAT_XEX,      false },
        { "Homebrew",      GH_FORMAT_HOMEBREW, true  },
        { "Apps",          GH_FORMAT_HOMEBREW, true  },
        { "Emulators",     GH_FORMAT_HOMEBREW, true  },
    };

    xsdk_log_write("gamehub: starting read-only library discovery across HDD and USB");

    for (size_t d = 0; d < sizeof(k_scan_drives) / sizeof(k_scan_drives[0]); d++) {
        scan_content_root_readonly(app, k_scan_drives[d].prefix, k_scan_drives[d].label);

        for (size_t r = 0; r < sizeof(k_xex_roots) / sizeof(k_xex_roots[0]); r++) {
            char root_path[GH_MAX_PATH_LEN];
            snprintf(root_path, sizeof(root_path), "%s%s",
                     k_scan_drives[d].prefix, k_xex_roots[r].folder);
            if (is_directory_path(root_path)) {
                scan_xex_dir_readonly(app, root_path, k_xex_roots[r].folder,
                                      k_scan_drives[d].label,
                                      k_xex_roots[r].fmt,
                                      k_xex_roots[r].any_xex, 0);
            }
        }
    }

    if (app->game_count > 1) {
        qsort(app->games, app->game_count, sizeof(app->games[0]), compare_games_by_title);
    }

    char msg[GH_MAX_MSG_LEN];
    snprintf(msg, sizeof(msg), "Scan: %u titles (GOD:%u XBLA:%u XEX:%u HB:%u)",
             (unsigned)app->game_count,
             (unsigned)app->count_by_format[GH_FORMAT_GOD],
             (unsigned)app->count_by_format[GH_FORMAT_XBLA],
             (unsigned)app->count_by_format[GH_FORMAT_XEX],
             (unsigned)app->count_by_format[GH_FORMAT_HOMEBREW]);
    xsdk_log_write("gamehub: %s", msg);
    gh_notify_add(app, GH_NOTIFY_SUCCESS, msg);
    copy_str_trunc(app->status_banner, sizeof(app->status_banner), msg);
}

bool gh_library_matches_filter(const GameEntry *entry, GameCategoryFilter filter, const char *query)
{
    if (filter == GH_CAT_GOD && entry->format != GH_FORMAT_GOD) {
        return false;
    }
    if (filter == GH_CAT_XBLA && entry->format != GH_FORMAT_XBLA) {
        return false;
    }
    if (filter == GH_CAT_XEX && entry->format != GH_FORMAT_XEX) {
        return false;
    }
    if (filter == GH_CAT_HOMEBREW && entry->format != GH_FORMAT_HOMEBREW) {
        return false;
    }
    return str_contains_ci(entry->title, query);
}

uint32_t gh_library_filtered_count(const AppState *app, GameCategoryFilter filter, const char *query)
{
    uint32_t count = 0;
    for (uint32_t i = 0; i < app->game_count; i++) {
        if (gh_library_matches_filter(&app->games[i], filter, query)) {
            count++;
        }
    }
    return count;
}

int32_t gh_library_filtered_index(const AppState *app, GameCategoryFilter filter, const char *query, int32_t visible_pos)
{
    if (visible_pos < 0) {
        return -1;
    }
    int32_t seen = 0;
    for (uint32_t i = 0; i < app->game_count; i++) {
        if (gh_library_matches_filter(&app->games[i], filter, query)) {
            if (seen == visible_pos) {
                return (int32_t)i;
            }
            seen++;
        }
    }
    return -1;
}

bool gh_library_launch_xex(AppState *app, int32_t game_index)
{
    if (game_index < 0 || (uint32_t)game_index >= app->game_count) {
        return false;
    }
    const GameEntry *entry = &app->games[game_index];
    if (!entry->can_launch_xex) {
        gh_notify_add(app, GH_NOTIFY_WARN,
                      "GOD/XBLA launch requires STFS mount (Phase 2). Launch via Aurora.");
        copy_str_trunc(app->status_banner, sizeof(app->status_banner),
                       "GOD/XBLA direct launch planned in Phase 2; use Aurora for now.");
        return false;
    }

    xsdk_log_write("gamehub: user confirmed launch of XEX: %s (%s)", entry->title, entry->path);
    const int rc = xsdk_launch(entry->path, NULL, 0);
    // xsdk_launch only returns on failure.
    char err_msg[GH_MAX_MSG_LEN];
    snprintf(err_msg, sizeof(err_msg), "xsdk_launch failed (rc=%d, errno=%d)", rc, errno);
    xsdk_log_write("gamehub: %s for %s", err_msg, entry->path);
    gh_notify_add(app, GH_NOTIFY_ERROR, err_msg);
    copy_str_trunc(app->status_banner, sizeof(app->status_banner), err_msg);
    return false;
}
