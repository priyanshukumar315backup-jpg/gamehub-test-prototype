#include "ui.h"

#include <stdio.h>
#include <string.h>

#include "library.h"
#include "storage.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/text.h"

// Keep 32-bit ARGB colors (> INT_MAX) as static const uint32_t per xsdk/docs/PITFALLS.md.
static const uint32_t COL_HEADER     = 0xFF66D9EFu;
static const uint32_t COL_TEXT       = 0xFFE6EDF3u;
static const uint32_t COL_MUTED      = 0xFF8B9BB4u;
static const uint32_t COL_ACCENT     = 0xFFFFD166u;
static const uint32_t COL_SELECTED   = 0xFF4CE0B3u;
static const uint32_t COL_OK         = 0xFF56D364u;
static const uint32_t COL_WARN       = 0xFFE3B341u;
static const uint32_t COL_ERR        = 0xFFF85149u;
static const uint32_t COL_DIVIDER    = 0xFF3A4C66u;

static const char k_search_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 ";

static void draw_line(int32_t col, int32_t row, uint32_t argb, const char *text)
{
    xsdk_text_draw(col * XSDK_TEXT_CELL_WIDTH, row * XSDK_TEXT_CELL_HEIGHT, 1u, argb, text);
}

static void draw_divider(int32_t row, int32_t cols)
{
    char line[132];
    int32_t len = cols - 2;
    if (len < 10) {
        len = 10;
    }
    if (len > 128) {
        len = 128;
    }
    for (int32_t i = 0; i < len; i++) {
        line[i] = '-';
    }
    line[len] = '\0';
    draw_line(1, row, COL_DIVIDER, line);
}

static void clamp_scroll(int32_t cursor, int32_t *scroll, int32_t visible_rows)
{
    if (cursor < *scroll) {
        *scroll = cursor;
    }
    if (cursor >= *scroll + visible_rows) {
        *scroll = cursor - visible_rows + 1;
    }
    if (*scroll < 0) {
        *scroll = 0;
    }
}

static void truncate_str(const char *src, char *dst, size_t max_chars)
{
    if (max_chars == 0) {
        return;
    }
    const size_t len = strlen(src);
    if (len < max_chars) {
        snprintf(dst, max_chars, "%s", src);
    } else if (max_chars > 4) {
        memcpy(dst, src, max_chars - 4);
        dst[max_chars - 4] = '.';
        dst[max_chars - 3] = '.';
        dst[max_chars - 2] = '.';
        dst[max_chars - 1] = '\0';
    } else {
        dst[0] = '\0';
    }
}

