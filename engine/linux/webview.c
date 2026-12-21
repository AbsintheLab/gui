#include <dlfcn.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "engine/shared/engine.h"
#include "engine/shared/webview/webview.h"

// WebKitGTK is loaded when the first WebView appears, so an app that never shows one needs neither
// its headers to build nor the library to run. Only what is used is declared here, with the WebKit
// objects as plain pointers; the enum values are the ones of its stable API.
enum {
    WK_INJECT_ALL_FRAMES        = 0,
    WK_INJECT_AT_DOCUMENT_START = 0,
    WK_POLICY_NAVIGATION        = 0,
    WK_COOKIES_SQLITE           = 1,
};

static const char *const wk_libraries[] = { "libwebkit2gtk-4.1.so.0", "libwebkit2gtk-4.0.so.37" };

static struct {
    void *lib;
    GtkWidget *(*view_new)(void *context);
    void       (*load_uri)(GtkWidget *view, const char *uri);
    void       (*load_html)(GtkWidget *view, const char *html, const char *base);
    void       (*reload)(GtkWidget *view);
    void       (*go_back)(GtkWidget *view);
    void       (*go_forward)(GtkWidget *view);
    // evaluate_javascript is the newer name (2.40); run_javascript is what older versions have.
    void       (*evaluate)(GtkWidget *view, const char *js, gssize length, const char *world,
                           const char *source, void *cancellable, void *callback, void *data);
    void       (*run)(GtkWidget *view, const char *js, void *cancellable, void *callback, void *data);
    const char *(*view_uri)(GtkWidget *view);
    void      *(*view_settings)(GtkWidget *view);
    void      *(*view_content)(GtkWidget *view);
    void       (*settings_developer)(void *settings, gboolean on);
    void       (*settings_agent)(void *settings, const char *agent);
    void       (*settings_popups)(void *settings, gboolean on);
    void      *(*context_new)(void *manager);
    void      *(*context_ephemeral)(void);
    void      *(*manager_new)(const char *first, ...);
    void      *(*manager_cookies)(void *manager);
    void       (*cookies_storage)(void *cookies, const char *file, int storage);
    gboolean   (*content_register)(void *content, const char *name);
    void       (*content_script)(void *content, void *script);
    void      *(*script_new)(const char *source, int frames, int time, const char *const *allow,
                             const char *const *block);
    void       (*script_unref)(void *script);
    void      *(*decision_action)(void *decision);
    void      *(*action_request)(void *action);
    gboolean   (*action_gesture)(void *action);
    const char *(*request_uri)(void *request);
    void       (*decision_ignore)(void *decision);
    void      *(*result_value)(void *result);
    char      *(*value_string)(void *value);
} wk;

static int wk_state; // 0 not tried, 1 ready, -1 unavailable

static bool wk_debug(void) {
    static int on = -1;
    if (on < 0) {
        on = getenv("GUI_WEBVIEW_DEBUG") != NULL;
    }
    return on > 0;
}

static void wk_log(const char *fmt, ...) {
    if (!wk_debug()) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    fputs("gui: webview: ", stderr);
    vfprintf(stderr, fmt, args);
    fputc('\n', stderr);
    va_end(args);
}

static char *wk_dup(const char *s) {
    if (!s || !s[0]) {
        return NULL;
    }
    size_t n = strlen(s) + 1;
    char *copy = malloc(n);
    if (copy) {
        memcpy(copy, s, n);
    }
    return copy;
}

static bool wk_push(char ***list, size_t *len, const char *s) {
    char *copy = wk_dup(s);
    char **grown = copy ? realloc(*list, (*len + 1) * sizeof(**list)) : NULL;
    if (!grown) {
        free(copy);
        return false;
    }
    *list = grown;
    grown[(*len)++] = copy;
    return true;
}

static void wk_free_list(char **list, size_t len) {
    for (size_t i = 0; i < len; i++) {
        free(list[i]);
    }
    free(list);
}

