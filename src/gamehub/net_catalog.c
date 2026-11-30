#include "net_catalog.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#if defined(GAMEHUB_ENABLE_NETWORK) && !defined(GAMEHUB_HOST_TEST)
#include <arpa/inet.h>
#include <sys/socket.h>
#include <curl/curl.h>
#include <pthread.h>
#include "xsdk/log.h"
#include "xsdk/net.h"
#endif

// ---- Pure C17 HTTPS Policy, Overflow-Safe Response Buffer & JSON Parser ----

static void copy_str_trunc(char *dst, size_t dst_size, const char *src)
{
    if (dst_size == 0) {
        return;
    }
    size_t len = strlen(src);
    if (len >= dst_size) {
        len = dst_size - 1;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

bool gh_net_url_is_allowed_https(const char *url, size_t max_buf_len)
{
    if (url == NULL || max_buf_len <= 9u) {
        return false;
    }
    if (strncmp(url, "https://", 8) != 0) {
        return false;
    }
    const size_t len = strlen(url);
    // Reject empty host or URL that would be silently truncated by destination buffer.
    if (len <= 8u || len >= max_buf_len) {
        return false;
    }
    // Host must not start with '/' or whitespace/control chars; reject any control/whitespace chars.
    if (url[8] == '/' || (unsigned char)url[8] <= 0x20u) {
        return false;
    }
    for (size_t i = 0; i < len; i++) {
        const unsigned char c = (unsigned char)url[i];
        if (c <= 0x20u || c == 0x7Fu) {
            return false;
        }
    }
    return true;
}

bool gh_net_redirect_policy_allows(const char *target_url)
{
    return gh_net_url_is_allowed_https(target_url, (size_t)GH_NET_MAX_URL_LEN);
}

size_t gh_net_resp_append(NetRespBuffer *buf, const char *data, size_t size, size_t nmemb)
{
    if (buf == NULL || buf->data == NULL) {
        return 0;
    }
    if (size != 0u && nmemb > SIZE_MAX / size) {
        buf->overflowed = true;
        return 0;
    }
    const size_t chunk = size * nmemb;
    if (chunk == 0u) {
        return 0;
    }
    if (data == NULL) {
        return 0;
    }
    if (chunk > buf->cap || buf->len > buf->cap - chunk) {
        buf->overflowed = true;
        return 0;
    }
    memcpy(&buf->data[buf->len], data, chunk);
    buf->len += chunk;
    buf->data[buf->len] = '\0';
    return chunk;
}

static const char *skip_ws(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) {
        p++;
    }
    return p;
}

static bool is_hex_digit(char c)
{
    return (c >= '0' && c <= '9') ||
           (c >= 'a' && c <= 'f') ||
           (c >= 'A' && c <= 'F');
}

static bool parse_json_string(const char **pp, const char *end, char *out, size_t out_size, bool *truncated)
{
    if (truncated != NULL) {
        *truncated = false;
    }
    const char *p = skip_ws(*pp, end);
    if (p >= end || *p != '"') {
        return false;
    }
    p++;
    size_t idx = 0;
    while (p < end && *p != '"') {
        const unsigned char raw = (unsigned char)*p++;
        if (raw < 0x20u) {
            return false; // Unescaped control character is invalid JSON
        }
        char ch = (char)raw;
        if (ch == '\\') {
            if (p >= end) {
                return false; // Trailing backslash without escape char
            }
            const char esc = *p++;
            switch (esc) {
            case '"':  ch = '"';  break;
            case '\\': ch = '\\'; break;
            case '/':  ch = '/';  break;
            case 'b':  ch = ' ';  break;
            case 'f':  ch = ' ';  break;
            case 'n':  ch = ' ';  break;
            case 'r':  ch = ' ';  break;
            case 't':  ch = ' ';  break;
            case 'u': {
                if ((size_t)(end - p) < 4u ||
                    !is_hex_digit(p[0]) || !is_hex_digit(p[1]) ||
                    !is_hex_digit(p[2]) || !is_hex_digit(p[3])) {
                    return false;
                }
                unsigned int cp = 0;
                for (int k = 0; k < 4; k++) {
                    const char h = p[k];
                    cp <<= 4;
                    if (h >= '0' && h <= '9')      { cp |= (unsigned int)(h - '0'); }
                    else if (h >= 'a' && h <= 'f') { cp |= (unsigned int)(h - 'a' + 10); }
                    else                           { cp |= (unsigned int)(h - 'A' + 10); }
                }
                p += 4;
                ch = (cp >= 0x20u && cp <= 0x7Eu) ? (char)cp : '?';
                break;
            }
            default:
                return false; // Invalid JSON escape sequence
            }
        }
        if (out != NULL && out_size > 0u) {
            if (idx + 1u < out_size) {
                out[idx++] = ch;
            } else if (truncated != NULL) {
                *truncated = true;
            }
        }
    }
    if (p >= end || *p != '"') {
        return false;
    }
    p++;
    if (out != NULL && out_size > 0u) {
        out[idx] = '\0';
    }
    *pp = p;
    return true;
}

static bool skip_json_value(const char **pp, const char *end, int depth)
{
    if (depth > 8) {
        return false;
    }
    const char *p = skip_ws(*pp, end);
    if (p >= end) {
        return false;
    }
    if (*p == '"') {
        if (!parse_json_string(&p, end, NULL, 0, NULL)) {
            return false;
        }
        *pp = p;
        return true;
    }
    if (*p == '{') {
        p++;
        p = skip_ws(p, end);
        if (p < end && *p == '}') {
            *pp = p + 1;
            return true;
        }
        while (p < end) {
            if (!parse_json_string(&p, end, NULL, 0, NULL)) {
                return false;
            }
            p = skip_ws(p, end);
            if (p >= end || *p != ':') {
                return false;
            }
            p++;
            if (!skip_json_value(&p, end, depth + 1)) {
                return false;
            }
            p = skip_ws(p, end);
            if (p >= end) {
                return false;
            }
            if (*p == '}') {
                *pp = p + 1;
                return true;
            }
            if (*p != ',') {
                return false;
            }
            p++;
        }
        return false;
    }
    if (*p == '[') {
        p++;
        p = skip_ws(p, end);
        if (p < end && *p == ']') {
            *pp = p + 1;
            return true;
        }
        while (p < end) {
            if (!skip_json_value(&p, end, depth + 1)) {
                return false;
            }
            p = skip_ws(p, end);
            if (p >= end) {
                return false;
            }
            if (*p == ']') {
                *pp = p + 1;
                return true;
            }
            if (*p != ',') {
                return false;
            }
            p++;
        }
        return false;
    }
    // Primitive: true, false, null, or number
    if ((size_t)(end - p) >= 4u && memcmp(p, "true", 4) == 0) {
        *pp = p + 4;
        return true;
    }
    if ((size_t)(end - p) >= 5u && memcmp(p, "false", 5) == 0) {
        *pp = p + 5;
        return true;
    }
    if ((size_t)(end - p) >= 4u && memcmp(p, "null", 4) == 0) {
        *pp = p + 4;
        return true;
    }
    // Strict RFC 8259 JSON number: -? (0 | [1-9][0-9]*) (\.[0-9]+)? ([eE][+-]?[0-9]+)?
    if (*p == '-') {
        p++;
    }
    if (p >= end) {
        return false;
    }
    if (*p == '0') {
        p++;
        if (p < end && isdigit((unsigned char)*p)) {
            return false; // Leading zeros (e.g., 01) are invalid JSON
        }
    } else if (*p >= '1' && *p <= '9') {
        p++;
        while (p < end && isdigit((unsigned char)*p)) {
            p++;
        }
    } else {
        return false; // Rejects +1, .5, etc.
    }
    if (p < end && *p == '.') {
        p++;
        if (p >= end || !isdigit((unsigned char)*p)) {
            return false; // Fraction requires at least one digit (rejects 1., 1..2)
        }
        while (p < end && isdigit((unsigned char)*p)) {
            p++;
        }
    }
    if (p < end && (*p == 'e' || *p == 'E')) {
        p++;
        if (p < end && (*p == '+' || *p == '-')) {
            p++;
        }
        if (p >= end || !isdigit((unsigned char)*p)) {
            return false; // Exponent requires at least one digit (rejects 1e, 1e+)
        }
        while (p < end && isdigit((unsigned char)*p)) {
            p++;
        }
    }
    // Next character (if any) must be a valid JSON token delimiter (rejects 1-2, 1..2, 1abc)
    if (p < end && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n' &&
        *p != ',' && *p != ']' && *p != '}') {
        return false;
    }
    *pp = p;
    return true;
}

static bool parse_json_object_entry(const char **pp, const char *end, CatalogEntry *entry)
{
    const char *p = skip_ws(*pp, end);
    if (p >= end || *p != '{') {
        return false;
    }
    p++;
    memset(entry, 0, sizeof(*entry));
    char url_buf[GH_NET_MAX_URL_LEN];
    url_buf[0] = '\0';
    bool url_truncated = false;

    p = skip_ws(p, end);
    if (p < end && *p == '}') {
        return false; // Empty object has no title
    }

    while (p < end) {
        char key[32];
        if (!parse_json_string(&p, end, key, sizeof(key), NULL)) {
            return false;
        }
        p = skip_ws(p, end);
        if (p >= end || *p != ':') {
            return false;
        }
        p++;
        p = skip_ws(p, end);
        if (p >= end) {
            return false;
        }

        if (*p == '"') {
            char val[GH_NET_MAX_URL_LEN];
            bool val_trunc = false;
            if (!parse_json_string(&p, end, val, sizeof(val), &val_trunc)) {
                return false;
            }
            if (strcmp(key, "title") == 0) {
                copy_str_trunc(entry->title, sizeof(entry->title), val);
            } else if (strcmp(key, "category") == 0) {
                copy_str_trunc(entry->category, sizeof(entry->category), val);
            } else if (strcmp(key, "license") == 0) {
                copy_str_trunc(entry->license, sizeof(entry->license), val);
            } else if (strcmp(key, "source") == 0) {
                copy_str_trunc(entry->source_name, sizeof(entry->source_name), val);
            } else if (strcmp(key, "notes") == 0) {
                copy_str_trunc(entry->notes, sizeof(entry->notes), val);
            } else if (strcmp(key, "url") == 0) {
                if (val_trunc) {
                    url_truncated = true;
                }
                copy_str_trunc(url_buf, sizeof(url_buf), val);
            }
        } else {
            if (!skip_json_value(&p, end, 0)) {
                return false;
            }
        }

        p = skip_ws(p, end);
        if (p >= end) {
            return false;
        }
        if (*p == '}') {
            p++;
            *pp = p;
            if (entry->title[0] == '\0' || url_truncated) {
                return false;
            }
            if (url_buf[0] != '\0' && !gh_net_url_is_allowed_https(url_buf, sizeof(url_buf))) {
                return false;
            }
            // NEVER mark remote JSON feed entries as authorized without trusted allowlist
            // or cryptographic signature verification.
            entry->authorized_source = false;
            return true;
        }
        if (*p != ',') {
            return false;
        }
        p++;
        p = skip_ws(p, end);
    }
    return false;
}

uint32_t gh_net_parse_catalog_json(const char *json,
                                   size_t json_len,
                                   CatalogEntry *out_entries,
                                   uint32_t max_entries)
{
    if (json == NULL || json_len == 0u || out_entries == NULL || max_entries == 0u) {
        return 0;
    }

    const char *end = json + json_len;
    const char *p = skip_ws(json, end);
    // Require a valid root JSON object (rejects Markdown/HTML/plain text).
    if (p >= end || *p != '{') {
        return 0;
    }
    p++;
    p = skip_ws(p, end);
    if (p >= end || *p == '}') {
        return 0;
    }

    bool found_items = false;
    uint32_t count = 0;

    while (p < end) {
        char root_key[32];
        if (!parse_json_string(&p, end, root_key, sizeof(root_key), NULL)) {
            return 0;
        }
        p = skip_ws(p, end);
        if (p >= end || *p != ':') {
            return 0;
        }
        p++;
        p = skip_ws(p, end);
        if (p >= end) {
            return 0;
        }

        if (strcmp(root_key, "items") == 0) {
            if (found_items || *p != '[') {
                return 0; // Reject duplicate "items" key or non-array value
            }
            p++;
            p = skip_ws(p, end);
            found_items = true;
            if (p < end && *p == ']') {
                p++;
            } else {
                while (p < end) {
                    CatalogEntry candidate;
                    if (!parse_json_object_entry(&p, end, &candidate)) {
                        return 0; // Fail closed on any malformed entry
                    }
                    if (count < max_entries) {
                        if (candidate.category[0] == '\0') {
                            snprintf(candidate.category, sizeof(candidate.category), "Homebrew");
                        }
                        if (candidate.license[0] == '\0') {
                            snprintf(candidate.license, sizeof(candidate.license), "Unverified");
                        }
                        out_entries[count++] = candidate;
                    }
                    p = skip_ws(p, end);
                    if (p >= end) {
                        return 0;
                    }
                    if (*p == ']') {
                        p++;
                        break;
                    }
                    if (*p != ',') {
                        return 0;
                    }
                    p++;
                    p = skip_ws(p, end);
                }
            }
        } else {
            if (!skip_json_value(&p, end, 0)) {
                return 0;
            }
        }

        p = skip_ws(p, end);
        if (p >= end) {
            return 0;
        }
        if (*p == '}') {
            p++;
            break;
        }
        if (*p != ',') {
            return 0;
        }
        p++;
        p = skip_ws(p, end);
    }

    p = skip_ws(p, end);
    if (!found_items || p != end) {
        return 0; // Reject trailing garbage or missing items array
    }
    return count;
}

// ---- Stage B Xbox 360 Background HTTPS Worker (curl-xenon + mbedtls-xenon) ----

#if defined(GAMEHUB_ENABLE_NETWORK) && !defined(GAMEHUB_HOST_TEST)

static char g_resp_buf[GH_NET_MAX_RESP_BYTES + 1];

static struct {
    bool initialized;
    pthread_mutex_t lock;
    pthread_t worker;
    bool worker_spawned;
    bool worker_done;
    bool result_pending;
    char fetch_url[GH_NET_MAX_URL_LEN];
    NetCatalogState state;
    CatalogEntry fetched[GH_MAX_CATALOG];
    uint32_t fetched_count;
} g_net;

static bool find_ca_bundle(char *out, size_t out_size)
{
    static const char *k_paths[] = {
        "game:/cacert.pem",
        "usb0:/GameHub/cacert.pem",
    };
    for (size_t i = 0; i < sizeof(k_paths) / sizeof(k_paths[0]); i++) {
        struct stat st;
        if (stat(k_paths[i], &st) == 0 && S_ISREG(st.st_mode)) {
            snprintf(out, out_size, "%s", k_paths[i]);
            return true;
        }
    }
    out[0] = '\0';
    return false;
}

static size_t curl_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata)
{
    NetRespBuffer *buf = (NetRespBuffer *)userdata;
    return gh_net_resp_append(buf, ptr, size, nmemb);
}

