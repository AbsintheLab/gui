#pragma once
#ifndef TYPES_WEBVIEW_H
#define TYPES_WEBVIEW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Operations of engine_web. The values match internal/web.
enum {
    WEB_LOAD_URL    = 0,
    WEB_LOAD_HTML   = 1,
    WEB_RELOAD      = 2,
    WEB_BACK        = 3,
    WEB_FORWARD     = 4,
    WEB_EVAL        = 5,
    WEB_ADD_SCRIPT  = 6,
    WEB_BRIDGE      = 7,
    WEB_CLOSE       = 8,
};

// Events of the web handler. The values match internal/web.
enum {
    WEB_EVENT_MESSAGE = 0, // a page called window.gui.send; data is the message
    WEB_EVENT_URL     = 1, // the browser moved to the address in data
    WEB_EVENT_CREATED = 2, // the engine took the element's state; data is its version
};

// What an element shows. The browser itself lives in the engine, apart from the element, so a
// page change only moves it; view_id finds it. Everything here is copied when the element is built.
typedef struct {
    uint64_t           view_id;     // 0 = nothing to show
    uint64_t           version;     // of the view's state this was copied from
    const char        *url;
    const char        *html;        // shown instead of url when not empty
    const char *const *scripts;     // run at the start of every page, before the page's own
    size_t             scripts_len;
    const char        *bridge;      // script that wires window.gui, empty = pages get no bridge
    const char        *profile;     // storage name, empty = the app's default
    bool               private_mode;
    const char        *user_agent;  // empty = the engine's own
    bool               dev_tools;
    const char *const *allow;       // hosts that may load inside the view, empty = all
    size_t             allow_len;
} WebView;

#endif