static bool wk_load(void) {
    if (wk_state != 0) {
        return wk_state > 0;
    }
    wk_state = -1;
    for (size_t i = 0; i < G_N_ELEMENTS(wk_libraries) && !wk.lib; i++) {
        wk.lib = dlopen(wk_libraries[i], RTLD_NOW | RTLD_LOCAL);
    }
    if (!wk.lib) {
        fprintf(stderr, "gui: WebView precisa do WebKitGTK (Debian/Ubuntu: sudo apt install libwebkit2gtk-4.1-0)\n");
        return false;
    }

    const char *missing = NULL;
#define WK_SYM(field, name)                                 \
    do {                                                    \
        *(void **)&wk.field = dlsym(wk.lib, name);          \
        if (!wk.field && !missing) {                        \
            missing = name;                                 \
        }                                                   \
    } while (0)
    WK_SYM(view_new, "webkit_web_view_new_with_context");
    WK_SYM(load_uri, "webkit_web_view_load_uri");
    WK_SYM(load_html, "webkit_web_view_load_html");
    WK_SYM(reload, "webkit_web_view_reload");
    WK_SYM(go_back, "webkit_web_view_go_back");
    WK_SYM(go_forward, "webkit_web_view_go_forward");
    WK_SYM(view_uri, "webkit_web_view_get_uri");
    WK_SYM(view_settings, "webkit_web_view_get_settings");
    WK_SYM(view_content, "webkit_web_view_get_user_content_manager");
    WK_SYM(settings_developer, "webkit_settings_set_enable_developer_extras");
    WK_SYM(settings_agent, "webkit_settings_set_user_agent");
    WK_SYM(settings_popups, "webkit_settings_set_javascript_can_open_windows_automatically");
    WK_SYM(context_new, "webkit_web_context_new_with_website_data_manager");
    WK_SYM(context_ephemeral, "webkit_web_context_new_ephemeral");
    WK_SYM(manager_new, "webkit_website_data_manager_new");
    WK_SYM(manager_cookies, "webkit_website_data_manager_get_cookie_manager");
    WK_SYM(cookies_storage, "webkit_cookie_manager_set_persistent_storage");
    WK_SYM(content_register, "webkit_user_content_manager_register_script_message_handler");
    WK_SYM(content_script, "webkit_user_content_manager_add_script");
    WK_SYM(script_new, "webkit_user_script_new");
    WK_SYM(script_unref, "webkit_user_script_unref");
    WK_SYM(decision_action, "webkit_navigation_policy_decision_get_navigation_action");
    WK_SYM(action_request, "webkit_navigation_action_get_request");
    WK_SYM(action_gesture, "webkit_navigation_action_is_user_gesture");
    WK_SYM(request_uri, "webkit_uri_request_get_uri");
    WK_SYM(decision_ignore, "webkit_policy_decision_ignore");
    WK_SYM(result_value, "webkit_javascript_result_get_js_value");
    WK_SYM(value_string, "jsc_value_to_string");
#undef WK_SYM
    *(void **)&wk.evaluate = dlsym(wk.lib, "webkit_web_view_evaluate_javascript");
    *(void **)&wk.run = dlsym(wk.lib, "webkit_web_view_run_javascript");
    if (!wk.evaluate && !wk.run && !missing) {
        missing = "webkit_web_view_evaluate_javascript";
    }
    if (missing) {
        fprintf(stderr, "gui: WebView: the installed WebKitGTK has no %s\n", missing);
        return false;
    }
    wk_state = 1;
    return true;
}

// Storage. Browsers share a WebKit context by (profile, private), which is what shares cookies
// and local storage between views of the same profile.

typedef struct {
    char *profile;
    bool  private_mode;
    void *context;
} WkContext;

static WkContext *wk_contexts;
static size_t     wk_contexts_len;

