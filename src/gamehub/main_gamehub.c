#include "app.h"
#include "catalog.h"
#include "covers.h"
#include "input.h"
#include "library.h"
#include "net_catalog.h"
#include "storage.h"
#include "ui.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/text.h"

enum {
    GH_BUFFERS = 2,
    GH_SWAP_INTERVAL = 1,
    GH_BEGIN_TIMEOUT_MS = 5000,
};

// Deep dark navy backdrop for strong text & selection contrast on SD and HD TVs.
static const uint32_t GH_CLEAR_ARGB = 0xFF081222u;

// Keep AppState static in BSS (off the 1 MB main thread stack per xsdk docs/PITFALLS.md).
static AppState g_app;
static InputTracker g_input;

static bool contains_ci_word(const char *s, const char *word)
{
    const size_t wlen = strlen(word);
    for (const char *p = s; *p != '\0'; p++) {
        size_t i = 0;
        while (i < wlen && p[i] != '\0' &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)word[i])) {
            i++;
        }
        if (i == wlen) {
            return true;
        }
    }
    return false;
}

void gh_notify_add(AppState *app, NotifyLevel level, const char *msg)
{
    if (app->notification_count >= GH_MAX_NOTIFICATIONS) {
        memmove(&app->notifications[0], &app->notifications[1],
                sizeof(app->notifications[0]) * (GH_MAX_NOTIFICATIONS - 1));
        app->notification_count = GH_MAX_NOTIFICATIONS - 1;
    }
    AppNotification *n = &app->notifications[app->notification_count++];
    n->level = level;
    snprintf(n->message, sizeof(n->message), "%s", msg);
}

const char *gh_section_name(GameHubSection section)
{
    switch (section) {
    case GH_SECTION_HOME:          return "Home Dashboard";
    case GH_SECTION_LIBRARY:       return "My Games Library";
    case GH_SECTION_SEARCH:        return "Game Search";
    case GH_SECTION_COVERS:        return "Game Covers";
    case GH_SECTION_CATEGORIES:    return "Game Categories";
    case GH_SECTION_CATALOG:       return "Game Catalog";
    case GH_SECTION_DOWNLOADS:     return "Downloads";
    case GH_SECTION_QUEUE:         return "Download Queue";
    case GH_SECTION_STORAGE:       return "Storage Information";
    case GH_SECTION_SETTINGS:      return "Settings";
    case GH_SECTION_NOTIFICATIONS: return "Notifications";
    case GH_SECTION_SAFETY:        return "Safety Center";
    case GH_SECTION_ABOUT:         return "About GameHub";
    default:                       return "GameHub";
    }
}

const char *gh_format_name(GameFormat fmt)
{
    switch (fmt) {
    case GH_FORMAT_GOD:      return "GOD";
    case GH_FORMAT_XBLA:     return "XBLA";
    case GH_FORMAT_XEX:      return "XEX";
    case GH_FORMAT_HOMEBREW: return "HB";
    default:                 return "UNK";
    }
}

const char *gh_category_filter_name(GameCategoryFilter filter)
{
    switch (filter) {
    case GH_CAT_ALL:      return "All Titles";
    case GH_CAT_GOD:      return "GOD (00007000)";
    case GH_CAT_XBLA:     return "XBLA (000D0000)";
    case GH_CAT_XEX:      return "Extracted XEX";
    case GH_CAT_HOMEBREW: return "Homebrew";
    default:              return "All Titles";
    }
}

