#ifndef GAMEHUB_CATALOG_H
#define GAMEHUB_CATALOG_H

#include "app.h"

// Populates the modular offline catalog registry with authorized Homebrew / Public Domain entries.
// Network access and downloads are intentionally disabled in Phase 1.
void gh_catalog_init(AppState *app);

#endif // GAMEHUB_CATALOG_H