static char *wk_exe_name(void) {
    char *link = g_file_read_link("/proc/self/exe", NULL);
    char *name = link ? g_path_get_basename(link) : NULL;
    g_free(link);
    if (!name || !name[0]) {
        g_free(name);
        name = g_strdup(g_get_prgname() ? g_get_prgname() : "app");
    }
    return name;
}

// <base>/<exe>/webview/<profile>, created if missing. The profile name is made file-safe.
static char *wk_dir(const char *base, const char *profile, bool private_mode) {
    char *exe = wk_exe_name();
    char *safe = g_strdup(profile && profile[0] ? profile : "default");
    for (char *p = safe; *p; p++) {
        if (strchr("/\\:*?\"<>|", *p) || (unsigned char)*p < 0x20) {
            *p = '_';
        }
    }
    if (safe[0] == '.') {
        safe[0] = '_';
    }
    char *folder = private_mode ? g_strconcat(safe, "-private", NULL) : g_strdup(safe);
    char *path = g_build_filename(base, exe, "webview", folder, NULL);
    g_mkdir_with_parents(path, 0700);
    g_free(exe);
    g_free(safe);
    g_free(folder);
    return path;
}

static void *wk_context_new(const char *profile, bool private_mode) {
    if (private_mode) {
        return wk.context_ephemeral();
    }
    char *data = wk_dir(g_get_user_data_dir(), profile, false);
    char *cache = wk_dir(g_get_user_cache_dir(), profile, false);
    void *manager = wk.manager_new("base-data-directory", data, "base-cache-directory", cache, NULL);
    void *context = NULL;
    if (manager) {
        // Cookies only outlive the process when a file is given for them.
        char *cookies = g_build_filename(data, "cookies.sqlite", NULL);
        wk.cookies_storage(wk.manager_cookies(manager), cookies, WK_COOKIES_SQLITE);
        g_free(cookies);
        context = wk.context_new(manager);
        g_object_unref(manager); // the context keeps it
    }
    g_free(data);
    g_free(cache);
    return context;
}

static void *wk_context_for(const char *profile, bool private_mode) {
    const char *name = profile ? profile : "";
    for (size_t i = 0; i < wk_contexts_len; i++) {
        if (wk_contexts[i].private_mode == private_mode && strcmp(wk_contexts[i].profile, name) == 0) {
            return wk_contexts[i].context;
        }
    }
    void *context = wk_context_new(name, private_mode);
    char *copy = g_strdup(name);
    WkContext *grown = context ? realloc(wk_contexts, (wk_contexts_len + 1) * sizeof(*grown)) : NULL;
    if (!grown) {
        g_free(copy);
        if (context) {
            g_object_unref(context);
        }
        return NULL;
    }
    wk_contexts = grown;
    wk_contexts[wk_contexts_len++] = (WkContext){ copy, private_mode, context };
    return context;
}

// Browser

struct Browser {
    uint64_t   id;
    GtkWidget *area;    // the engine's drawing area, below the browsers
    GtkWidget *overlay; // holds the area and the browsers above it
    GtkWidget *view;
    void      *content; // the view's script and message manager
    char      *bridge;
    char     **scripts;
    size_t     scripts_len;
    char     **allow;
    size_t     allow_len;
    int        x, y, width, height;
    bool       shown;
    bool       dead; // GTK destroyed the view with the window
};

static bool wk_has_script(const Browser *b, const char *js) {
    for (size_t i = 0; i < b->scripts_len; i++) {
        if (strcmp(b->scripts[i], js) == 0) {
            return true;
        }
    }
    return false;
}

static void wk_add_script(Browser *b, const char *js) {
    void *script = wk.script_new(js, WK_INJECT_ALL_FRAMES, WK_INJECT_AT_DOCUMENT_START, NULL, NULL);
    if (script) {
        wk.content_script(b->content, script);
        wk.script_unref(script);
    }
}

static void wk_eval(Browser *b, const char *js) {
    if (wk.evaluate) {
        wk.evaluate(b->view, js, -1, NULL, NULL, NULL, NULL, NULL);
    } else {
        wk.run(b->view, js, NULL, NULL, NULL);
    }
}

