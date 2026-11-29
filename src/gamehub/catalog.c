#include "catalog.h"

#include <stdio.h>
#include <string.h>

static void add_catalog_item(AppState *app,
                             const char *title,
                             const char *category,
                             const char *license,
                             const char *source_name,
                             const char *notes)
{
    if (app->catalog_count >= GH_MAX_CATALOG) {
        return;
    }
    CatalogEntry *c = &app->catalog[app->catalog_count++];
    memset(c, 0, sizeof(*c));
    snprintf(c->title, sizeof(c->title), "%s", title);
    snprintf(c->category, sizeof(c->category), "%s", category);
    snprintf(c->license, sizeof(c->license), "%s", license);
    snprintf(c->source_name, sizeof(c->source_name), "%s", source_name);
    snprintf(c->notes, sizeof(c->notes), "%s", notes);
    c->authorized_source = true;
}

void gh_catalog_init(AppState *app)
{
    app->catalog_count = 0;
    app->catalog_cursor = 0;

    // Modular authorized-only catalog registry (offline metadata in Phase 1).
    // No commercial piracy sources or unauthorized servers are permitted.
    add_catalog_item(app,
                     "GameHub Test Prototype",
                     "Homebrew",
                     "MIT (Local)",
                     "Local Repository",
                     "Verified RGH hardware test title preserved in this repo.");
    add_catalog_item(app,
                     "xenosworks/xsdk Samples",
                     "Homebrew SDK",
                     "MIT / BSD-3",
                     "github.com/xenosworks/xsdk",
                     "Open-source Xbox 360 retail-kernel SDK & sample XEX titles.");
    add_catalog_item(app,
                     "Homebrew App Store (xsdk)",
                     "Homebrew Utility",
                     "Open Source",
                     "github.com/xenosworks/homebrew-app-store",
                     "Reference xsdk storefront with ECDSA + SHA-256 verification.");
    add_catalog_item(app,
                     "Heretic 360 (Engine Port)",
                     "Homebrew Port",
                     "GPL (BYO WAD)",
                     "Public Open-Source Port",
                     "Requires user's own original game WAD data; engine only.");
    add_catalog_item(app,
                     "User-Authorized Backup Feed",
                     "Custom Source",
                     "User Owned",
                     "Configurable in Phase 2",
                     "Modular slot for your own local/LAN authorized backup server.");
}
