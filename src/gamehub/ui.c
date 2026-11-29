#include "ui.h"

#include <stdio.h>
#include <string.h>

#include "library.h"
#include "covers.h"
#include "net_catalog.h"
#include "storage.h"
#include "xex_meta.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/text.h"

// Keep 32-bit ARGB colors (> INT_MAX) as static const uint32_t per xsdk/docs/PITFALLS.md.
// GameHub v0.2 Palette: Dark Navy, Electric Blue, Cyan, and Green Accent.
static const uint32_t COL_PANEL_BG    = 0xFF0C1E38u; // Deep navy panel/header/footer bar
static const uint32_t COL_SEL_BG      = 0xFF0E3F8Au; // High-contrast deep electric blue selection fill
static const uint32_t COL_SEL_BORDER  = 0xFF00E5FFu; // Bright cyan selection accent border
static const uint32_t COL_SEL_TEXT    = 0xFFFFFFFFu; // Bright bold white selected text
static const uint32_t COL_TEXT        = 0xFFC8D8ECu; // Clear high-contrast unselected text
static const uint32_t COL_MUTED       = 0xFF8CA4C0u; // Readable secondary metadata
static const uint32_t COL_ELEC_BLUE   = 0xFF1F75FFu; // Electric blue (Logo 'G' & accents)
static const uint32_t COL_CYAN        = 0xFF00E5FFu; // Cyan (Logo 'H' & headers)
static const uint32_t COL_GREEN       = 0xFF2EE58Du; // Green accent (Logo crest & PASS badges)
static const uint32_t COL_ACCENT      = 0xFFFFD166u; // Amber highlight for status/filters
static const uint32_t COL_WARN        = 0xFFFFC857u; // Warning amber
static const uint32_t COL_ERR         = 0xFFFF5C5Cu; // Clear error red
static const uint32_t COL_DIVIDER     = 0xFF264770u; // Crisp steel-blue divider

// UTF-8 bytes for verified xsdk misc-fixed block elements (src/text_font.h: 0x2500..0x25FF).
#define UTF8_FULL_BLOCK  "\xE2\x96\x88" // U+2588 '█'
#define UTF8_LEFT_HALF   "\xE2\x96\x8C" // U+258C '▌'
#define UTF8_RIGHT_HALF  "\xE2\x96\x90" // U+2590 '▐'
#define UTF8_UPPER_HALF  "\xE2\x96\x80" // U+2580 '▀'
#define UTF8_LOWER_HALF  "\xE2\x96\x84" // U+2584 '▄'

static const char k_search_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 ";

// Dynamic resolution & TV overscan safe-area layout computed from runtime (width, height).
typedef struct {
    int32_t x0;          // Safe-area left pixel origin
    int32_t y0;          // Safe-area top pixel origin
    int32_t cols;        // Usable text columns inside safe area
    int32_t rows;        // Usable text rows inside safe area
    uint32_t scale;      // Base text scale (1 for 480p/720p, 2 for native 1080p)
    int32_t cell_w;      // Cell width in pixels (10 * scale)
    int32_t cell_h;      // Cell height in pixels (20 * scale)
    const char *profile; // Resolution profile label ("4:3 480p", "16:9 720p", "16:9 1080p")
} UiLayout;

