#ifndef GAMEHUB_UI_H
#define GAMEHUB_UI_H

#include "app.h"
#include "input.h"

// Updates navigation and actions based on controller input.
void gh_ui_update(AppState *app, const InputTracker *input);

// Renders the active screen using xsdk_text_* (adaptive for 640x480 and 1280x720).
void gh_ui_render(const AppState *app);

#endif // GAMEHUB_UI_H
