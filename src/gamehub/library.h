#ifndef GAMEHUB_LIBRARY_H
#define GAMEHUB_LIBRARY_H

#include "app.h"

// Performs strictly read-only discovery across mounted HDD and USB drives.
// Supports GOD (00007000), XBLA (000D0000), Extracted XEX, and Homebrew .xex.
void gh_library_scan_readonly(AppState *app);

// Returns true if game[index] matches the active category filter and optional query.
bool gh_library_matches_filter(const GameEntry *entry, GameCategoryFilter filter, const char *query);

// Counts matching games and maps a visible list position to an index in app->games[].
uint32_t gh_library_filtered_count(const AppState *app, GameCategoryFilter filter, const char *query);
int32_t gh_library_filtered_index(const AppState *app, GameCategoryFilter filter, const char *query, int32_t visible_pos);

// Safely launches an extracted XEX / Homebrew title via xsdk_launch() after user confirmation.
// Returns false on error or if the entry is not a directly launchable .xex.
bool gh_library_launch_xex(AppState *app, int32_t game_index);

#endif // GAMEHUB_LIBRARY_H
