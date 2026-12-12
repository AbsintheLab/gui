#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "engine/shared/engine.h"
#include "engine/shared/webview/webview.h"

typedef struct {
    uint64_t id;
    Browser *browser;
    bool     attached;
} WebEntry;

static WebEntry *web_entries;
static size_t    web_len;
static size_t    web_cap;

static WebEntry *web_entry(uint64_t id) {
    for (size_t i = 0; i < web_len; i++) {
        if (web_entries[i].id == id) {
            return &web_entries[i];
        }
    }
    return NULL;
}

Browser *web_find(uint64_t view_id) {
    WebEntry *e = web_entry(view_id);
    return e ? e->browser : NULL;
}

static void web_remove(WebEntry *e) {
    *e = web_entries[--web_len];
}

void web_attach(const WebView *spec, void *parent) {
    if (!spec->view_id) {
        return;
    }
    WebEntry *e = web_entry(spec->view_id);
    if (e) {
        e->attached = true;
        return;
    }

    if (web_len == web_cap) {
        size_t cap = web_cap ? web_cap * 2 : 4;
        WebEntry *grown = realloc(web_entries, cap * sizeof(*grown));
        if (!grown) {
            return;
        }
        web_entries = grown;
        web_cap = cap;
    }
    // The entry exists before the browser does, so one view is never created twice.
    web_entries[web_len++] = (WebEntry){ spec->view_id, NULL, true };

    Browser *b = browser_create(spec, parent);
    e = web_entry(spec->view_id);
    if (!b) {
        web_remove(e);
        return;
    }
    e->browser = b;

    char version[24];
    snprintf(version, sizeof(version), "%llu", (unsigned long long)spec->version);
    engine_web_event(spec->view_id, WEB_EVENT_CREATED, version);
}

void web_detach(uint64_t view_id) {
    WebEntry *e = web_entry(view_id);
    if (e) {
        e->attached = false;
    }
}

void web_sweep(void) {
    for (size_t i = 0; i < web_len; i++) {
        if (!web_entries[i].attached && web_entries[i].browser) {
            browser_place(web_entries[i].browser, 0, 0, 0, 0);
        }
    }
}

void web_place(uint64_t view_id, int x, int y, int width, int height) {
    WebEntry *e = web_entry(view_id);
    if (e && e->browser) {
        browser_place(e->browser, x, y, width, height);
    }
}

void web_command(uint64_t view_id, int32_t op, const char *arg) {
    WebEntry *e = web_entry(view_id);
    if (!e || !e->browser) {
        return;
    }
    if (op == WEB_CLOSE) {
        Browser *b = e->browser;
        web_remove(e);
        browser_destroy(b);
        return;
    }
    browser_command(e->browser, op, arg ? arg : "");
}

void web_parent_moved(void) {
    for (size_t i = 0; i < web_len; i++) {
        if (web_entries[i].browser) {
            browser_parent_moved(web_entries[i].browser);
        }
    }
}

void web_shutdown(void) {
    while (web_len > 0) {
        Browser *b = web_entries[--web_len].browser;
        if (b) {
            browser_destroy(b);
        }
    }
    free(web_entries);
    web_entries = NULL;
    web_cap = 0;
    browser_backend_shutdown();
}

// Allow list

static char ascii_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

// Whether the len bytes at s equal the NUL-terminated word, ignoring ASCII case.
static bool equals_ci(const char *s, size_t len, const char *word) {
    for (size_t i = 0; i < len; i++) {
        if (word[i] == '\0' || ascii_lower(s[i]) != ascii_lower(word[i])) {
            return false;
        }
    }
    return word[len] == '\0';
}

static bool has_prefix_ci(const char *s, const char *prefix) {
    for (; *prefix; s++, prefix++) {
        if (ascii_lower(*s) != *prefix) {
            return false;
        }
    }
    return true;
}

bool web_is_http(const char *uri) {
    return uri && (has_prefix_ci(uri, "http://") || has_prefix_ci(uri, "https://"));
}

// Finds the host of an http(s) address inside uri: without userinfo, port or a final dot.
static bool uri_host(const char *uri, const char **host, size_t *host_len) {
    const char *p = strstr(uri, "://");
    if (!p) {
        return false;
    }
    p += 3;
    const char *end = p;
    while (*end && *end != '/' && *end != '?' && *end != '#') {
        end++;
    }
    for (const char *q = end; q > p; q--) {
        if (q[-1] == '@') {
            p = q;
            break;
        }
    }
    const char *stop = end;
    if (*p == '[') {
        const char *close = memchr(p, ']', (size_t)(end - p));
        stop = close ? close + 1 : end;
    } else {
        for (const char *q = end; q > p; q--) {
            if (q[-1] == ':') {
                stop = q - 1;
                break;
            }
        }
    }
    if (stop > p && stop[-1] == '.') {
        stop--;
    }
    *host = p;
    *host_len = (size_t)(stop - p);
    return *host_len > 0;
}

bool web_allowed(const char *const *allow, size_t allow_len, const char *uri) {
    if (allow_len == 0) {
        return true;
    }
    if (!uri) {
        return false;
    }
    const char *colon = strchr(uri, ':');
    if (!colon) {
        return false;
    }
    size_t scheme = (size_t)(colon - uri);
    if (equals_ci(uri, scheme, "about") || equals_ci(uri, scheme, "data") || equals_ci(uri, scheme, "blob")) {
        return true;
    }
    if (!equals_ci(uri, scheme, "http") && !equals_ci(uri, scheme, "https")) {
        return false;
    }

    const char *host;
    size_t len;
    if (!uri_host(uri, &host, &len)) {
        return false;
    }
    for (size_t i = 0; i < allow_len; i++) {
        const char *pattern = allow[i];
        if (!pattern || !pattern[0]) {
            continue;
        }
        if (pattern[0] == '*' && pattern[1] == '.') {
            size_t suffix = strlen(pattern + 1);
            if (len > suffix && equals_ci(host + len - suffix, suffix, pattern + 1)) {
                return true;
            }
        } else if (equals_ci(host, len, pattern)) {
            return true;
        }
    }
    return false;
}