static void *net_worker_main(void *arg)
{
    (void)arg;
    char url[GH_NET_MAX_URL_LEN];
    char ca_path[64];

    pthread_mutex_lock(&g_net.lock);
    snprintf(url, sizeof(url), "%s", g_net.fetch_url);
    snprintf(ca_path, sizeof(ca_path), "%s", g_net.state.ca_path);
    pthread_mutex_unlock(&g_net.lock);

    g_resp_buf[0] = '\0';
    NetRespBuffer resp = {
        .data = g_resp_buf,
        .cap = GH_NET_MAX_RESP_BYTES,
        .len = 0,
        .overflowed = false,
    };

    NetCatalogStatus final_status = GH_NET_ERROR;
    char msg[GH_MAX_MSG_LEN];
    uint32_t parsed = 0;
    CatalogEntry local_entries[GH_MAX_CATALOG];

    CURL *curl = curl_easy_init();
    if (curl == NULL) {
        snprintf(msg, sizeof(msg), "curl_easy_init failed");
    } else {
        bool opts_ok = true;
        opts_ok = opts_ok && (curl_easy_setopt(curl, CURLOPT_URL, url) == CURLE_OK);
        opts_ok = opts_ok && (curl_easy_setopt(curl, CURLOPT_CAINFO, ca_path) == CURLE_OK);
        opts_ok = opts_ok && (curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L) == CURLE_OK);
        opts_ok = opts_ok && (curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L) == CURLE_OK);
