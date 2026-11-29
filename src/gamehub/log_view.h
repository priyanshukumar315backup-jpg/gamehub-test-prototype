#ifndef GAMEHUB_LOG_VIEW_H
#define GAMEHUB_LOG_VIEW_H

#include <stdbool.h>
#include <stdint.h>

enum {
    GH_LOG_VIEW_MAX_LINES = 64,
    GH_LOG_VIEW_LINE_LEN = 112,
};

typedef struct {
    char lines[GH_LOG_VIEW_MAX_LINES][GH_LOG_VIEW_LINE_LEN];
    uint32_t line_count;
    int32_t scroll;
    bool loaded;
} LogViewerState;

// Reads the tail (last GH_LOG_VIEW_MAX_LINES lines) of path strictly read-only.
// Safe while xsdk's title log is open (per xsdk docs/HARDWARE.md milestone 27).
bool gh_log_view_load_readonly(LogViewerState *view, const char *path);

#endif // GAMEHUB_LOG_VIEW_H
