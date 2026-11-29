#ifndef GAMEHUB_INPUT_H
#define GAMEHUB_INPUT_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t held;
    uint16_t pressed;
    uint16_t repeated;
    uint32_t last_xam_result;
    uint32_t repeat_frames;
    uint16_t repeat_mask;
} InputTracker;

void gh_input_init(InputTracker *tracker);
void gh_input_poll(InputTracker *tracker);
bool gh_input_pressed(const InputTracker *tracker, uint16_t mask);
bool gh_input_nav(const InputTracker *tracker, uint16_t mask);

#endif // GAMEHUB_INPUT_H