#ifdef CURLOPT_PROTOCOLS_STR
        opts_ok = opts_ok && (curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https") == CURLE_OK);
#else
        opts_ok = opts_ok && (curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS) == CURLE_OK);
#endif
#ifdef CURLOPT_REDIR_PROTOCOLS_STR
        opts_ok = opts_ok && (curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https") == CURLE_OK);
#else
        opts_ok = opts_ok && (curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS) == CURLE_OK);
#endif
        opts_ok = opts_ok && (curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L) == CURLE_OK);
        opts_ok = opts_ok && (curl_easy_setopt(curl, CURLOPT_TIMEOUT, 25L) == CURLE_OK);
        opts_ok = opts_ok && (curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L) == CURLE_OK);
        opts_ok = opts_ok && (curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L) == CURLE_OK);
        opts_ok = opts_ok && (curl_easy_setopt(curl, CURLOPT_USERAGENT, "GameHub360/0.3") == CURLE_OK);
        opts_ok = opts_ok && (curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb) == CURLE_OK);
        opts_ok = opts_ok && (curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp) == CURLE_OK);

        if (!opts_ok) {
            snprintf(msg, sizeof(msg), "HTTPS TLS/redirect security options rejected by libcurl");
        } else {
            const CURLcode res = curl_easy_perform(curl);
            long http_code = 0;
            char *effective_url = NULL;
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
            curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &effective_url);

            if (resp.overflowed) {
                snprintf(msg, sizeof(msg), "HTTPS response exceeded %u byte safety cap",
                         (unsigned)GH_NET_MAX_RESP_BYTES);
            } else if (res == CURLE_OPERATION_TIMEDOUT) {
                snprintf(msg, sizeof(msg), "HTTPS request timed out");
            } else if (res != CURLE_OK) {
                snprintf(msg, sizeof(msg), "HTTPS error: %.64s", curl_easy_strerror(res));
            } else if (http_code != 200L) {
                snprintf(msg, sizeof(msg), "HTTPS status %ld (expected 200)", http_code);
            } else if (effective_url != NULL && !gh_net_redirect_policy_allows(effective_url)) {
                snprintf(msg, sizeof(msg), "HTTPS redirect policy blocked non-HTTPS target");
            } else {
                parsed = gh_net_parse_catalog_json(resp.data, resp.len, local_entries, GH_MAX_CATALOG);
                if (parsed > 0u) {
                    final_status = GH_NET_OK;
                    snprintf(msg, sizeof(msg), "Catalog synced: %u unverified items (HTTPS)", (unsigned)parsed);
                } else {
                    snprintf(msg, sizeof(msg), "Catalog JSON invalid or empty");
                }
            }
        }
        curl_easy_cleanup(curl);
    }

    xsdk_log_write("gamehub: net worker finished: %s", msg);

    pthread_mutex_lock(&g_net.lock);
    g_net.state.status = final_status;
    g_net.state.fetched_count = parsed;
    snprintf(g_net.state.last_message, sizeof(g_net.state.last_message), "%s", msg);
    if (parsed > 0u) {
        memcpy(g_net.fetched, local_entries, sizeof(CatalogEntry) * parsed);
        g_net.fetched_count = parsed;
    }
    g_net.worker_done = true;
    g_net.result_pending = true;
    pthread_mutex_unlock(&g_net.lock);
    return NULL;
}