void gh_ui_update(AppState *app, const InputTracker *input)
{
    // Global safe exit on BACK (never auto-exit, avoids Guide-exit hang)
    if (gh_input_pressed(input, INPUT_GAMEPAD_BACK)) {
        app->should_exit = true;
        return;
    }

    // Handle Launch Confirmation Modal first
    if (app->confirm_launch_open) {
        if (gh_input_pressed(input, INPUT_GAMEPAD_A)) {
            app->confirm_launch_open = false;
            (void)gh_library_launch_xex(app, app->confirm_game_index);
        } else if (gh_input_pressed(input, INPUT_GAMEPAD_B)) {
            app->confirm_launch_open = false;
            snprintf(app->status_banner, sizeof(app->status_banner), "Launch cancelled.");
        }
        return;
    }

    // LB / RB switch between all 13 sections
    if (gh_input_pressed(input, INPUT_GAMEPAD_LEFT_SHOULDER)) {
        const int32_t prev = ((int32_t)app->active_section + (int32_t)GH_SECTION_COUNT - 1) % (int32_t)GH_SECTION_COUNT;
        app->active_section = (GameHubSection)prev;
        return;
    }
    if (gh_input_pressed(input, INPUT_GAMEPAD_RIGHT_SHOULDER)) {
        const int32_t next = ((int32_t)app->active_section + 1) % (int32_t)GH_SECTION_COUNT;
        app->active_section = (GameHubSection)next;
        return;
    }

    // B returns to Home from non-Home screens (except inside Search character backspace)
    if (app->active_section != GH_SECTION_HOME &&
        app->active_section != GH_SECTION_SEARCH &&
        gh_input_pressed(input, INPUT_GAMEPAD_B)) {
        app->active_section = GH_SECTION_HOME;
        return;
    }

    switch (app->active_section) {
    case GH_SECTION_HOME: {
        const int32_t menu_items = GH_SECTION_COUNT - 1; // 12 sections below Home
        if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_UP)) {
            app->home_cursor = (app->home_cursor + menu_items - 1) % menu_items;
        } else if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_DOWN)) {
            app->home_cursor = (app->home_cursor + 1) % menu_items;
        } else if (gh_input_pressed(input, INPUT_GAMEPAD_A)) {
            app->active_section = (GameHubSection)(app->home_cursor + 1);
        } else if (gh_input_pressed(input, INPUT_GAMEPAD_Y)) {
            gh_storage_refresh(app);
            gh_library_scan_readonly(app);
        }
        break;
    }

    case GH_SECTION_LIBRARY: {
        const uint32_t count = gh_library_filtered_count(app, app->category_filter, NULL);
        if (count > 0) {
            if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_UP)) {
                app->library_cursor = (app->library_cursor + (int32_t)count - 1) % (int32_t)count;
            } else if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_DOWN)) {
                app->library_cursor = (app->library_cursor + 1) % (int32_t)count;
            } else if (gh_input_pressed(input, INPUT_GAMEPAD_A)) {
                const int32_t idx = gh_library_filtered_index(app, app->category_filter, NULL, app->library_cursor);
                if (idx >= 0) {
                    if (app->games[idx].can_launch_xex) {
                        app->confirm_launch_open = true;
                        app->confirm_game_index = idx;
                    } else {
                        (void)gh_library_launch_xex(app, idx);
                    }
                }
            }
        }
        if (gh_input_pressed(input, INPUT_GAMEPAD_X)) {
            app->category_filter = (GameCategoryFilter)(((int32_t)app->category_filter + 1) % (int32_t)GH_CAT_COUNT);
            app->library_cursor = 0;
            app->library_scroll = 0;
        } else if (gh_input_pressed(input, INPUT_GAMEPAD_Y)) {
            gh_storage_refresh(app);
            gh_library_scan_readonly(app);
        }
        break;
    }

    case GH_SECTION_SEARCH: {
        const int32_t num_chars = (int32_t)strlen(k_search_chars);
        const uint32_t matches = gh_library_filtered_count(app, GH_CAT_ALL, app->search_query);

        if (gh_input_pressed(input, INPUT_GAMEPAD_Y)) {
            app->search_focus_results = !app->search_focus_results;
            app->search_result_cursor = 0;
        } else if (gh_input_pressed(input, INPUT_GAMEPAD_X)) {
            app->search_query[0] = '\0';
            app->search_result_cursor = 0;
        } else if (!app->search_focus_results) {
            if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_LEFT)) {
                app->search_char_cursor = (app->search_char_cursor + num_chars - 1) % num_chars;
            } else if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_RIGHT)) {
                app->search_char_cursor = (app->search_char_cursor + 1) % num_chars;
            } else if (gh_input_pressed(input, INPUT_GAMEPAD_A)) {
                const size_t len = strlen(app->search_query);
                if (len + 1 < GH_MAX_SEARCH_LEN) {
                    app->search_query[len] = k_search_chars[app->search_char_cursor];
                    app->search_query[len + 1] = '\0';
                    app->search_result_cursor = 0;
                }
            } else if (gh_input_pressed(input, INPUT_GAMEPAD_B)) {
                const size_t len = strlen(app->search_query);
                if (len > 0) {
                    app->search_query[len - 1] = '\0';
                    app->search_result_cursor = 0;
                } else {
                    app->active_section = GH_SECTION_HOME;
                }
            }
        } else {
            if (matches > 0) {
                if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_UP)) {
                    app->search_result_cursor = (app->search_result_cursor + (int32_t)matches - 1) % (int32_t)matches;
                } else if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_DOWN)) {
                    app->search_result_cursor = (app->search_result_cursor + 1) % (int32_t)matches;
                } else if (gh_input_pressed(input, INPUT_GAMEPAD_A)) {
                    const int32_t idx = gh_library_filtered_index(app, GH_CAT_ALL, app->search_query,
                                                                  app->search_result_cursor);
                    if (idx >= 0) {
                        if (app->games[idx].can_launch_xex) {
                            app->confirm_launch_open = true;
                            app->confirm_game_index = idx;
                        } else {
                            (void)gh_library_launch_xex(app, idx);
                        }
                    }
                }
            }
            if (gh_input_pressed(input, INPUT_GAMEPAD_B)) {
                app->search_focus_results = false;
            }
        }
        break;
    }

    case GH_SECTION_CATEGORIES: {
        if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_UP)) {
            app->category_cursor = (app->category_cursor + GH_CAT_COUNT - 1) % GH_CAT_COUNT;
        } else if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_DOWN)) {
            app->category_cursor = (app->category_cursor + 1) % GH_CAT_COUNT;
        } else if (gh_input_pressed(input, INPUT_GAMEPAD_A)) {
            app->category_filter = (GameCategoryFilter)app->category_cursor;
            app->library_cursor = 0;
            app->library_scroll = 0;
            app->active_section = GH_SECTION_LIBRARY;
        }
        break;
    }

    case GH_SECTION_CATALOG: {
        if (app->catalog_count > 0) {
            if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_UP)) {
                app->catalog_cursor = (app->catalog_cursor + (int32_t)app->catalog_count - 1) % (int32_t)app->catalog_count;
            } else if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_DOWN)) {
                app->catalog_cursor = (app->catalog_cursor + 1) % (int32_t)app->catalog_count;
            }
        }
        break;
    }

    case GH_SECTION_STORAGE: {
        if (gh_input_pressed(input, INPUT_GAMEPAD_Y)) {
            gh_storage_refresh(app);
            snprintf(app->status_banner, sizeof(app->status_banner), "Storage info refreshed (read-only).");
        }
        break;
    }

    case GH_SECTION_NOTIFICATIONS: {
        if (app->notification_count > 0) {
            if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_UP)) {
                app->notify_cursor = (app->notify_cursor + (int32_t)app->notification_count - 1) %
                                     (int32_t)app->notification_count;
            } else if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_DOWN)) {
                app->notify_cursor = (app->notify_cursor + 1) % (int32_t)app->notification_count;
            }
        }
        break;
    }

    default:
        break;
    }
}

