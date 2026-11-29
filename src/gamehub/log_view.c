#include "log_view.h"

#include <stdio.h>
#include <string.h>

// Keep raw read buffer static (off the 1 MB stack).
enum {
    LOG_TAIL_READ_BYTES = 8192,
};
static char g_log_tail_buf[LOG_TAIL_READ_BYTES + 1];

bool gh_log_view_load_readonly(LogViewerState *view, const char *path)
{
    if (view == NULL || path == NULL || path[0] == '\0') {
        return false;
    }
    view->line_count = 0;
    view->scroll = 0;
    view->loaded = false;

    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        return false;
    }

    if (fseek(fp, 0, SEEK_END) == 0) {
        const long file_size = ftell(fp);
        if (file_size > (long)LOG_TAIL_READ_BYTES) {
            (void)fseek(fp, file_size - (long)LOG_TAIL_READ_BYTES, SEEK_SET);
        } else {
            (void)fseek(fp, 0, SEEK_SET);
        }
    }

    const size_t n = fread(g_log_tail_buf, 1, LOG_TAIL_READ_BYTES, fp);
    fclose(fp);
    g_log_tail_buf[n] = '\0';

    // Split into ring of last GH_LOG_VIEW_MAX_LINES lines
    uint32_t total_lines = 0;
    size_t pos = 0;
    while (pos < n) {
        size_t start = pos;
        while (pos < n && g_log_tail_buf[pos] != '\n') {
            pos++;
        }
        size_t len = pos - start;
        if (pos < n && g_log_tail_buf[pos] == '\n') {
            pos++;
        }
        while (len > 0 && (g_log_tail_buf[start + len - 1] == '\r' || g_log_tail_buf[start + len - 1] == '\n')) {
            len--;
        }
        if (len >= GH_LOG_VIEW_LINE_LEN) {
            len = GH_LOG_VIEW_LINE_LEN - 1;
        }

        if (total_lines < GH_LOG_VIEW_MAX_LINES) {
            memcpy(view->lines[total_lines], &g_log_tail_buf[start], len);
            view->lines[total_lines][len] = '\0';
            total_lines++;
        } else {
            memmove(&view->lines[0], &view->lines[1],
                    sizeof(view->lines[0]) * (GH_LOG_VIEW_MAX_LINES - 1));
            memcpy(view->lines[GH_LOG_VIEW_MAX_LINES - 1], &g_log_tail_buf[start], len);
            view->lines[GH_LOG_VIEW_MAX_LINES - 1][len] = '\0';
        }
    }

    view->line_count = total_lines;
    view->loaded = true;
    return true;
}