void gh_net_catalog_init(void)
{
    memset(&g_net, 0, sizeof(g_net));
    pthread_mutex_init(&g_net.lock, NULL);
    curl_global_init(CURL_GLOBAL_DEFAULT);
    g_net.initialized = true;
    snprintf(g_net.state.ip_str, sizeof(g_net.state.ip_str), "Not queried");
    snprintf(g_net.state.last_message, sizeof(g_net.state.last_message),
             "Catalog feed not configured (local reference catalog active)");
}

void gh_net_catalog_shutdown(void)
{
    if (!g_net.initialized) {
        return;
    }
    // Always join worker thread BEFORE destroying mutex (xsdk docs/PITFALLS.md).
    if (g_net.worker_spawned) {
        (void)pthread_join(g_net.worker, NULL);
        g_net.worker_spawned = false;
    }
    curl_global_cleanup();
    pthread_mutex_destroy(&g_net.lock);
    g_net.initialized = false;
}

void gh_net_catalog_probe_link(NetCatalogState *out_state)
{
    uint32_t link = 0;
    const bool active = (xsdk_net_link(&link) == 0 && (link & XSDK_NET_LINK_ACTIVE) != 0u);

    char ip_buf[24] = "Unavailable";
    if (active) {
        struct in_addr addr;
        memset(&addr, 0, sizeof(addr));
        if (xsdk_net_address(&addr) == 0) {
            char formatted[24];
            memset(formatted, 0, sizeof(formatted));
            if (inet_ntop(AF_INET, &addr, formatted, (socklen_t)sizeof(formatted)) != NULL) {
                snprintf(ip_buf, sizeof(ip_buf), "%s", formatted);
            }
        }
    }

    char ca[64];
    (void)find_ca_bundle(ca, sizeof(ca));

    pthread_mutex_lock(&g_net.lock);
    g_net.state.link_active = active;
    snprintf(g_net.state.ip_str, sizeof(g_net.state.ip_str), "%s", ip_buf);
    snprintf(g_net.state.ca_path, sizeof(g_net.state.ca_path), "%s", ca);
    if (out_state != NULL) {
        *out_state = g_net.state;
    }
    pthread_mutex_unlock(&g_net.lock);
}