// The HTML wins over the address, as it does in the element: an empty string is nothing.
static void wk_navigate(Browser *b, const char *url, const char *html) {
    if (html && html[0]) {
        wk.load_html(b->view, html, NULL);
    } else if (url && url[0]) {
        wk.load_uri(b->view, url);
    }
}

static void wk_open_external(Browser *b, const char *uri) {
    wk_log("opening in the system browser: %s", uri);
    GtkWidget *top = gtk_widget_get_toplevel(b->area);
    GError *error = NULL;
    gtk_show_uri_on_window(GTK_IS_WINDOW(top) ? GTK_WINDOW(top) : NULL, uri, GDK_CURRENT_TIME, &error);
    g_clear_error(&error);
}

typedef struct {
    uint64_t id;
    char    *uri;
} WkLoad;

// Loads on the next turn of the loop, not from inside the policy decision that asked for it.
static gboolean wk_idle_load(gpointer data) {
    WkLoad *load = data;
    Browser *b = web_find(load->id);
    if (b && !b->dead) {
        wk.load_uri(b->view, load->uri);
    }
    g_free(load->uri);
    g_free(load);
    return G_SOURCE_REMOVE;
}

static void wk_load_later(Browser *b, const char *uri) {
    WkLoad *load = g_new0(WkLoad, 1);
    load->id = b->id;
    load->uri = g_strdup(uri);
    g_idle_add(wk_idle_load, load);
}

// Navigations. An address outside the allow list does not load; a click on it hands it to the
// system browser, a page that navigates by itself gets nothing. The allow list also covers frames,
// as WebKitGTK does not say which frame a message came from.
static gboolean wk_on_policy(GtkWidget *view, void *decision, int type, Browser *b) {
    (void)view;
    if (type != WK_POLICY_NAVIGATION) {
        return FALSE;
    }
    void *action = wk.decision_action(decision);
    void *request = action ? wk.action_request(action) : NULL;
    const char *uri = request ? wk.request_uri(request) : NULL;
    bool user = action && wk.action_gesture(action);
    bool allowed = uri && web_allowed((const char *const *)b->allow, b->allow_len, uri);
    wk_log("navigation to %s (allowed: %d, user initiated: %d)", uri ? uri : "?", (int)allowed, (int)user);

    if (allowed) {
        return FALSE;
    }
    wk.decision_ignore(decision);
    if (user && web_is_http(uri)) {
        wk_open_external(b, uri);
    }
    return TRUE;
}

// A page asked for a new window (window.open, target=_blank). WebKit never gets one: an allowed
// http(s) address loads in this view, a click on another host's address goes to the system browser,
// and anything else (window.open() with no address, say) is dropped.
static GtkWidget *wk_on_create(GtkWidget *view, void *action, Browser *b) {
    (void)view;
    void *request = action ? wk.action_request(action) : NULL;
    const char *uri = request ? wk.request_uri(request) : NULL;
    bool user = action && wk.action_gesture(action);
    bool allowed = uri && web_allowed((const char *const *)b->allow, b->allow_len, uri);
    wk_log("new window for %s (allowed: %d, user initiated: %d)", uri ? uri : "?", (int)allowed, (int)user);

    if (allowed && web_is_http(uri)) {
        wk_load_later(b, uri);
    } else if (!allowed && user && web_is_http(uri)) {
        wk_open_external(b, uri);
    }
    return NULL;
}

// The address changed. Local pages (SetHTML shows about:blank) are not reported.
static void wk_on_uri(GObject *view, GParamSpec *spec, Browser *b) {
    (void)view;
    (void)spec;
    const char *uri = wk.view_uri(b->view);
    if (uri && strncmp(uri, "data:", 5) != 0 && strncmp(uri, "about:", 6) != 0) {
        engine_web_event(b->id, WEB_EVENT_URL, uri);
    }
}