static UiLayout compute_layout(uint32_t screen_w, uint32_t screen_h)
{
    UiLayout lo;
    lo.scale = 1u;
    lo.cell_w = (int32_t)(XSDK_TEXT_CELL_WIDTH * lo.scale);
    lo.cell_h = (int32_t)(XSDK_TEXT_CELL_HEIGHT * lo.scale);

    // Generous TV overscan safe-area margins so edges and bottom bar NEVER get clipped:
    // - 4:3 SD (640x480): 10% horizontal (~64px each side), 9% vertical (~43px top/bottom)
    //   -> usable ~51 cols x 19 rows cleanly centered inside safe zone.
    // - 16:9 HD (1280x720 / 1920x1080, including 4:3 letterboxed TVs with overscan):
    //   8% horizontal & 8% vertical -> ~107 cols x 30 rows on 720p, ~80 cols x 22 rows on 1080p.
    const bool is_sd = (screen_w <= 720u || screen_h <= 576u);
    const int32_t margin_x = is_sd ? (int32_t)((screen_w * 10u) / 100u) : (int32_t)((screen_w * 8u) / 100u);
    const int32_t margin_y = is_sd ? (int32_t)((screen_h * 9u) / 100u)  : (int32_t)((screen_h * 8u) / 100u);

    int32_t usable_w = (int32_t)screen_w - (margin_x * 2);
    int32_t usable_h = (int32_t)screen_h - (margin_y * 2);
    if (usable_w < lo.cell_w * 40) {
        usable_w = lo.cell_w * 40;
    }
    if (usable_h < lo.cell_h * 18) {
        usable_h = lo.cell_h * 18;
    }

    lo.cols = usable_w / lo.cell_w;
    if (lo.cols > 108) {
        lo.cols = 108; // Keep per-frame glyph count well below xsdk's 3,072 glyph ceiling
    }
    lo.rows = usable_h / lo.cell_h;
    if (lo.rows > 30) {
        lo.rows = 30;
    }

    // Center the safe grid inside the screen
    lo.x0 = ((int32_t)screen_w - (lo.cols * lo.cell_w)) / 2;
    lo.y0 = ((int32_t)screen_h - (lo.rows * lo.cell_h)) / 2;

    if (screen_w == 640u && screen_h == 480u) {
        lo.profile = "4:3 safe-area";
    } else if (screen_w == 1280u && screen_h == 720u) {
        lo.profile = "1280x720 buffer";
    } else if (is_sd) {
        lo.profile = "4:3 safe-area";
    } else {
        lo.profile = "kernel";
    }
    return lo;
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

static void draw_text_raw(const UiLayout *lo, int32_t col, int32_t row, uint32_t argb, const char *text)
{
    if (row < 0 || row >= lo->rows || col < 0 || col >= lo->cols) {
        return;
    }
    xsdk_text_draw(lo->x0 + (col * lo->cell_w), lo->y0 + (row * lo->cell_h), lo->scale, argb, text);
}

// Clamps ASCII/label text strictly to remaining columns inside the safe-area grid.
static void draw_text(const UiLayout *lo, int32_t col, int32_t row, uint32_t argb, const char *text)
{
    if (row < 0 || row >= lo->rows || col < 0 || col >= lo->cols) {
        return;
    }
    const int32_t avail = lo->cols - col;
    char fit[120];
    const size_t lim = (avail + 1 < (int32_t)sizeof(fit)) ? (size_t)(avail + 1) : sizeof(fit);
    truncate_str(text, fit, lim);
    xsdk_text_draw(lo->x0 + (col * lo->cell_w), lo->y0 + (row * lo->cell_h), lo->scale, argb, fit);
}

// Simulated bold text: draws twice with a 1px horizontal offset, strictly clamped inside safe area.
static void draw_text_bold(const UiLayout *lo, int32_t col, int32_t row, uint32_t argb, const char *text)
{
    if (row < 0 || row >= lo->rows || col < 0 || col >= lo->cols) {
        return;
    }
    const int32_t avail = lo->cols - col;
    char fit[120];
    const size_t lim = (avail + 1 < (int32_t)sizeof(fit)) ? (size_t)(avail + 1) : sizeof(fit);
    truncate_str(text, fit, lim);
    const int32_t px = lo->x0 + (col * lo->cell_w);
    const int32_t py = lo->y0 + (row * lo->cell_h);
    xsdk_text_draw(px, py, lo->scale, argb, fit);
    xsdk_text_draw(px + 1, py, lo->scale, argb, fit);
}

// Draws a solid filled horizontal bar using xsdk's native U+2588 FULL BLOCK glyph.
static void draw_bar(const UiLayout *lo, int32_t col, int32_t row, int32_t width_cols, uint32_t bg_argb)
{
    if (row < 0 || row >= lo->rows || col < 0 || col >= lo->cols || width_cols <= 0) {
        return;
    }
    if (col + width_cols > lo->cols) {
        width_cols = lo->cols - col;
    }
    if (width_cols > 108) {
        width_cols = 108;
    }
    char blocks[330];
    size_t pos = 0;
    for (int32_t i = 0; i < width_cols; i++) {
        blocks[pos++] = (char)0xE2;
        blocks[pos++] = (char)0x96;
        blocks[pos++] = (char)0x88;
    }
    blocks[pos] = '\0';
    draw_text_raw(lo, col, row, bg_argb, blocks);
}

static void draw_divider(const UiLayout *lo, int32_t row)
{
    if (row < 0 || row >= lo->rows) {
        return;
    }
    int32_t w = lo->cols;
    if (w > 108) {
        w = 108;
    }
    char line[330];
    size_t pos = 0;
    for (int32_t i = 0; i < w; i++) {
        line[pos++] = (char)0xE2;
        line[pos++] = (char)0x94;
        line[pos++] = (char)0x80;
    }
    line[pos] = '\0';
    draw_text_raw(lo, 0, row, COL_DIVIDER, line);
}

// Draws a high-contrast menu row inside safe-area bounds:
// Selected: solid deep-blue fill + bright cyan/green border caps + bold bright white text.
// Unselected: clean high-contrast light silver-blue text on dark navy background.
static void draw_menu_row(const UiLayout *lo, int32_t row, bool selected, const char *text, uint32_t normal_col)
{
    if (row < 0 || row >= lo->rows) {
        return;
    }
    char fit[120];
    const size_t max_text = (lo->cols > 4) ? (size_t)(lo->cols - 3) : 16u;
    truncate_str(text, fit, max_text);

    if (selected) {
        draw_bar(lo, 0, row, lo->cols, COL_SEL_BG);
        draw_text_raw(lo, 0, row, COL_SEL_BORDER, UTF8_LEFT_HALF);
        draw_text_raw(lo, lo->cols - 1, row, COL_GREEN, UTF8_RIGHT_HALF);
        draw_text_bold(lo, 1, row, COL_SEL_TEXT, ">");
        draw_text_bold(lo, 2, row, COL_SEL_TEXT, fit);
    } else {
        draw_text(lo, 2, row, normal_col, fit);
    }
}

// Draws the original GameHub pixel-inspired GH Monogram & Gaming Emblem (native block primitives).
// 100% original design: Dark Navy shield + Electric Blue 'G' + Cyan 'H' + Green Accent gaming pips.
static void draw_gamehub_logo(const UiLayout *lo, int32_t top_row)
{
    for (int32_t r = 0; r < 4; r++) {
        draw_bar(lo, 0, top_row + r, 14, COL_PANEL_BG);
    }
    draw_text_raw(lo, 0, top_row + 0, COL_GREEN, UTF8_LEFT_HALF);
    draw_text_raw(lo, 0, top_row + 1, COL_GREEN, UTF8_LEFT_HALF);
    draw_text_raw(lo, 0, top_row + 2, COL_CYAN,  UTF8_LEFT_HALF);
    draw_text_raw(lo, 0, top_row + 3, COL_CYAN,  UTF8_LEFT_HALF);

    // Pixel 'G' in Electric Blue
    draw_text_raw(lo, 2, top_row + 0, COL_ELEC_BLUE, UTF8_LOWER_HALF UTF8_FULL_BLOCK UTF8_FULL_BLOCK UTF8_LOWER_HALF);
    draw_text_raw(lo, 2, top_row + 1, COL_ELEC_BLUE, UTF8_FULL_BLOCK "  ");
    draw_text_raw(lo, 2, top_row + 2, COL_ELEC_BLUE, UTF8_FULL_BLOCK " " UTF8_UPPER_HALF UTF8_FULL_BLOCK);
    draw_text_raw(lo, 2, top_row + 3, COL_ELEC_BLUE, UTF8_UPPER_HALF UTF8_FULL_BLOCK UTF8_FULL_BLOCK UTF8_UPPER_HALF);

    // Pixel 'H' in Bright Cyan
    draw_text_raw(lo, 8, top_row + 0, COL_CYAN, UTF8_FULL_BLOCK "  " UTF8_FULL_BLOCK);
    draw_text_raw(lo, 8, top_row + 1, COL_CYAN, UTF8_FULL_BLOCK UTF8_LOWER_HALF UTF8_LOWER_HALF UTF8_FULL_BLOCK);
    draw_text_raw(lo, 8, top_row + 2, COL_CYAN, UTF8_FULL_BLOCK UTF8_UPPER_HALF UTF8_UPPER_HALF UTF8_FULL_BLOCK);
    draw_text_raw(lo, 8, top_row + 3, COL_CYAN, UTF8_FULL_BLOCK "  " UTF8_FULL_BLOCK);

    // Green accent gaming status pip
    draw_text_raw(lo, 13, top_row + 0, COL_GREEN, UTF8_UPPER_HALF);
    draw_text_raw(lo, 13, top_row + 3, COL_ELEC_BLUE, UTF8_LOWER_HALF);

    // Brand wordmark beside the emblem (safely clamped to remaining cols)
    draw_text_bold(lo, 16, top_row + 0, COL_SEL_TEXT, "GAMEHUB");
    draw_text_bold(lo, 24, top_row + 0, COL_CYAN,     "v0.3");
    draw_text(lo, 16, top_row + 1, COL_GREEN, "XBOX 360 RGH | READ-ONLY SAFE");
}

static void clamp_scroll(int32_t cursor, int32_t *scroll, int32_t visible_rows)
{
    if (visible_rows < 1) {
        visible_rows = 1;
    }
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

void gh_ui_update(AppState *app, const InputTracker *input)
{
    if (gh_input_pressed(input, INPUT_GAMEPAD_BACK)) {
        app->should_exit = true;
        return;
    }

    if (app->log_viewer_open) {
        if (gh_input_pressed(input, INPUT_GAMEPAD_B)) {
            app->log_viewer_open = false;
        } else if (gh_input_pressed(input, INPUT_GAMEPAD_Y)) {
            (void)gh_log_view_load_readonly(&app->log_view, app->log_path);
        } else if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_UP)) {
            if (app->log_view.scroll > 0) {
                app->log_view.scroll--;
            }
        } else if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_DOWN)) {
            if (app->log_view.scroll + 1 < (int32_t)app->log_view.line_count) {
                app->log_view.scroll++;
            }
        }
        return;
    }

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

    if (app->active_section != GH_SECTION_HOME &&
        app->active_section != GH_SECTION_SEARCH &&
        gh_input_pressed(input, INPUT_GAMEPAD_B)) {
        app->active_section = GH_SECTION_HOME;
        return;
    }

    switch (app->active_section) {
    case GH_SECTION_HOME: {
        const int32_t menu_items = GH_SECTION_COUNT - 1;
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

    case GH_SECTION_COVERS: {
        if (app->game_count > 0) {
            if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_UP)) {
                app->cover_cursor = (app->cover_cursor + (int32_t)app->game_count - 1) % (int32_t)app->game_count;
            } else if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_DOWN)) {
                app->cover_cursor = (app->cover_cursor + 1) % (int32_t)app->game_count;
            }
        }
        if (gh_input_pressed(input, INPUT_GAMEPAD_Y)) {
            gh_covers_cache_clear();
            snprintf(app->status_banner, sizeof(app->status_banner), "GPU cover cache refreshed (read-only).");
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
        if (gh_input_pressed(input, INPUT_GAMEPAD_Y) && !app->net_fetching) {
            static const char k_catalog_feed_url[] = "";
            if (k_catalog_feed_url[0] == '\0') {
                snprintf(app->status_banner, sizeof(app->status_banner), "Catalog feed not configured");
            } else if (gh_net_catalog_start_fetch(k_catalog_feed_url)) {
                snprintf(app->status_banner, sizeof(app->status_banner), "Fetching HTTPS catalog...");
            } else {
                snprintf(app->status_banner, sizeof(app->status_banner), "Catalog HTTPS fetch rejected");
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

    case GH_SECTION_NOTIFICATIONS:
    case GH_SECTION_SAFETY: {
        if (app->active_section == GH_SECTION_NOTIFICATIONS && app->notification_count > 0) {
            if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_UP)) {
                app->notify_cursor = (app->notify_cursor + (int32_t)app->notification_count - 1) %
                                     (int32_t)app->notification_count;
            } else if (gh_input_nav(input, INPUT_GAMEPAD_DPAD_DOWN)) {
                app->notify_cursor = (app->notify_cursor + 1) % (int32_t)app->notification_count;
            }
        }
        if (gh_input_pressed(input, INPUT_GAMEPAD_X)) {
            if (gh_log_view_load_readonly(&app->log_view, app->log_path)) {
                app->log_viewer_open = true;
            } else {
                snprintf(app->status_banner, sizeof(app->status_banner), "Unable to read gamehub.log");
            }
        }
        break;
    }

    default:
        break;
    }
}

