#pragma once
#ifndef ENGINE_SHARED_WEBVIEW_WEBVIEW_H
#define ENGINE_SHARED_WEBVIEW_WEBVIEW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "types/webview.h"

// A native browser: WebView2 on Windows, WebKitGTK on Linux. It is a child widget of the window,
// drawn by the system above the engine's own drawing, so it ignores BorderRadius and ZIndex.
typedef struct Browser Browser;

// Backend, one per platform (engine/<os>/webview.c). UI thread only. parent is what the
// platform hosts children in: the HWND on Windows, the drawing area (GtkWidget *) on Linux.
//
// browser_create takes what it needs from spec and may finish creating the browser later;
// until then browser_command only records what the browser should do once it exists.
// browser_place puts the browser at a pixel rectangle of the parent, and hides it when
// width or height is 0.
Browser *browser_create(const WebView *spec, void *parent);
void     browser_destroy(Browser *b);
void     browser_place(Browser *b, int x, int y, int width, int height);
void     browser_command(Browser *b, int32_t op, const char *arg);
void     browser_parent_moved(Browser *b);
// Called once every browser is destroyed, to let the backend release what it shares.
void     browser_backend_shutdown(void);

// Registry, in engine/shared/webview/webview.c. Browsers are kept by id apart from the element
// tree, which ui_set_root rebuilds: a browser that no element shows is hidden, not destroyed.

// An element shows the browser in spec; created the first time its id is seen.
void web_attach(const WebView *spec, void *parent);
// The element that showed it is gone. Hidden by the next web_sweep unless attached again.
void web_detach(uint64_t view_id);
void web_sweep(void);
void web_place(uint64_t view_id, int x, int y, int width, int height);
// A command from Go (WEB_*), WEB_CLOSE destroys the browser.
void web_command(uint64_t view_id, int32_t op, const char *arg);
void web_parent_moved(void);
void web_shutdown(void);
// For a backend's callbacks; NULL once the browser is gone (or while browser_create runs).
Browser *web_find(uint64_t view_id);

// Whether uri may load inside the view: allow lists hosts ("exemplo.com" or "*.exemplo.com",
// subdomains only), and an empty list allows everything. about:, data: and blob: always load.
bool web_allowed(const char *const *allow, size_t allow_len, const char *uri);
// Whether uri is an http or https address, the only kind handed to the system browser.
bool web_is_http(const char *uri);

#endif