bool gh_net_catalog_start_fetch(const char *https_url)
{
    if (!g_net.initialized || !gh_net_url_is_allowed_https(https_url, sizeof(g_net.fetch_url))) {
        return false;
    }

    pthread_mutex_lock(&g_net.lock);
    if (g_net.worker_spawned && !g_net.worker_done) {
        pthread_mutex_unlock(&g_net.lock);
        return false; // Already fetching
    }
    if (g_net.worker_spawned && g_net.worker_done) {
        pthread_mutex_unlock(&g_net.lock);
        (void)pthread_join(g_net.worker, NULL);
        pthread_mutex_lock(&g_net.lock);
        g_net.worker_spawned = false;
    }

    uint32_t link = 0;
    if (xsdk_net_link(&link) != 0 || (link & XSDK_NET_LINK_ACTIVE) == 0u) {
        g_net.state.link_active = false;
        g_net.state.status = GH_NET_OFFLINE;
        snprintf(g_net.state.last_message, sizeof(g_net.state.last_message),
                 "Offline: Ethernet link down (using local catalog)");
        g_net.result_pending = true;
        pthread_mutex_unlock(&g_net.lock);
        return false;
    }

    if (!find_ca_bundle(g_net.state.ca_path, sizeof(g_net.state.ca_path))) {
        g_net.state.status = GH_NET_NO_CA;
        snprintf(g_net.state.last_message, sizeof(g_net.state.last_message),
                 "CA bundle missing: place cacert.pem beside gamehub.xex");
        g_net.result_pending = true;
        pthread_mutex_unlock(&g_net.lock);
        return false;
    }

    g_net.state.link_active = true;
    g_net.state.status = GH_NET_FETCHING;
    g_net.worker_done = false;
    snprintf(g_net.fetch_url, sizeof(g_net.fetch_url), "%s", https_url);
    snprintf(g_net.state.last_message, sizeof(g_net.state.last_message), "Fetching HTTPS catalog...");

    if (pthread_create(&g_net.worker, NULL, net_worker_main, NULL) != 0) {
        g_net.state.status = GH_NET_ERROR;
        snprintf(g_net.state.last_message, sizeof(g_net.state.last_message), "Failed to start network thread");
        g_net.result_pending = true;
        pthread_mutex_unlock(&g_net.lock);
        return false;
    }
    g_net.worker_spawned = true;
    pthread_mutex_unlock(&g_net.lock);
    return true;
}