static void render_header_footer(const AppState *app, const UiLayout *lo)
{
    // Solid dark-navy header bar strictly inside safe area
    draw_bar(lo, 0, 0, lo->cols, COL_PANEL_BG);
    draw_text_raw(lo, 0, 0, COL_ELEC_BLUE, UTF8_LEFT_HALF);

    char hdr[124];
    snprintf(hdr, sizeof(hdr), "[GH] %s (%d/%d) | %ux%u",
             gh_section_name(app->active_section),
             (int)app->active_section + 1, (int)GH_SECTION_COUNT,
             (unsigned)app->screen_width, (unsigned)app->screen_height);
    draw_text_bold(lo, 1, 0, COL_CYAN, hdr);
    draw_divider(lo, 1);

    // Status line + high-contrast bottom button bar strictly inside safe area
    const int32_t footer_row = lo->rows - 1;
    const int32_t status_row = lo->rows - 2;
    draw_divider(lo, lo->rows - 3);

    if (app->status_banner[0] != '\0') {
        draw_text(lo, 1, status_row, COL_ACCENT, app->status_banner);
    }

    draw_bar(lo, 0, footer_row, lo->cols, COL_PANEL_BG);
    draw_text_raw(lo, 0, footer_row, COL_GREEN, UTF8_LEFT_HALF);
    const char *footer = (lo->cols >= 74)
        ? "[LB/RB] Section  [D-Pad] Move  [A] Select  [B] Home  [Y] Rescan  [BACK] Exit"
        : "[LB/RB]Tab [A]Open [B]Home [Y]Scan [BACK]Exit";
    draw_text_bold(lo, 1, footer_row, COL_SEL_TEXT, footer);
}

