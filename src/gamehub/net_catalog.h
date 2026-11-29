#ifndef GAMEHUB_NET_CATALOG_H
#define GAMEHUB_NET_CATALOG_H

#include "app.h"

enum {
    GH_NET_MAX_URL_LEN = 256,
    GH_NET_MAX_RESP_BYTES = 65536,
};

typedef enum {
    GH_NET_IDLE = 0,
    GH_NET_FETCHING,
    GH_NET_OK,
    GH_NET_OFFLINE,
    GH_NET_NO_CA,
    GH_NET_ERROR
} NetCatalogStatus;

typedef struct {
    NetCatalogStatus status;
    bool link_active;
    char ip_str[24];
    char ca_path[64];
    char last_message[GH_MAX_MSG_LEN];
    uint32_t fetched_count;
} NetCatalogState;

typedef struct {
    char *data;
    size_t cap;
    size_t len;
    bool overflowed;
} NetRespBuffer;

// Lifecycle (initializes mutex & libcurl; joins background thread before destroying mutex).
void gh_net_catalog_init(void);
void gh_net_catalog_shutdown(void);

// Queries xsdk_net_link() and xsdk_net_address() without blocking UI.
void gh_net_catalog_probe_link(NetCatalogState *out_state);

// Starts an asynchronous background pthread HTTPS fetch of a configured JSON catalog URL.
// Main UI thread never blocks. Rejects unconfigured, non-HTTPS, or overlong URLs.
bool gh_net_catalog_start_fetch(const char *https_url);

// Polls worker completion; if finished with valid entries, merges them into app->catalog[].
// Returns true on state transition so UI can post a single non-spammy notification.
bool gh_net_catalog_poll(AppState *app, NetCatalogState *out_state);

// Pure host-testable URL & redirect policy helpers (strict HTTPS-only, no truncation).
bool gh_net_url_is_allowed_https(const char *url, size_t max_buf_len);
bool gh_net_redirect_policy_allows(const char *target_url);

// Pure host-testable response accumulator (checks size*nmemb overflow and GH_NET_MAX_RESP_BYTES cap).
size_t gh_net_resp_append(NetRespBuffer *buf, const char *data, size_t size, size_t nmemb);

// Pure host-testable JSON catalog parser (strict JSON structure, HTTPS-only URLs, fail-closed).
// Parsed remote entries are ALWAYS marked authorized_source = false (unverified) until
// cryptographic signature / trusted allowlist verification is implemented.
uint32_t gh_net_parse_catalog_json(const char *json,
                                   size_t json_len,
                                   CatalogEntry *out_entries,
                                   uint32_t max_entries);

#endif // GAMEHUB_NET_CATALOG_H
