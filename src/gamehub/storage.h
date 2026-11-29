#ifndef GAMEHUB_STORAGE_H
#define GAMEHUB_STORAGE_H

#include "app.h"

// Probes HDD, USB0..USB2, and game: using read-only statvfs().
void gh_storage_refresh(AppState *app);
void gh_storage_format_size(uint64_t bytes, char *out, size_t out_size);

#endif // GAMEHUB_STORAGE_H