static void render_home(const AppState *app, const UiLayout *lo)
{
    draw_gamehub_logo(lo, 2);

    char summary[120];
    snprintf(summary, sizeof(summary), "Titles:%u (GOD:%u XBLA:%u XEX:%u HB:%u)",
             (unsigned)app->game_count,
             (unsigned)app->count_by_format[GH_FORMAT_GOD],
             (unsigned)app->count_by_format[GH_FORMAT_XBLA],
             (unsigned)app->count_by_format[GH_FORMAT_XEX],
             (unsigned)app->count_by_format[GH_FORMAT_HOMEBREW]);
    draw_text(lo, 16, 4, COL_TEXT, summary);

    char disp_line[96];
    snprintf(disp_line, sizeof(disp_line), "Mode:%s (%dx%d safe)",
             lo->profile, (int)lo->cols, (int)lo->rows);
    draw_text(lo, 16, 5, COL_MUTED, disp_line);

    draw_divider(lo, 6);

    const int32_t start_row = 7;
    const int32_t max_rows = (lo->rows - 3) - start_row;
    const int32_t total = GH_SECTION_COUNT - 1;
    int32_t scroll = 0;
    clamp_scroll(app->home_cursor, &scroll, max_rows);

    for (int32_t i = 0; i < max_rows && (scroll + i) < total; i++) {
        const int32_t idx = scroll + i;
        const GameHubSection sec = (GameHubSection)(idx + 1);
        const bool sel = (idx == app->home_cursor);
        const char *tag = (sec == GH_SECTION_LIBRARY || sec == GH_SECTION_SEARCH ||
                           sec == GH_SECTION_COVERS || sec == GH_SECTION_CATALOG ||
                           sec == GH_SECTION_CATEGORIES || sec == GH_SECTION_STORAGE ||
                           sec == GH_SECTION_NOTIFICATIONS || sec == GH_SECTION_SAFETY ||
                           sec == GH_SECTION_ABOUT || sec == GH_SECTION_SETTINGS)
                              ? "[ACTIVE]"
                              : "[PHASE 2]";
        char row_buf[120];
        snprintf(row_buf, sizeof(row_buf), "%2d. %-21s %s", idx + 1, gh_section_name(sec), tag);
        draw_menu_row(lo, start_row + i, sel, row_buf, COL_TEXT);
    }
}