int main(void)
{
    memset(&g_app, 0, sizeof(g_app));
    gh_input_init(&g_input);

    const char *lp = xsdk_log_path();
    snprintf(g_app.log_path, sizeof(g_app.log_path), "%s", (lp != NULL) ? lp : "game:\\gamehub.log");
    g_app.launched_from_usb = contains_ci_word(g_app.log_path, "usb") ||
                              contains_ci_word(g_app.log_path, "mass");

    xsdk_log_write("gamehub: v0.3.0-dev startup (Stage A+B: XEX2 Meta, GPU Covers, Log Viewer, HTTPS Catalog)");
    xsdk_log_write("gamehub: active log path: %s", g_app.log_path);
    gh_notify_add(&g_app, GH_NOTIFY_INFO, "GameHub v0.3-dev started in Read-Only Safety Mode.");
    if (!g_app.launched_from_usb) {
        gh_notify_add(&g_app, GH_NOTIFY_WARN, "Log path is generic (game:); verify Usb0: launch.");
    }

    NTSTATUS status = xsdk_gpu_open();
    if (!NT_SUCCESS(status)) {
        xsdk_log_write("gamehub: xsdk_gpu_open failed: 0x%08X", (unsigned)status);
        return 1;
    }

    uint32_t width = 0;
    uint32_t height = 0;
    status = xsdk_present_open(XSDK_DISPLAY_720P, GH_BUFFERS, GH_SWAP_INTERVAL, &width, &height);
    if (!NT_SUCCESS(status)) {
        xsdk_log_write("gamehub: xsdk_present_open failed: 0x%08X", (unsigned)status);
        (void)xsdk_gpu_close();
        return 1;
    }

    status = xsdk_text_open();
    if (!NT_SUCCESS(status)) {
        xsdk_log_write("gamehub: xsdk_text_open failed: 0x%08X", (unsigned)status);
        xsdk_present_close();
        (void)xsdk_gpu_close();
        return 1;
    }

    if (!gh_covers_gpu_open()) {
        gh_notify_add(&g_app, GH_NOTIFY_WARN, "GPU cover shader init failed; using placeholders.");
    }

    g_app.screen_width = width;
    g_app.screen_height = height;
    xsdk_log_write("gamehub: display ready (%ux%u)", (unsigned)width, (unsigned)height);

    // Initialize read-only subsystems + Stage B non-blocking network state
    gh_catalog_init(&g_app);
    gh_storage_refresh(&g_app);
    gh_library_scan_readonly(&g_app);

    gh_net_catalog_init();
    NetCatalogState net_st;
    gh_net_catalog_probe_link(&net_st);
    g_app.net_link_active = net_st.link_active;
    snprintf(g_app.net_ip, sizeof(g_app.net_ip), "%s", net_st.ip_str);
    snprintf(g_app.net_status_line, sizeof(g_app.net_status_line), "%s", net_st.last_message);

    while (!g_app.should_exit) {
        if (gh_net_catalog_poll(&g_app, &net_st)) {
            g_app.net_link_active = net_st.link_active;
            g_app.net_fetching = (net_st.status == GH_NET_FETCHING);
            snprintf(g_app.net_ip, sizeof(g_app.net_ip), "%s", net_st.ip_str);
            snprintf(g_app.net_status_line, sizeof(g_app.net_status_line), "%s", net_st.last_message);
        } else {
            g_app.net_fetching = (net_st.status == GH_NET_FETCHING);
        }

        gh_input_poll(&g_input);
        gh_ui_update(&g_app, &g_input);
        if (g_app.should_exit) {
            break;
        }

        uint32_t address = 0;
        status = xsdk_present_begin(&address, GH_BEGIN_TIMEOUT_MS);
        if (!NT_SUCCESS(status)) {
            xsdk_log_write("gamehub: xsdk_present_begin failed: 0x%08X", (unsigned)status);
            break;
        }

        gh_ui_render(&g_app);
        xsdk_gpu_resolve(address, width, height, GH_CLEAR_ARGB);
        xsdk_present_end();
    }

    gh_net_catalog_shutdown();
    gh_covers_gpu_close();
    xsdk_text_close();
    xsdk_present_close();
    status = xsdk_gpu_close();
    if (!NT_SUCCESS(status)) {
        xsdk_log_write("gamehub: xsdk_gpu_close failed: 0x%08X", (unsigned)status);
        return 1;
    }

    xsdk_log_write("gamehub: shutdown complete");
    return 0;
}