bool gh_net_catalog_poll(AppState *app, NetCatalogState *out_state)
{
    if (!g_net.initialized) {
        return false;
    }
    bool transitioned = false;

    pthread_mutex_lock(&g_net.lock);
    if (g_net.result_pending) {
        transitioned = true;
        g_net.result_pending = false;
        if (g_net.state.status == GH_NET_OK && g_net.fetched_count > 0u) {
            app->catalog_count = g_net.fetched_count;
            memcpy(app->catalog, g_net.fetched, sizeof(CatalogEntry) * g_net.fetched_count);
            app->catalog_cursor = 0;
            gh_notify_add(app, GH_NOTIFY_INFO, g_net.state.last_message);
        } else if (g_net.state.status != GH_NET_IDLE && g_net.state.status != GH_NET_FETCHING) {
            gh_notify_add(app, GH_NOTIFY_WARN, g_net.state.last_message);
        }
        snprintf(app->status_banner, sizeof(app->status_banner), "%s", g_net.state.last_message);
    }
    if (out_state != NULL) {
        *out_state = g_net.state;
    }
    pthread_mutex_unlock(&g_net.lock);
    return transitioned;
}

#else

void gh_net_catalog_init(void) {}
void gh_net_catalog_shutdown(void) {}
void gh_net_catalog_probe_link(NetCatalogState *out_state)
{
    if (out_state != NULL) {
        memset(out_state, 0, sizeof(*out_state));
        out_state->status = GH_NET_OFFLINE;
        snprintf(out_state->ip_str, sizeof(out_state->ip_str), "Disabled");
        snprintf(out_state->last_message, sizeof(out_state->last_message),
                 "Built without GAMEHUB_ENABLE_NETWORK");
    }
}
bool gh_net_catalog_start_fetch(const char *https_url) { (void)https_url; return false; }
bool gh_net_catalog_poll(AppState *app, NetCatalogState *out_state)
{
    (void)app;
    (void)out_state;
    return false;
}

#endif