static void render_header_footer(const AppState *app, int32_t cols, int32_t rows)
{
    char hdr[132];
    snprintf(hdr, sizeof(hdr), "GAMEHUB v0.1 | [%d/%d] %s | READ-ONLY",
             (int)app->active_section + 1, (int)GH_SECTION_COUNT,
             gh_section_name(app->active_section));
    char hdr_fit[132];
    truncate_str(hdr, hdr_fit, (size_t)(cols - 2));
    draw_line(1, 0, COL_HEADER, hdr_fit);
    draw_divider(1, cols);

    draw_divider(rows - 3, cols);
    if (app->status_banner[0] != '\0') {
        char st_fit[132];
        truncate_str(app->status_banner, st_fit, (size_t)(cols - 2));
        draw_line(1, rows - 2, COL_ACCENT, st_fit);
    }
    const char *footer = (cols >= 80)
        ? "LB/RB: Switch Section | D-Pad: Move | A: Open/Confirm | B: Home | BACK: Exit to Aurora"
        : "LB/RB:Tab  A:Select  B:Home  BACK:Exit";
    draw_line(1, rows - 1, COL_MUTED, footer);
}

static void render_home(const AppState *app, int32_t cols, int32_t rows)
{
    char summary[132];
    snprintf(summary, sizeof(summary), "Library: %u titles (GOD:%u XBLA:%u XEX:%u HB:%u) | %ux%u",
             (unsigned)app->game_count,
             (unsigned)app->count_by_format[GH_FORMAT_GOD],
             (unsigned)app->count_by_format[GH_FORMAT_XBLA],
             (unsigned)app->count_by_format[GH_FORMAT_XEX],
             (unsigned)app->count_by_format[GH_FORMAT_HOMEBREW],
             (unsigned)app->screen_width, (unsigned)app->screen_height);
    char sum_fit[132];
    truncate_str(summary, sum_fit, (size_t)(cols - 2));
    draw_line(1, 2, COL_OK, sum_fit);

    draw_line(1, 3, COL_MUTED, "Press Y to rescan HDD/USB read-only. Select a section:");

    const int32_t start_row = 5;
    const int32_t max_rows = rows - 8;
    const int32_t total = GH_SECTION_COUNT - 1;
    int32_t scroll = 0;
    clamp_scroll(app->home_cursor, &scroll, max_rows);

    for (int32_t i = 0; i < max_rows && (scroll + i) < total; i++) {
        const int32_t idx = scroll + i;
        const GameHubSection sec = (GameHubSection)(idx + 1);
        const bool sel = (idx == app->home_cursor);
        const char *tag = (sec == GH_SECTION_LIBRARY || sec == GH_SECTION_SEARCH ||
                           sec == GH_SECTION_CATEGORIES || sec == GH_SECTION_STORAGE ||
                           sec == GH_SECTION_NOTIFICATIONS || sec == GH_SECTION_SAFETY ||
                           sec == GH_SECTION_ABOUT || sec == GH_SECTION_SETTINGS)
                              ? "[ACTIVE]"
                              : "[PHASE 2]";
        char row_buf[132];
        snprintf(row_buf, sizeof(row_buf), "%s %2d. %-22s %s",
                 sel ? ">" : " ", idx + 1, gh_section_name(sec), tag);
        char row_fit[132];
        truncate_str(row_buf, row_fit, (size_t)(cols - 2));
        draw_line(1, start_row + i, sel ? COL_SELECTED : COL_TEXT, row_fit);
    }
}