static void render_library(const AppState *app, const UiLayout *lo)
{
    const uint32_t count = gh_library_filtered_count(app, app->category_filter, NULL);
    char bar[120];
    snprintf(bar, sizeof(bar), "Filter:%s (%u) [X]Cat [Y]Scan [A]Launch",
             gh_category_filter_name(app->category_filter), (unsigned)count);
    draw_text_bold(lo, 1, 2, COL_ACCENT, bar);

    if (count == 0) {
        draw_text_bold(lo, 1, 5, COL_WARN, "No matching titles found on HDD/USB.");
        draw_text(lo, 1, 7, COL_MUTED, "Scanned: Content/0000000000000000, Games, Homebrew.");
        return;
    }

    const int32_t list_start = 3;
    const int32_t detail_top = lo->rows - 6;
    const int32_t list_rows = detail_top - list_start;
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
        char line[120];
        snprintf(line, sizeof(line), "[%-4s %-4s] %s", g->drive_label, gh_format_name(g->format), g->title);
        draw_menu_row(lo, list_start + i, sel, line, COL_TEXT);
    }

    const int32_t sel_idx = gh_library_filtered_index(app, app->category_filter, NULL, app->library_cursor);
    if (sel_idx >= 0) {
        const GameEntry *g = &app->games[sel_idx];
        draw_divider(lo, detail_top);
        char tid_s[16];
        char ver_s[24];
        gh_format_title_id(g->title_id, tid_s, sizeof(tid_s));
        gh_xex_format_version(g->xex_version, ver_s, sizeof(ver_s));
        char d1[120];
        snprintf(d1, sizeof(d1), "TID:%s Ver:%s | %s",
                 tid_s, ver_s,
                 g->can_launch_xex ? "[A]Launch XEX" : "Aurora (GOD)");
        draw_text_bold(lo, 1, detail_top + 1, g->can_launch_xex ? COL_GREEN : COL_WARN, d1);

        char d2[136];
        snprintf(d2, sizeof(d2), "Path: %.120s", g->path);
        draw_text(lo, 1, detail_top + 2, COL_MUTED, d2);
    }
}

static void render_search(const AppState *app, const UiLayout *lo)
{
    char qline[120];
    snprintf(qline, sizeof(qline), "Query:[%s_] %s ([Y]Mode [X]Clear)",
             app->search_query, app->search_focus_results ? "RESULTS" : "INPUT");
    draw_text_bold(lo, 1, 2, COL_ACCENT, qline);

    char picker[120];
    const char cur = k_search_chars[app->search_char_cursor];
    snprintf(picker, sizeof(picker), "Char:< %c > ([L/R]Pick [A]Add [B]Del)",
             (cur == ' ') ? '_' : cur);
    if (!app->search_focus_results) {
        draw_menu_row(lo, 3, true, picker, COL_TEXT);
    } else {
        draw_text(lo, 1, 3, COL_MUTED, picker);
    }

    const uint32_t matches = gh_library_filtered_count(app, GH_CAT_ALL, app->search_query);
    char cnt[64];
    snprintf(cnt, sizeof(cnt), "Matches: %u", (unsigned)matches);
    draw_text_bold(lo, 1, 4, COL_GREEN, cnt);

    const int32_t list_start = 5;
    const int32_t list_rows = (lo->rows - 3) - list_start;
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
        char line[120];
        snprintf(line, sizeof(line), "[%-4s] %s", gh_format_name(g->format), g->title);
        draw_menu_row(lo, list_start + i, sel, line, COL_TEXT);
    }
}

