#include "input.h"

#include "xsdk/kernel.h"
#include "xsdk/log.h"

enum {
    STICK_DEADZONE = 16000,
    REPEAT_INITIAL_FRAMES = 22,
    REPEAT_RATE_FRAMES = 5,
};

void gh_input_init(InputTracker *tracker)
{
    tracker->held = 0;
    tracker->pressed = 0;
    tracker->repeated = 0;
    tracker->last_xam_result = ERROR_SUCCESS;
    tracker->repeat_frames = 0;
    tracker->repeat_mask = 0;
}

void gh_input_poll(InputTracker *tracker)
{
    INPUT_STATE state = { 0 };
    const uint32_t res = XamInputGetState(0, 0, &state);
    if (res != tracker->last_xam_result) {
        xsdk_log_write("gamehub: XamInputGetState returned 0x%08X", (unsigned)res);
        tracker->last_xam_result = res;
    }

    uint16_t current = 0;
    if (res == ERROR_SUCCESS) {
        current = state.gamepad.buttons;
        if (state.gamepad.thumb_ly > STICK_DEADZONE) {
            current |= INPUT_GAMEPAD_DPAD_UP;
        } else if (state.gamepad.thumb_ly < -STICK_DEADZONE) {
            current |= INPUT_GAMEPAD_DPAD_DOWN;
        }
        if (state.gamepad.thumb_lx < -STICK_DEADZONE) {
            current |= INPUT_GAMEPAD_DPAD_LEFT;
        } else if (state.gamepad.thumb_lx > STICK_DEADZONE) {
            current |= INPUT_GAMEPAD_DPAD_RIGHT;
        }
    }

    tracker->pressed = (uint16_t)(current & (uint16_t)(~tracker->held));
    tracker->held = current;
    tracker->repeated = 0;

    const uint16_t nav_bits = (uint16_t)(current & (INPUT_GAMEPAD_DPAD_UP | INPUT_GAMEPAD_DPAD_DOWN |
                                                    INPUT_GAMEPAD_DPAD_LEFT | INPUT_GAMEPAD_DPAD_RIGHT));
    if (nav_bits != 0u && nav_bits == tracker->repeat_mask) {
        tracker->repeat_frames++;
        if (tracker->repeat_frames >= REPEAT_INITIAL_FRAMES &&
            ((tracker->repeat_frames - REPEAT_INITIAL_FRAMES) % REPEAT_RATE_FRAMES) == 0u) {
            tracker->repeated = nav_bits;
        }
    } else {
        tracker->repeat_mask = nav_bits;
        tracker->repeat_frames = 0;
    }
}

bool gh_input_pressed(const InputTracker *tracker, uint16_t mask)
{
    return (tracker->pressed & mask) != 0u;
}

bool gh_input_nav(const InputTracker *tracker, uint16_t mask)
{
    return ((tracker->pressed | tracker->repeated) & mask) != 0u;
}