static void render_library(const AppState *app, int32_t cols, int32_t rows)
{
    const uint32_t count = gh_library_filtered_count(app, app->category_filter, NULL);
    char bar[132];
    snprintf(bar, sizeof(bar), "Filter: %s (%u) | X:Category Y:Rescan A:Launch XEX",
             gh_category_filter_name(app->category_filter), (unsigned)count);
    char bar_fit[132];
    truncate_str(bar, bar_fit, (size_t)(cols - 2));
    draw_line(1, 2, COL_ACCENT, bar_fit);

    if (count == 0) {
        draw_line(1, 5, COL_WARN, "No matching titles found on HDD/USB.");
        draw_line(1, 7, COL_MUTED, "Scanned: Content/0000000000000000, Games, Homebrew, Apps.");
        return;
    }

    const int32_t list_rows = rows - 10;
    int32_t scroll = app->library_scroll;
    clamp_scroll(app->library_cursor, &scroll, list_rows);

    for (int32_t i = 0; i < list_rows && (scroll + i) < (int32_t)count; i++) {
        const int32_t visible_idx = scroll + i;
        const int32_t gidx = gh_library_filtered_index(app, app->category_filter, NULL, visible_idx);
        if (gidx < 0) {
            continue;
        }
        const GameEntry *g = &app->games[gidx];
        const bool sel = (visible_idx == app->library_cursor);
        char line[132];
        snprintf(line, sizeof(line), "%s [%-4s %-4s] %s",
                 sel ? ">" : " ", g->drive_label, gh_format_name(g->format), g->title);
        char fit[132];
        truncate_str(line, fit, (size_t)(cols - 2));
        draw_line(1, 4 + i, sel ? COL_SELECTED : COL_TEXT, fit);
    }

    // Selected game detail box at bottom
    const int32_t sel_idx = gh_library_filtered_index(app, app->category_filter, NULL, app->library_cursor);
    if (sel_idx >= 0) {
        const GameEntry *g = &app->games[sel_idx];
        draw_divider(rows - 6, cols);
        char d1[132];
        snprintf(d1, sizeof(d1), "TID:%08X | Type:%s | Launch:%s",
                 (unsigned)g->title_id, gh_format_name(g->format),
                 g->can_launch_xex ? "A to Launch XEX" : "Aurora (GOD Phase 2)");
        char d1_fit[132];
        truncate_str(d1, d1_fit, (size_t)(cols - 2));
        draw_line(1, rows - 5, g->can_launch_xex ? COL_OK : COL_WARN, d1_fit);

        char d2[132];
        snprintf(d2, sizeof(d2), "Path: %.120s", g->path);
        char d2_fit[132];
        truncate_str(d2, d2_fit, (size_t)(cols - 2));
        draw_line(1, rows - 4, COL_MUTED, d2_fit);
    }
}