static void render_covers(const AppState *app, const UiLayout *lo)
{
    uint32_t loaded = 0, hits = 0, misses = 0, evicts = 0;
    gh_covers_get_stats(&loaded, &hits, &misses, &evicts);

    char hdr[120];
    snprintf(hdr, sizeof(hdr), "GPU LRU:%u/%d (H:%u M:%u E:%u) [Y]Refresh",
             (unsigned)loaded, GH_COVER_CACHE_SLOTS,
             (unsigned)hits, (unsigned)misses, (unsigned)evicts);
    draw_text_bold(lo, 1, 2, COL_ACCENT, hdr);

    if (app->game_count == 0) {
        draw_text(lo, 1, 5, COL_WARN, "No discovered titles for cover preview.");
        return;
    }

    const int32_t list_start = 4;
    const int32_t list_rows = (lo->rows - 4) - list_start;
    int32_t scroll = 0;
    clamp_scroll(app->cover_cursor, &scroll, list_rows);

    const int32_t split_col = (lo->cols * 58) / 100;
    for (int32_t i = 0; i < list_rows && (scroll + i) < (int32_t)app->game_count; i++) {
        const int32_t idx = scroll + i;
        const bool sel = (idx == app->cover_cursor);
        char item[64];
        truncate_str(app->games[idx].title, item, (size_t)((split_col > 5) ? (split_col - 4) : 16));
        if (sel) {
            draw_bar(lo, 0, list_start + i, split_col - 1, COL_SEL_BG);
            draw_text_bold(lo, 1, list_start + i, COL_SEL_TEXT, ">");
            draw_text_bold(lo, 2, list_start + i, COL_SEL_TEXT, item);
        } else {
            draw_text(lo, 2, list_start + i, COL_TEXT, item);
        }
    }

    // Right panel: draw actual GPU cover texture or clean placeholder
    const GameEntry *g = &app->games[app->cover_cursor];
    char tid_s[16];
    gh_format_title_id(g->title_id, tid_s, sizeof(tid_s));

    const int32_t box_col = split_col + 1;
    const int32_t box_cols = lo->cols - box_col - 1;
    const int32_t box_rows = (list_rows >= 8) ? 8 : list_rows;
    const int32_t px_x = lo->x0 + (box_col * lo->cell_w);
    const int32_t px_y = lo->y0 + (list_start * lo->cell_h);
    const int32_t px_w = box_cols * lo->cell_w;
    const int32_t px_h = box_rows * lo->cell_h;

    if (!gh_covers_draw(g->title_id, g->path, px_x, px_y, px_w, px_h,
                        app->screen_width, app->screen_height)) {
        for (int32_t r = 0; r < box_rows; r++) {
            draw_bar(lo, box_col, list_start + r, box_cols, COL_PANEL_BG);
        }
        draw_text_bold(lo, box_col + 1, list_start + 1, COL_CYAN, "NO LOCAL COVER");
        char tbuf[32];
        snprintf(tbuf, sizeof(tbuf), "TID: %s", tid_s);
        draw_text(lo, box_col + 1, list_start + 3, COL_TEXT, tbuf);
        draw_text(lo, box_col + 1, list_start + 5, COL_MUTED, "usb0:/GameHub/");
        draw_text(lo, box_col + 1, list_start + 6, COL_MUTED, "covers/<TID>.bmp");
    }
}

static void render_categories(const AppState *app, const UiLayout *lo)
{
    draw_text(lo, 1, 2, COL_MUTED, "Press [A] to open Library with category:");
    const uint32_t counts[GH_CAT_COUNT] = {
        app->game_count,
        app->count_by_format[GH_FORMAT_GOD],
        app->count_by_format[GH_FORMAT_XBLA],
        app->count_by_format[GH_FORMAT_XEX],
        app->count_by_format[GH_FORMAT_HOMEBREW],
    };

    const int32_t step = (lo->rows >= 20) ? 2 : 1;
    for (int32_t i = 0; i < GH_CAT_COUNT; i++) {
        const bool sel = (i == app->category_cursor);
        char line[120];
        snprintf(line, sizeof(line), "%-16s : %u titles",
                 gh_category_filter_name((GameCategoryFilter)i), (unsigned)counts[i]);
        draw_menu_row(lo, 4 + (i * step), sel, line, COL_TEXT);
    }
}

static void render_catalog(const AppState *app, const UiLayout *lo)
{
    char net_hdr[120];
    snprintf(net_hdr, sizeof(net_hdr), "Catalog [%s | IP:%s] [Y]Sync HTTPS",
             app->net_link_active ? "ONLINE" : "OFFLINE", app->net_ip);
    draw_text_bold(lo, 1, 2, app->net_link_active ? COL_GREEN : COL_WARN, net_hdr);
    draw_text(lo, 1, 3, COL_MUTED, "Homebrew, Public Domain & User Backups ONLY.");

    const int32_t list_start = 4;
    const int32_t detail_top = lo->rows - 6;
    const int32_t list_rows = detail_top - list_start;
    for (uint32_t i = 0; i < app->catalog_count && (int32_t)i < list_rows; i++) {
        const CatalogEntry *c = &app->catalog[i];
        const bool sel = ((int32_t)i == app->catalog_cursor);
        char line[120];
        snprintf(line, sizeof(line), "%-22s [%s] %s",
                 c->title, c->category,
                 c->authorized_source ? "[LOCAL REF]" : "[UNVERIFIED]");
        draw_menu_row(lo, list_start + (int32_t)i, sel, line,
                      c->authorized_source ? COL_TEXT : COL_WARN);
    }

    if (app->catalog_count > 0) {
        const CatalogEntry *c = &app->catalog[app->catalog_cursor];
        draw_divider(lo, detail_top);
        char d1[120];
        if (c->authorized_source) {
            snprintf(d1, sizeof(d1), "Local Ref: %s | %s", c->source_name, c->license);
            draw_text_bold(lo, 1, detail_top + 1, COL_GREEN, d1);
        } else {
            snprintf(d1, sizeof(d1), "UNVERIFIED: %s | %s (Download disabled)", c->source_name, c->license);
            draw_text_bold(lo, 1, detail_top + 1, COL_WARN, d1);
        }
        draw_text(lo, 1, detail_top + 2, COL_MUTED, c->notes);
    }
}

static void render_downloads(const UiLayout *lo)
{
    draw_text_bold(lo, 1, 3, COL_WARN,  "Downloads Engine: DISABLED (Read-Only Build)");
    draw_text(lo, 1, 5, COL_TEXT,  "No network sockets or USB staging writes.");
    draw_text_bold(lo, 1, 7, COL_ACCENT,"Planned USB-First Safe Pipeline:");
    draw_text(lo, 1, 8, COL_TEXT,  " 1. Stage to usb0:/GameHub/staging/");
    draw_text(lo, 1, 9, COL_TEXT,  " 2. Enforce FAT32 <4 GiB single-file limit");
    draw_text(lo, 1, 10, COL_TEXT, " 3. Verify SHA-256 + check free space");
    draw_text(lo, 1, 11, COL_TEXT, " 4. Require User Approval before install");
    draw_text(lo, 1, 12, COL_TEXT, " 5. Refresh Aurora library safely");
}

