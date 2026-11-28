// GameHub Test - Minimal Safe Xbox 360 Homebrew Prototype (xsdk)
//
// Safety constraints enforced by design:
//   - Read-only toward existing internal HDD and Aurora files (no hdd:, mu:, or dvd: access).
//   - No network sockets, no downloads, no background threads, no DashLaunch/plugin changes.
//   - Writes only xsdk's single automatic title log (game:\gamehub_test.log) beside the .xex.
//     Always launch gamehub_test.xex from the dedicated 64GB FAT32 USB drive (e.g. Usb0:\GameHubTest\).
//   - Exits only when BACK is pressed (or via Guide -> Xbox Home), avoiding xsdk's Guide-exit hang.

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/text.h"

// Keep small positive constants in enum; keep 32-bit ARGB colors (> INT_MAX) as static const uint32_t
// per xsdk/docs/PITFALLS.md ("Colours in an enum").
enum {
    BUFFERS = 2,
    SWAP_INTERVAL = 1,
    // Guide first opening can hold a frame up to ~2.7 s (xsdk docs/HARDWARE.md).
    BEGIN_TIMEOUT_MS = 5000,
    TITLE_SCALE = 4,
    SUBTITLE_SCALE = 2,
    INFO_SCALE = 2,
    LINE_GAP_PX = 24,
};

static const uint32_t CLEAR_ARGB = 0xFF102030u;
static const uint32_t TITLE_ARGB = 0xFFFFFFFFu;
static const uint32_t SUBTITLE_ARGB = 0xFFB8D4F0u;
static const uint32_t INFO_ARGB = 0xFFD0E0E8u;
static const uint32_t HINT_ARGB = 0xFF88D498u;

// Keep formatted text buffers static (off the 1 MB main thread stack).
static char g_log_line[256];

static void draw_centered_text(uint32_t screen_width, int32_t y, uint32_t scale, uint32_t argb, const char *text)
{
    uint32_t text_w = 0;
    uint32_t text_h = 0;
    xsdk_text_measure(text, scale, &text_w, &text_h);
    (void)text_h;

    int32_t x = 0;
    if (text_w < screen_width) {
        x = (int32_t)((screen_width - text_w) / 2u);
    }
    xsdk_text_draw(x, y, scale, argb, text);
}

static void run_loop(uint32_t width, uint32_t height)
{
    const char *title_str = "GameHub Test";
    const char *subtitle_str = "Safe Read-Only Prototype (xsdk)";
    const char *hint_str = "Press BACK to return to Aurora";

    const int32_t center_y = (int32_t)(height / 2u);
    const int32_t title_y = center_y - 110;
    const int32_t subtitle_y = title_y + (int32_t)(XSDK_TEXT_CELL_HEIGHT * TITLE_SCALE) + LINE_GAP_PX;
    const int32_t log_y = subtitle_y + (int32_t)(XSDK_TEXT_CELL_HEIGHT * SUBTITLE_SCALE) + LINE_GAP_PX;
    const int32_t hint_y = log_y + (int32_t)(XSDK_TEXT_CELL_HEIGHT * INFO_SCALE) + (LINE_GAP_PX * 2);

    uint32_t last_input_result = ERROR_SUCCESS;

    for (;;) {
        INPUT_STATE input = { 0 };
        const uint32_t input_result = XamInputGetState(0, 0, &input);
        if (input_result != last_input_result) {
            xsdk_log_write("gamehub_test: XamInputGetState returned 0x%08X", (unsigned)input_result);
            last_input_result = input_result;
        }
        if (input_result == ERROR_SUCCESS && (input.gamepad.buttons & INPUT_GAMEPAD_BACK) != 0u) {
            xsdk_log_write("gamehub_test: BACK pressed, exiting cleanly");
            return;
        }

        uint32_t address = 0;
        const NTSTATUS status = xsdk_present_begin(&address, BEGIN_TIMEOUT_MS);
        if (!NT_SUCCESS(status)) {
            xsdk_log_write("gamehub_test: xsdk_present_begin failed: 0x%08X", (unsigned)status);
            return;
        }

        xsdk_gpu_set_target(width, height);
        draw_centered_text(width, title_y, TITLE_SCALE, TITLE_ARGB, title_str);
        draw_centered_text(width, subtitle_y, SUBTITLE_SCALE, SUBTITLE_ARGB, subtitle_str);
        draw_centered_text(width, log_y, INFO_SCALE, INFO_ARGB, g_log_line);
        draw_centered_text(width, hint_y, INFO_SCALE, HINT_ARGB, hint_str);

        // Resolve copies eDRAM to the front buffer and clears eDRAM for the next frame.
        xsdk_gpu_resolve(address, width, height, CLEAR_ARGB);
        xsdk_present_end();
    }
}

int main(void)
{
    const char *log_path = xsdk_log_path();
    const char *safe_log_path = (log_path != NULL) ? log_path : "(unavailable)";

    xsdk_log_write("gamehub_test: startup (read-only prototype, no HDD/network writes)");
    xsdk_log_write("gamehub_test: active log path: %s", safe_log_path);
    snprintf(g_log_line, sizeof g_log_line, "Log: %s", safe_log_path);

    NTSTATUS status = xsdk_gpu_open();
    if (!NT_SUCCESS(status)) {
        xsdk_log_write("gamehub_test: xsdk_gpu_open failed: 0x%08X", (unsigned)status);
        return 1;
    }

    uint32_t width = 0;
    uint32_t height = 0;
    status = xsdk_present_open(XSDK_DISPLAY_720P, BUFFERS, SWAP_INTERVAL, &width, &height);
    if (!NT_SUCCESS(status)) {
        xsdk_log_write("gamehub_test: xsdk_present_open failed: 0x%08X", (unsigned)status);
        (void)xsdk_gpu_close();
        return 1;
    }

    status = xsdk_text_open();
    if (!NT_SUCCESS(status)) {
        xsdk_log_write("gamehub_test: xsdk_text_open failed: 0x%08X", (unsigned)status);
        xsdk_present_close();
        (void)xsdk_gpu_close();
        return 1;
    }

    xsdk_log_write("gamehub_test: display ready (%ux%u), entering render loop", (unsigned)width, (unsigned)height);
    run_loop(width, height);

    xsdk_text_close();
    xsdk_present_close();
    status = xsdk_gpu_close();
    if (!NT_SUCCESS(status)) {
        xsdk_log_write("gamehub_test: xsdk_gpu_close failed: 0x%08X", (unsigned)status);
        return 1;
    }

    xsdk_log_write("gamehub_test: shutdown complete");
    return 0;
}