static void render_search(const AppState *app, int32_t cols, int32_t rows)
{
    char qline[132];
    snprintf(qline, sizeof(qline), "Query: [%s_] | Mode: %s (Y:Switch X:Clear)",
             app->search_query, app->search_focus_results ? "RESULTS" : "INPUT");
    char qfit[132];
    truncate_str(qline, qfit, (size_t)(cols - 2));
    draw_line(1, 2, COL_ACCENT, qfit);

    // Character picker bar
    char picker[132];
    const char cur = k_search_chars[app->search_char_cursor];
    snprintf(picker, sizeof(picker), "Char: < %c >  (L/R:Pick  A:Add  B:Backspace)",
             (cur == ' ') ? '_' : cur);
    draw_line(1, 3, app->search_focus_results ? COL_MUTED : COL_SELECTED, picker);

    const uint32_t matches = gh_library_filtered_count(app, GH_CAT_ALL, app->search_query);
    char cnt[64];
    snprintf(cnt, sizeof(cnt), "Matches: %u", (unsigned)matches);
    draw_line(1, 5, COL_OK, cnt);

    const int32_t list_rows = rows - 9;
    int32_t scroll = 0;
    clamp_scroll(app->search_result_cursor, &scroll, list_rows);

    for (int32_t i = 0; i < list_rows && (scroll + i) < (int32_t)matches; i++) {
        const int32_t vpos = scroll + i;
        const int32_t gidx = gh_library_filtered_index(app, GH_CAT_ALL, app->search_query, vpos);
        if (gidx < 0) {
            continue;
        }
        const GameEntry *g = &app->games[gidx];
        const bool sel = (app->search_focus_results && vpos == app->search_result_cursor);
        char line[132];
        snprintf(line, sizeof(line), "%s [%-4s] %s", sel ? ">" : " ", gh_format_name(g->format), g->title);
        char fit[132];
        truncate_str(line, fit, (size_t)(cols - 2));
        draw_line(1, 6 + i, sel ? COL_SELECTED : COL_TEXT, fit);
    }
}

static void render_covers(const AppState *app, int32_t cols)
{
    (void)cols;
    draw_line(1, 3, COL_ACCENT, "Game Covers Architecture (Planned: Phase 2)");
    draw_line(1, 5, COL_TEXT,   "Phase 1 keeps storage strictly READ-ONLY.");
    draw_line(1, 6, COL_TEXT,   "Cover art decoding (PNG/DDS) & USB cache are not");
    draw_line(1, 7, COL_TEXT,   "yet enabled in this release.");
    draw_line(1, 9, COL_MUTED,  "Planned Cache Path : usb0:/GameHub/covers/<TID>.png");
    draw_line(1, 10, COL_MUTED, "Aurora Database    : Never modified by GameHub.");

    char info[96];
    snprintf(info, sizeof(info), "Discovered Titles Ready for Metadata: %u", (unsigned)app->game_count);
    draw_line(1, 12, COL_OK, info);
}

static void render_categories(const AppState *app, int32_t cols)
{
    draw_line(1, 2, COL_MUTED, "Press A to open My Games Library with selected category:");
    const uint32_t counts[GH_CAT_COUNT] = {
        app->game_count,
        app->count_by_format[GH_FORMAT_GOD],
        app->count_by_format[GH_FORMAT_XBLA],
        app->count_by_format[GH_FORMAT_XEX],
        app->count_by_format[GH_FORMAT_HOMEBREW],
    };

    for (int32_t i = 0; i < GH_CAT_COUNT; i++) {
        const bool sel = (i == app->category_cursor);
        char line[132];
        snprintf(line, sizeof(line), "%s %-16s : %u titles",
                 sel ? ">" : " ", gh_category_filter_name((GameCategoryFilter)i), (unsigned)counts[i]);
        char fit[132];
        truncate_str(line, fit, (size_t)(cols - 2));
        draw_line(1, 4 + i * 2, sel ? COL_SELECTED : COL_TEXT, fit);
    }
}