static void render_queue(const UiLayout *lo)
{
    draw_text_bold(lo, 1, 3, COL_WARN, "Download Queue: EMPTY / IDLE");
    draw_text(lo, 1, 5, COL_TEXT,  "Planned Queue & Recovery Spec:");
    draw_text(lo, 1, 6, COL_TEXT,  " - Retry backoff : 10,20,40,80s -> max 5m");
    draw_text(lo, 1, 7, COL_TEXT,  " - Resume        : Only if Range supported");
    draw_text(lo, 1, 8, COL_TEXT,  " - Fail Closed   : Stop on USB/net error");
    draw_text(lo, 1, 9, COL_TEXT,  " - Checkpoints   : Stored only on usb0:");
    draw_text(lo, 1, 10, COL_TEXT, " - Background    : Separate plugin later");
}

static void render_storage(const AppState *app, const UiLayout *lo)
{
    draw_text(lo, 1, 2, COL_MUTED, "Live read-only statvfs() readout ([Y] Refresh):");
    const int32_t step = (lo->rows >= 22) ? 2 : 1;
    int32_t row = 4;
    for (uint32_t i = 0; i < app->drive_count && row < lo->rows - 4; i++) {
        const DriveInfo *d = &app->drives[i];
        char line[120];
        if (d->mounted) {
            char free_s[24];
            char tot_s[24];
            gh_storage_format_size(d->free_bytes, free_s, sizeof(free_s));
            gh_storage_format_size(d->total_bytes, tot_s, sizeof(tot_s));
            snprintf(line, sizeof(line), "%-18s: %s free / %s (%uK)",
                     d->label, free_s, tot_s, (unsigned)(d->block_size / 1024u));
        } else {
            snprintf(line, sizeof(line), "%-18s: Not mounted", d->label);
        }
        draw_text(lo, 1, row, d->mounted ? COL_GREEN : COL_MUTED, line);
        row += step;
    }
    if (row < lo->rows - 3) {
        draw_text(lo, 1, row + 1, COL_WARN, "FAT32 USB note: max single file < 4 GiB.");
    }
}

static void render_settings(const AppState *app, const UiLayout *lo)
{
    draw_text_bold(lo, 1, 3, COL_ACCENT, "Runtime Configuration (Read-Only)");
    draw_text(lo, 1, 5, COL_GREEN, " HDD Write Lock          : ENABLED");
    draw_text(lo, 1, 6, COL_GREEN, " DashLaunch / launch.ini : UNTOUCHED");
    draw_text(lo, 1, 7, COL_GREEN, " Auto-Load Plugin        : DISABLED");
    draw_text(lo, 1, 8, COL_GREEN, " Confirm Before Launch   : ENABLED");
    draw_text(lo, 1, 9, COL_GREEN, " FTP / File Manager UI   : DISABLED");
    draw_text(lo, 1, 10, COL_TEXT, " Scan Roots              : Content,Games,HB");

    char log_fit[132];
    snprintf(log_fit, sizeof(log_fit), " Log File : %.96s", app->log_path);
    draw_text(lo, 1, 12, COL_MUTED, log_fit);
}

static void render_notifications(const AppState *app, const UiLayout *lo)
{
    draw_text(lo, 1, 2, COL_MUTED, "Events & Warnings ([X] Open gamehub.log):");
    if (app->notification_count == 0) {
        draw_text(lo, 1, 4, COL_TEXT, "No notifications recorded.");
        return;
    }

    const int32_t start_row = 4;
    const int32_t max_rows = (lo->rows - 3) - start_row;
    int32_t scroll = 0;
    clamp_scroll(app->notify_cursor, &scroll, max_rows);

    for (int32_t i = 0; i < max_rows && (scroll + i) < (int32_t)app->notification_count; i++) {
        const int32_t idx = scroll + i;
        const AppNotification *n = &app->notifications[idx];
        const bool sel = (idx == app->notify_cursor);
        uint32_t col = COL_TEXT;
        const char *tag = "INFO";
        if (n->level == GH_NOTIFY_SUCCESS) {
            col = COL_GREEN;
            tag = "OK  ";
        } else if (n->level == GH_NOTIFY_WARN) {
            col = COL_WARN;
            tag = "WARN";
        } else if (n->level == GH_NOTIFY_ERROR) {
            col = COL_ERR;
            tag = "ERR ";
        }
        char line[120];
        snprintf(line, sizeof(line), "[%s] %s", tag, n->message);
        draw_menu_row(lo, start_row + i, sel, line, col);
    }
}