// A page called window.gui.send. Only a view with a bridge listens: that is what puts window.gui
// in pages in the first place.
static void wk_on_message(GObject *content, void *result, Browser *b) {
    (void)content;
    if (!b->bridge || !result) {
        return;
    }
    void *value = wk.result_value(result);
    char *text = value ? wk.value_string(value) : NULL;
    if (text) {
        engine_web_event(b->id, WEB_EVENT_MESSAGE, text);
        g_free(text);
    }
}

static void wk_on_destroy(GtkWidget *view, Browser *b) {
    (void)view;
    b->dead = true;
}

// Where a browser sits in the overlay. The area underneath keeps every other pixel.
static gboolean wk_on_child_position(GtkOverlay *overlay, GtkWidget *child, GdkRectangle *alloc, gpointer data) {
    (void)overlay;
    (void)data;
    Browser *b = g_object_get_data(G_OBJECT(child), "gui-web");
    if (!b) {
        return FALSE;
    }
    alloc->x = b->x;
    alloc->y = b->y;
    alloc->width = b->width;
    alloc->height = b->height;
    return TRUE;
}

// The window holds the drawing area; the first browser puts an overlay between them, so apps
// that never show a WebView keep the window exactly as it was.
static GtkWidget *wk_overlay_for(GtkWidget *area) {
    GtkWidget *parent = gtk_widget_get_parent(area);
    if (GTK_IS_OVERLAY(parent)) {
        return parent;
    }
    if (!parent || !GTK_IS_CONTAINER(parent)) {
        return NULL;
    }
    GtkWidget *overlay = gtk_overlay_new();
    bool focused = gtk_widget_has_focus(area);
    g_object_ref(area);
    gtk_container_remove(GTK_CONTAINER(parent), area);
    gtk_container_add(GTK_CONTAINER(overlay), area);
    gtk_container_add(GTK_CONTAINER(parent), overlay);
    g_object_unref(area);
    g_signal_connect(overlay, "get-child-position", G_CALLBACK(wk_on_child_position), NULL);
    gtk_widget_show(overlay);
    if (focused) {
        gtk_widget_grab_focus(area);
    }
    return overlay;
}

static void wk_free_browser(Browser *b) {
    free(b->bridge);
    wk_free_list(b->scripts, b->scripts_len);
    wk_free_list(b->allow, b->allow_len);
    free(b);
}

Browser *browser_create(const WebView *spec, void *parent) {
    GtkWidget *area = parent;
    if (!wk_load()) {
        return NULL;
    }
    GtkWidget *overlay = wk_overlay_for(area);
    void *context = wk_context_for(spec->profile, spec->private_mode);
    if (!overlay || !context) {
        return NULL;
    }

    Browser *b = calloc(1, sizeof(*b));
    if (!b) {
        return NULL;
    }
    b->id = spec->view_id;
    b->area = area;
    b->overlay = overlay;
    b->bridge = wk_dup(spec->bridge);
    for (size_t i = 0; i < spec->scripts_len; i++) {
        wk_push(&b->scripts, &b->scripts_len, spec->scripts[i]);
    }
    for (size_t i = 0; i < spec->allow_len; i++) {
        wk_push(&b->allow, &b->allow_len, spec->allow[i]);
    }

    b->view = wk.view_new(context);
    if (!b->view) {
        wk_free_browser(b);
        return NULL;
    }
    g_object_ref_sink(b->view);
    b->content = g_object_ref(wk.view_content(b->view));
    gtk_widget_set_no_show_all(b->view, TRUE); // shown when it is placed
    g_object_set_data(G_OBJECT(b->view), "gui-web", b);

    void *settings = wk.view_settings(b->view);
    if (settings) {
        wk.settings_developer(settings, spec->dev_tools);
        wk.settings_popups(settings, TRUE); // window.open reaches wk_on_policy instead of being dropped
        if (spec->user_agent && spec->user_agent[0]) {
            wk.settings_agent(settings, spec->user_agent);
        }
    }

    g_signal_connect(b->view, "decide-policy", G_CALLBACK(wk_on_policy), b);
    g_signal_connect(b->view, "create", G_CALLBACK(wk_on_create), b);
    g_signal_connect(b->view, "notify::uri", G_CALLBACK(wk_on_uri), b);
    g_signal_connect(b->view, "destroy", G_CALLBACK(wk_on_destroy), b);
    // Registered for every view; messages are only heard once the view has a bridge.
    g_signal_connect(b->content, "script-message-received::gui", G_CALLBACK(wk_on_message), b);
    wk.content_register(b->content, "gui");

    if (b->bridge) {
        wk_add_script(b, b->bridge);
    }
    for (size_t i = 0; i < b->scripts_len; i++) {
        wk_add_script(b, b->scripts[i]);
    }

    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), b->view);
    wk_navigate(b, spec->url, spec->html);
    return b;
}