static void render_catalog(const AppState *app, int32_t cols, int32_t rows)
{
    draw_line(1, 2, COL_WARN, "Authorized Catalog (Offline Registry - Network OFF in Phase 1)");
    draw_line(1, 3, COL_MUTED, "Homebrew, Public Domain & User-Authorized Backups ONLY.");

    const int32_t list_rows = rows - 10;
    for (uint32_t i = 0; i < app->catalog_count && (int32_t)i < list_rows; i++) {
        const CatalogEntry *c = &app->catalog[i];
        const bool sel = ((int32_t)i == app->catalog_cursor);
        char line[132];
        snprintf(line, sizeof(line), "%s %-28s [%s]", sel ? ">" : " ", c->title, c->category);
        char fit[132];
        truncate_str(line, fit, (size_t)(cols - 2));
        draw_line(1, 5 + (int32_t)i, sel ? COL_SELECTED : COL_TEXT, fit);
    }

    if (app->catalog_count > 0) {
        const CatalogEntry *c = &app->catalog[app->catalog_cursor];
        draw_divider(rows - 6, cols);
        char d1[132];
        snprintf(d1, sizeof(d1), "Source: %s | License: %s", c->source_name, c->license);
        char d1_fit[132];
        truncate_str(d1, d1_fit, (size_t)(cols - 2));
        draw_line(1, rows - 5, COL_OK, d1_fit);

        char d2_fit[132];
        truncate_str(c->notes, d2_fit, (size_t)(cols - 2));
        draw_line(1, rows - 4, COL_MUTED, d2_fit);
    }
}

static void render_downloads(int32_t cols)
{
    (void)cols;
    draw_line(1, 3, COL_WARN,  "Downloads Engine: INTENTIONALLY DISABLED (Phase 1)");
    draw_line(1, 5, COL_TEXT,  "No network sockets or USB staging writes exist yet.");
    draw_line(1, 7, COL_ACCENT,"Planned Phase 2 Pipeline (USB-First Safe Flow):");
    draw_line(1, 8, COL_TEXT,  "  1. Stage download to usb0:/GameHub/staging/");
    draw_line(1, 9, COL_TEXT,  "  2. Enforce FAT32 <4 GiB single-file guard");
    draw_line(1, 10, COL_TEXT, "  3. Verify SHA-256 + check target free space");
    draw_line(1, 11, COL_TEXT, "  4. Require explicit User Approval before install");
    draw_line(1, 12, COL_TEXT, "  5. Refresh Aurora library safely");
}

static void render_queue(int32_t cols)
{
    (void)cols;
    draw_line(1, 3, COL_WARN,  "Download Queue: EMPTY / IDLE (Phase 1 Read-Only)");
    draw_line(1, 5, COL_TEXT,  "Planned Queue & Recovery Specification:");
    draw_line(1, 6, COL_TEXT,  "  - Retry backoff : 10s, 20s, 40s, 80s, max 5m");
    draw_line(1, 7, COL_TEXT,  "  - Resume        : Only if server supports Range");
    draw_line(1, 8, COL_TEXT,  "  - Fail Closed   : Stop worker on USB/net error");
    draw_line(1, 9, COL_TEXT,  "  - Checkpoints   : Stored exclusively on usb0:");
    draw_line(1, 10, COL_TEXT, "  - Background    : Separate plugin in later phase");
}

