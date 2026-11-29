#ifndef GAMEHUB_APP_H
#define GAMEHUB_APP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "log_view.h"

enum {
    GH_MAX_GAMES = 256,
    GH_MAX_DRIVES = 5,
    GH_MAX_CATALOG = 16,
    GH_MAX_NOTIFICATIONS = 32,
    GH_MAX_TITLE_LEN = 64,
    GH_MAX_PATH_LEN = 256,
    GH_MAX_SEARCH_LEN = 32,
    GH_MAX_MSG_LEN = 96,
};

typedef enum {
    GH_SECTION_HOME = 0,
    GH_SECTION_LIBRARY,
    GH_SECTION_SEARCH,
    GH_SECTION_COVERS,
    GH_SECTION_CATEGORIES,
    GH_SECTION_CATALOG,
    GH_SECTION_DOWNLOADS,
    GH_SECTION_QUEUE,
    GH_SECTION_STORAGE,
    GH_SECTION_SETTINGS,
    GH_SECTION_NOTIFICATIONS,
    GH_SECTION_SAFETY,
    GH_SECTION_ABOUT,
    GH_SECTION_COUNT
} GameHubSection;

typedef enum {
    GH_FORMAT_GOD = 0,
    GH_FORMAT_XBLA,
    GH_FORMAT_XEX,
    GH_FORMAT_HOMEBREW,
    GH_FORMAT_COUNT
} GameFormat;

typedef enum {
    GH_CAT_ALL = 0,
    GH_CAT_GOD,
    GH_CAT_XBLA,
    GH_CAT_XEX,
    GH_CAT_HOMEBREW,
    GH_CAT_COUNT
} GameCategoryFilter;

typedef enum {
    GH_NOTIFY_INFO = 0,
    GH_NOTIFY_WARN,
    GH_NOTIFY_SUCCESS,
    GH_NOTIFY_ERROR
} NotifyLevel;

typedef struct {
    char title[GH_MAX_TITLE_LEN];
    char path[GH_MAX_PATH_LEN];
    char drive_label[12];
    uint32_t title_id;
    uint32_t content_type;
    uint32_t xex_version;
    GameFormat format;
    bool can_launch_xex;
} GameEntry;

typedef struct {
    char drive_root[12];
    char label[24];
    bool mounted;
    uint64_t total_bytes;
    uint64_t free_bytes;
    uint32_t block_size;
} DriveInfo;

typedef struct {
    char title[GH_MAX_TITLE_LEN];
    char category[20];
    char license[24];
    char source_name[40];
    char notes[GH_MAX_MSG_LEN];
    bool authorized_source;
} CatalogEntry;

typedef struct {
    NotifyLevel level;
    char message[GH_MAX_MSG_LEN];
} AppNotification;

typedef struct {
    uint32_t screen_width;
    uint32_t screen_height;
    char log_path[GH_MAX_PATH_LEN];
    bool launched_from_usb;

    GameHubSection active_section;
    int32_t home_cursor;

    // Library state (read-only discovery)
    GameEntry games[GH_MAX_GAMES];
    uint32_t game_count;
    uint32_t count_by_format[GH_FORMAT_COUNT];
    GameCategoryFilter category_filter;
    int32_t library_cursor;
    int32_t library_scroll;
    int32_t category_cursor;
    int32_t cover_cursor;

    // Search state
    char search_query[GH_MAX_SEARCH_LEN];
    int32_t search_char_cursor;
    int32_t search_result_cursor;
    bool search_focus_results;

    // Catalog & Stage B network state
    CatalogEntry catalog[GH_MAX_CATALOG];
    uint32_t catalog_count;
    int32_t catalog_cursor;
    bool net_link_active;
    bool net_fetching;
    char net_ip[24];
    char net_status_line[GH_MAX_MSG_LEN];

    // Storage state (read-only statvfs)
    DriveInfo drives[GH_MAX_DRIVES];
    uint32_t drive_count;

    // Notifications & in-app log viewer
    AppNotification notifications[GH_MAX_NOTIFICATIONS];
    uint32_t notification_count;
    int32_t notify_cursor;
    LogViewerState log_view;
    bool log_viewer_open;

    // Launch confirmation modal
    bool confirm_launch_open;
    int32_t confirm_game_index;

    // Status message banner
    char status_banner[GH_MAX_MSG_LEN];

    bool should_exit;
} AppState;

void gh_notify_add(AppState *app, NotifyLevel level, const char *msg);
const char *gh_section_name(GameHubSection section);
const char *gh_format_name(GameFormat fmt);
const char *gh_category_filter_name(GameCategoryFilter filter);

#endif // GAMEHUB_APP_H