void browser_destroy(Browser *b) {
    g_signal_handlers_disconnect_by_data(b->view, b);
    g_signal_handlers_disconnect_by_data(b->content, b);
    g_object_set_data(G_OBJECT(b->view), "gui-web", NULL);
    gtk_widget_destroy(b->view); // a view GTK already destroyed with the window is left as it is
    g_object_unref(b->view);
    g_object_unref(b->content);
    wk_free_browser(b);
}

void browser_place(Browser *b, int x, int y, int width, int height) {
    if (b->dead) {
        return;
    }
    if (width <= 0 || height <= 0) {
        if (b->shown) {
            if (gtk_widget_is_focus(b->view)) {
                gtk_widget_grab_focus(b->area); // keys go back to the engine's own elements
            }
            gtk_widget_hide(b->view);
            b->shown = false;
        }
        return;
    }
    bool moved = x != b->x || y != b->y || width != b->width || height != b->height;
    b->x = x;
    b->y = y;
    b->width = width;
    b->height = height;
    if (!b->shown) {
        gtk_widget_show(b->view);
        b->shown = true;
        moved = true;
    }
    if (moved) {
        gtk_widget_queue_resize(b->overlay);
    }
}

// A browser is a child widget of the window, so there is nothing to tell it when the window moves.
void browser_parent_moved(Browser *b) {
    (void)b;
}

void browser_command(Browser *b, int32_t op, const char *arg) {
    if (b->dead) {
        return;
    }
    switch (op) {
    case WEB_LOAD_URL:
        if (arg[0]) {
            wk.load_uri(b->view, arg);
        }
        break;
    case WEB_LOAD_HTML:
        wk.load_html(b->view, arg, NULL);
        break;
    case WEB_RELOAD:
        wk.reload(b->view);
        break;
    case WEB_BACK:
        wk.go_back(b->view);
        break;
    case WEB_FORWARD:
        wk.go_forward(b->view);
        break;
    case WEB_EVAL:
        wk_eval(b, arg);
        break;
    case WEB_ADD_SCRIPT:
        if (arg[0] && !wk_has_script(b, arg) && wk_push(&b->scripts, &b->scripts_len, arg)) {
            wk_add_script(b, arg);
        }
        break;
    case WEB_BRIDGE:
        if (arg[0] && !b->bridge) {
            b->bridge = wk_dup(arg);
            if (b->bridge) {
                wk_add_script(b, arg);
                wk_eval(b, arg); // the page already loaded gets window.gui too
            }
        }
        break;
    }
}

// Everything is gone when the window is: releases the contexts, so a later Start begins from
// scratch. The library stays loaded.
void browser_backend_shutdown(void) {
    for (size_t i = 0; i < wk_contexts_len; i++) {
        g_free(wk_contexts[i].profile);
        g_object_unref(wk_contexts[i].context);
    }
    free(wk_contexts);
    wk_contexts = NULL;
    wk_contexts_len = 0;
}