static void render_storage(const AppState *app, int32_t cols)
{
    draw_line(1, 2, COL_MUTED, "Live read-only statvfs() readout (Y: Refresh):");
    int32_t row = 4;
    for (uint32_t i = 0; i < app->drive_count; i++) {
        const DriveInfo *d = &app->drives[i];
        char line[132];
        if (d->mounted) {
            char free_s[24];
            char tot_s[24];
            gh_storage_format_size(d->free_bytes, free_s, sizeof(free_s));
            gh_storage_format_size(d->total_bytes, tot_s, sizeof(tot_s));
            snprintf(line, sizeof(line), "%-21s : %s free / %s (%uK blk)",
                     d->label, free_s, tot_s, (unsigned)(d->block_size / 1024u));
        } else {
            snprintf(line, sizeof(line), "%-21s : Not mounted", d->label);
        }
        char fit[132];
        truncate_str(line, fit, (size_t)(cols - 2));
        draw_line(1, row, d->mounted ? COL_OK : COL_MUTED, fit);
        row += 2;
    }
    draw_line(1, row + 1, COL_WARN, "Note: Dedicated 64GB USB uses FAT32 (<4 GiB max single file).");
}

static void render_settings(const AppState *app, int32_t cols)
{
    (void)cols;
    draw_line(1, 3, COL_ACCENT, "Runtime Configuration (Read-Only in Phase 1)");
    draw_line(1, 5, COL_OK,     "  HDD Write Lock          : ENABLED (Hardcoded)");
    draw_line(1, 6, COL_OK,     "  DashLaunch / launch.ini : UNTOUCHED");
    draw_line(1, 7, COL_OK,     "  Auto-Load Plugin        : DISABLED");
    draw_line(1, 8, COL_OK,     "  Confirm Before Launch   : ENABLED");
    draw_line(1, 9, COL_OK,     "  FTP / File Manager UI   : DISABLED (Use Aurora)");
    draw_line(1, 10, COL_TEXT,  "  Scan Roots              : Content, Games, Homebrew, Apps");

    char log_fit[132];
    snprintf(log_fit, sizeof(log_fit), "  Log File                : %.96s", app->log_path);
    draw_line(1, 12, COL_MUTED, log_fit);
}

static void render_notifications(const AppState *app, int32_t cols, int32_t rows)
{
    draw_line(1, 2, COL_MUTED, "Event & Warning History (no repetitive progress spam):");
    if (app->notification_count == 0) {
        draw_line(1, 4, COL_TEXT, "No notifications recorded.");
        return;
    }

    const int32_t max_rows = rows - 8;
    int32_t scroll = 0;
    clamp_scroll(app->notify_cursor, &scroll, max_rows);

    for (int32_t i = 0; i < max_rows && (scroll + i) < (int32_t)app->notification_count; i++) {
        const int32_t idx = scroll + i;
        const AppNotification *n = &app->notifications[idx];
        const bool sel = (idx == app->notify_cursor);
        uint32_t col = COL_TEXT;
        const char *tag = "INFO";
        if (n->level == GH_NOTIFY_SUCCESS) {
            col = COL_OK;
            tag = "OK  ";
        } else if (n->level == GH_NOTIFY_WARN) {
            col = COL_WARN;
            tag = "WARN";
        } else if (n->level == GH_NOTIFY_ERROR) {
            col = COL_ERR;
            tag = "ERR ";
        }
        char line[132];
        snprintf(line, sizeof(line), "%s [%s] %s", sel ? ">" : " ", tag, n->message);
        char fit[132];
        truncate_str(line, fit, (size_t)(cols - 2));
        draw_line(1, 4 + i, sel ? COL_SELECTED : col, fit);
    }
}

static void render_safety(const AppState *app, int32_t cols)
{
    (void)cols;
    draw_line(1, 3, COL_OK,   "SAFETY CENTER - ACTIVE GUARDRAILS");
    draw_line(1, 5, COL_OK,   "  [PASS] Existing HDD games & Aurora files: READ-ONLY");
    draw_line(1, 6, COL_OK,   "  [PASS] DashLaunch launch.ini modifications: NONE");
    draw_line(1, 7, COL_OK,   "  [PASS] Auto-loading background plugin: NONE");
    draw_line(1, 8, COL_OK,   "  [PASS] Network / download sockets: NOT LINKED");
    draw_line(1, 9, COL_OK,   "  [PASS] Destructive file operations: NOT IMPLEMENTED");
    draw_line(1, 10, app->launched_from_usb ? COL_OK : COL_WARN,
              app->launched_from_usb
                  ? "  [PASS] Launch location check: Dedicated USB detected"
                  : "  [WARN] Verify gamehub.xex is launched from Usb0:");
    draw_line(1, 12, COL_MUTED, "Fail-closed policy: any future write error stops safely.");
}