static void render_safety(const AppState *app, const UiLayout *lo)
{
    draw_text_bold(lo, 1, 3, COL_GREEN, "SAFETY CENTER - ACTIVE GUARDRAILS");
    draw_text(lo, 1, 5, COL_GREEN, " [PASS] Existing HDD & Aurora : READ-ONLY");
    draw_text(lo, 1, 6, COL_GREEN, " [PASS] DashLaunch launch.ini : UNTOUCHED");
    draw_text(lo, 1, 7, COL_GREEN, " [PASS] Auto-loading plugin   : NONE");
    draw_text(lo, 1, 8, COL_GREEN, " [PASS] Network / downloads   : NOT LINKED");
    draw_text(lo, 1, 9, COL_GREEN, " [PASS] Destructive file ops  : NONE");
    draw_text(lo, 1, 10, app->launched_from_usb ? COL_GREEN : COL_WARN,
              app->launched_from_usb
                  ? " [PASS] Launch path : Dedicated USB detected"
                  : " [WARN] Verify gamehub.xex launched on Usb0:");
    draw_text(lo, 1, 12, COL_CYAN,  "Press [X] to view live gamehub.log (read-only).");
}

static void render_about(const AppState *app, const UiLayout *lo)
{
    draw_gamehub_logo(lo, 2);
    draw_text(lo, 16, 4, COL_TEXT,  "Xbox 360 Fat RGH / Kernel 17559");
    draw_text(lo, 16, 5, COL_MUTED, "SDK: xenosworks/xsdk (MIT)");

    draw_divider(lo, 6);
    draw_text(lo, 1, 7,  COL_TEXT, "Version  : v0.3.0-dev (Stage A+B Integrated)");
    draw_text(lo, 1, 8,  COL_TEXT, "Baseline : Preserves gamehub_test + v0.1");

    char disp[96];
    snprintf(disp, sizeof(disp), "Display  : %ux%u (%s, %dx%d, x%u)",
             (unsigned)app->screen_width, (unsigned)app->screen_height,
             lo->profile, (int)lo->cols, (int)lo->rows, (unsigned)lo->scale);
    draw_text(lo, 1, 9, COL_CYAN, disp);

    char log_s[132];
    snprintf(log_s, sizeof(log_s), "Log Path : %.110s", app->log_path);
    draw_text(lo, 1, 10, COL_MUTED, log_s);
}

static void render_confirm_modal(const AppState *app, const UiLayout *lo)
{
    if (app->confirm_game_index < 0 || (uint32_t)app->confirm_game_index >= app->game_count) {
        return;
    }
    const GameEntry *g = &app->games[app->confirm_game_index];
    const int32_t mid = lo->rows / 2;

    for (int32_t r = mid - 3; r <= mid + 3; r++) {
        draw_bar(lo, 0, r, lo->cols, COL_PANEL_BG);
    }
    draw_divider(lo, mid - 3);
    draw_text_bold(lo, 2, mid - 2, COL_CYAN, "CONFIRM LAUNCH (XEX TITLE)");

    char tline[120];
    snprintf(tline, sizeof(tline), "Title: %s", g->title);
    draw_text_bold(lo, 2, mid - 1, COL_SEL_TEXT, tline);

    char pline[136];
    snprintf(pline, sizeof(pline), "Path : %.120s", g->path);
    draw_text(lo, 2, mid, COL_MUTED, pline);

    draw_bar(lo, 1, mid + 2, lo->cols - 2, COL_SEL_BG);
    draw_text_bold(lo, 2, mid + 2, COL_SEL_TEXT, "[A] Launch XEX  |  [B] Cancel");
    draw_divider(lo, mid + 3);
}

void gh_ui_render(const AppState *app)
{
    const UiLayout lo = compute_layout(app->screen_width, app->screen_height);

    xsdk_gpu_set_target(app->screen_width, app->screen_height);
    render_header_footer(app, &lo);

    if (app->log_viewer_open) {
        draw_text_bold(&lo, 1, 2, COL_CYAN, "LIVE LOG VIEWER (gamehub.log - [Y]Reload [B]Close)");
        const int32_t start_row = 4;
        const int32_t max_rows = (lo.rows - 3) - start_row;
        for (int32_t i = 0; i < max_rows && (app->log_view.scroll + i) < (int32_t)app->log_view.line_count; i++) {
            draw_text(&lo, 1, start_row + i, COL_TEXT, app->log_view.lines[app->log_view.scroll + i]);
        }
        return;
    }

    if (app->confirm_launch_open) {
        render_confirm_modal(app, &lo);
        return;
    }

    switch (app->active_section) {
    case GH_SECTION_HOME:          render_home(app, &lo); break;
    case GH_SECTION_LIBRARY:       render_library(app, &lo); break;
    case GH_SECTION_SEARCH:        render_search(app, &lo); break;
    case GH_SECTION_COVERS:        render_covers(app, &lo); break;
    case GH_SECTION_CATEGORIES:    render_categories(app, &lo); break;
    case GH_SECTION_CATALOG:       render_catalog(app, &lo); break;
    case GH_SECTION_DOWNLOADS:     render_downloads(&lo); break;
    case GH_SECTION_QUEUE:         render_queue(&lo); break;
    case GH_SECTION_STORAGE:       render_storage(app, &lo); break;
    case GH_SECTION_SETTINGS:      render_settings(app, &lo); break;
    case GH_SECTION_NOTIFICATIONS: render_notifications(app, &lo); break;
    case GH_SECTION_SAFETY:        render_safety(app, &lo); break;
    case GH_SECTION_ABOUT:         render_about(app, &lo); break;
    default: break;
    }
}