static void render_about(const AppState *app, int32_t cols)
{
    (void)cols;
    draw_line(1, 3, COL_HEADER, "GameHub for Xbox 360 (RGH / Kernel 17559 / Aurora)");
    draw_line(1, 5, COL_TEXT,   "Version     : v0.1.0 (Phase 1 - Dashboard & Discovery)");
    draw_line(1, 6, COL_TEXT,   "SDK         : xenosworks/xsdk (Open-Source MIT)");
    draw_line(1, 7, COL_TEXT,   "Baseline    : Preserves working gamehub_test.xex");

    char disp[96];
    snprintf(disp, sizeof(disp), "Display     : %ux%u (adaptive layout)",
             (unsigned)app->screen_width, (unsigned)app->screen_height);
    draw_line(1, 8, COL_TEXT, disp);

    char log_s[132];
    snprintf(log_s, sizeof(log_s), "Log Path    : %.110s", app->log_path);
    draw_line(1, 9, COL_MUTED, log_s);
}

static void render_confirm_modal(const AppState *app, int32_t cols, int32_t rows)
{
    if (app->confirm_game_index < 0 || (uint32_t)app->confirm_game_index >= app->game_count) {
        return;
    }
    const GameEntry *g = &app->games[app->confirm_game_index];
    const int32_t mid = rows / 2;

    draw_divider(mid - 3, cols);
    draw_line(2, mid - 2, COL_ACCENT, "CONFIRM LAUNCH (XEX TITLE)");
    char tline[132];
    snprintf(tline, sizeof(tline), "Title: %s", g->title);
    char tfit[132];
    truncate_str(tline, tfit, (size_t)(cols - 4));
    draw_line(2, mid - 1, COL_TEXT, tfit);

    char pline[132];
    snprintf(pline, sizeof(pline), "Path : %.120s", g->path);
    char pfit[132];
    truncate_str(pline, pfit, (size_t)(cols - 4));
    draw_line(2, mid, COL_MUTED, pfit);

    draw_line(2, mid + 2, COL_OK, "Press A to Launch via xsdk_launch  |  Press B to Cancel");
    draw_divider(mid + 3, cols);
}

void gh_ui_render(const AppState *app)
{
    const int32_t cols = (int32_t)(app->screen_width / XSDK_TEXT_CELL_WIDTH);
    const int32_t rows = (int32_t)(app->screen_height / XSDK_TEXT_CELL_HEIGHT);

    xsdk_gpu_set_target(app->screen_width, app->screen_height);
    render_header_footer(app, cols, rows);

    if (app->confirm_launch_open) {
        render_confirm_modal(app, cols, rows);
        return;
    }

    switch (app->active_section) {
    case GH_SECTION_HOME:          render_home(app, cols, rows); break;
    case GH_SECTION_LIBRARY:       render_library(app, cols, rows); break;
    case GH_SECTION_SEARCH:        render_search(app, cols, rows); break;
    case GH_SECTION_COVERS:        render_covers(app, cols); break;
    case GH_SECTION_CATEGORIES:    render_categories(app, cols); break;
    case GH_SECTION_CATALOG:       render_catalog(app, cols, rows); break;
    case GH_SECTION_DOWNLOADS:     render_downloads(cols); break;
    case GH_SECTION_QUEUE:         render_queue(cols); break;
    case GH_SECTION_STORAGE:       render_storage(app, cols); break;
    case GH_SECTION_SETTINGS:      render_settings(app, cols); break;
    case GH_SECTION_NOTIFICATIONS: render_notifications(app, cols, rows); break;
    case GH_SECTION_SAFETY:        render_safety(app, cols); break;
    case GH_SECTION_ABOUT:         render_about(app, cols); break;
    default: break;
    }
}
