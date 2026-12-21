// WebView2 backend of the WebView element. The system's WebView2 runtime is found and loaded when
// the first browser is shown, so an app without a WebView never touches it or COM. The SDK header
// is not needed: the few interfaces used are declared below with the SDK's slot order.
#include <shellapi.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "engine/shared/engine.h"
#include "engine/shared/webview/webview.h"

#ifndef KEY_WOW64_32KEY
#define KEY_WOW64_32KEY 0x0200
#endif
#ifndef LOAD_LIBRARY_SEARCH_APPLICATION_DIR
#define LOAD_LIBRARY_SEARCH_APPLICATION_DIR 0x00000200
#endif

#define WV_COINIT_STA 0x2
#define WV_RUNTIME_KEY L"Software\\Microsoft\\EdgeUpdate\\ClientState\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}"
#define WV_MIN_BROWSER L"86.0.616.0"

#if defined(__aarch64__) || defined(_M_ARM64)
#define WV_ARCH L"arm64"
#elif defined(__x86_64__) || defined(_M_X64)
#define WV_ARCH L"x64"
#else
#define WV_ARCH L"x86"
#endif

// COM

#define WV_UNKNOWN(T)                                                  \
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(T *, REFIID, void **); \
    ULONG (STDMETHODCALLTYPE *AddRef)(T *);                            \
    ULONG (STDMETHODCALLTYPE *Release)(T *)

#define wv_call(obj, method, ...) ((obj)->lpVtbl->method((obj), __VA_ARGS__))
#define wv_call0(obj, method) ((obj)->lpVtbl->method(obj))

typedef struct ICoreWebView2Settings ICoreWebView2Settings;
typedef struct ICoreWebView2Settings2 ICoreWebView2Settings2;
typedef struct ICoreWebView2 ICoreWebView2;
typedef struct ICoreWebView2Controller ICoreWebView2Controller;
typedef struct ICoreWebView2Environment ICoreWebView2Environment;
typedef struct ICoreWebView2NavigationStartingEventArgs ICoreWebView2NavigationStartingEventArgs;
typedef struct ICoreWebView2NewWindowRequestedEventArgs ICoreWebView2NewWindowRequestedEventArgs;
typedef struct ICoreWebView2WebMessageReceivedEventArgs ICoreWebView2WebMessageReceivedEventArgs;
typedef INT64 WvToken;

struct ICoreWebView2SettingsVtbl {
    WV_UNKNOWN(ICoreWebView2Settings);
    void *get_IsScriptEnabled;                  // 3
    void *put_IsScriptEnabled;                  // 4
    void *get_IsWebMessageEnabled;              // 5
    void *put_IsWebMessageEnabled;              // 6
    void *get_AreDefaultScriptDialogsEnabled;   // 7
    void *put_AreDefaultScriptDialogsEnabled;   // 8
    void *get_IsStatusBarEnabled;               // 9
    void *put_IsStatusBarEnabled;               // 10
    void *get_AreDevToolsEnabled;               // 11
    HRESULT (STDMETHODCALLTYPE *put_AreDevToolsEnabled)(ICoreWebView2Settings *, BOOL); // 12
};
struct ICoreWebView2Settings { const struct ICoreWebView2SettingsVtbl *lpVtbl; };

struct ICoreWebView2Settings2Vtbl {
    WV_UNKNOWN(ICoreWebView2Settings2);
    void *settings[18];                         // 3..20, the ICoreWebView2Settings methods
    void *get_UserAgent;                        // 21
    HRESULT (STDMETHODCALLTYPE *put_UserAgent)(ICoreWebView2Settings2 *, LPCWSTR); // 22
};
struct ICoreWebView2Settings2 { const struct ICoreWebView2Settings2Vtbl *lpVtbl; };

struct ICoreWebView2NavigationStartingEventArgsVtbl {
    WV_UNKNOWN(ICoreWebView2NavigationStartingEventArgs);
    HRESULT (STDMETHODCALLTYPE *get_Uri)(ICoreWebView2NavigationStartingEventArgs *, LPWSTR *); // 3
    HRESULT (STDMETHODCALLTYPE *get_IsUserInitiated)(ICoreWebView2NavigationStartingEventArgs *, BOOL *); // 4
    void *get_IsRedirected;                     // 5
    void *get_RequestHeaders;                   // 6
    void *get_Cancel;                           // 7
    HRESULT (STDMETHODCALLTYPE *put_Cancel)(ICoreWebView2NavigationStartingEventArgs *, BOOL); // 8
};
struct ICoreWebView2NavigationStartingEventArgs {
    const struct ICoreWebView2NavigationStartingEventArgsVtbl *lpVtbl;
};

struct ICoreWebView2NewWindowRequestedEventArgsVtbl {
    WV_UNKNOWN(ICoreWebView2NewWindowRequestedEventArgs);
    HRESULT (STDMETHODCALLTYPE *get_Uri)(ICoreWebView2NewWindowRequestedEventArgs *, LPWSTR *); // 3
    void *put_NewWindow;                        // 4
    void *get_NewWindow;                        // 5
    HRESULT (STDMETHODCALLTYPE *put_Handled)(ICoreWebView2NewWindowRequestedEventArgs *, BOOL); // 6
    void *get_Handled;                          // 7
    HRESULT (STDMETHODCALLTYPE *get_IsUserInitiated)(ICoreWebView2NewWindowRequestedEventArgs *, BOOL *); // 8
};
struct ICoreWebView2NewWindowRequestedEventArgs {
    const struct ICoreWebView2NewWindowRequestedEventArgsVtbl *lpVtbl;
};

struct ICoreWebView2WebMessageReceivedEventArgsVtbl {
    WV_UNKNOWN(ICoreWebView2WebMessageReceivedEventArgs);
    HRESULT (STDMETHODCALLTYPE *get_Source)(ICoreWebView2WebMessageReceivedEventArgs *, LPWSTR *); // 3
    void *get_WebMessageAsJson;                 // 4
    HRESULT (STDMETHODCALLTYPE *TryGetWebMessageAsString)(ICoreWebView2WebMessageReceivedEventArgs *, LPWSTR *); // 5
};
struct ICoreWebView2WebMessageReceivedEventArgs {
    const struct ICoreWebView2WebMessageReceivedEventArgsVtbl *lpVtbl;
};

struct ICoreWebView2Vtbl {
    WV_UNKNOWN(ICoreWebView2);
    HRESULT (STDMETHODCALLTYPE *get_Settings)(ICoreWebView2 *, ICoreWebView2Settings **);   // 3
    HRESULT (STDMETHODCALLTYPE *get_Source)(ICoreWebView2 *, LPWSTR *);                      // 4
    HRESULT (STDMETHODCALLTYPE *Navigate)(ICoreWebView2 *, LPCWSTR);                         // 5
    HRESULT (STDMETHODCALLTYPE *NavigateToString)(ICoreWebView2 *, LPCWSTR);                 // 6
    HRESULT (STDMETHODCALLTYPE *add_NavigationStarting)(ICoreWebView2 *, void *, WvToken *); // 7
    void *remove_NavigationStarting;            // 8
    void *add_ContentLoading;                   // 9
    void *remove_ContentLoading;                // 10
    HRESULT (STDMETHODCALLTYPE *add_SourceChanged)(ICoreWebView2 *, void *, WvToken *);      // 11
    void *remove_SourceChanged;                 // 12
    void *add_HistoryChanged;                   // 13
    void *remove_HistoryChanged;                // 14
    void *add_NavigationCompleted;              // 15
    void *remove_NavigationCompleted;           // 16
    HRESULT (STDMETHODCALLTYPE *add_FrameNavigationStarting)(ICoreWebView2 *, void *, WvToken *); // 17
    void *remove_FrameNavigationStarting;       // 18
    void *add_FrameNavigationCompleted;         // 19
    void *remove_FrameNavigationCompleted;      // 20
    void *add_ScriptDialogOpening;              // 21
    void *remove_ScriptDialogOpening;           // 22
    void *add_PermissionRequested;              // 23
    void *remove_PermissionRequested;           // 24
    void *add_ProcessFailed;                    // 25
    void *remove_ProcessFailed;                 // 26
    HRESULT (STDMETHODCALLTYPE *AddScriptToExecuteOnDocumentCreated)(ICoreWebView2 *, LPCWSTR, void *); // 27
    void *RemoveScriptToExecuteOnDocumentCreated; // 28
    HRESULT (STDMETHODCALLTYPE *ExecuteScript)(ICoreWebView2 *, LPCWSTR, void *);            // 29
    void *CapturePreview;                       // 30
    HRESULT (STDMETHODCALLTYPE *Reload)(ICoreWebView2 *);                                    // 31
    void *PostWebMessageAsJson;                 // 32
    void *PostWebMessageAsString;               // 33
    HRESULT (STDMETHODCALLTYPE *add_WebMessageReceived)(ICoreWebView2 *, void *, WvToken *); // 34
    void *remove_WebMessageReceived;            // 35
    void *CallDevToolsProtocolMethod;           // 36
    void *get_BrowserProcessId;                 // 37
    void *get_CanGoBack;                        // 38
    void *get_CanGoForward;                     // 39
    HRESULT (STDMETHODCALLTYPE *GoBack)(ICoreWebView2 *);                                    // 40
    HRESULT (STDMETHODCALLTYPE *GoForward)(ICoreWebView2 *);                                 // 41
    void *GetDevToolsProtocolEventReceiver;     // 42
    void *Stop;                                 // 43
    HRESULT (STDMETHODCALLTYPE *add_NewWindowRequested)(ICoreWebView2 *, void *, WvToken *); // 44
};
struct ICoreWebView2 { const struct ICoreWebView2Vtbl *lpVtbl; };

struct ICoreWebView2ControllerVtbl {
    WV_UNKNOWN(ICoreWebView2Controller);
    void *get_IsVisible;                        // 3
    HRESULT (STDMETHODCALLTYPE *put_IsVisible)(ICoreWebView2Controller *, BOOL);             // 4
    void *get_Bounds;                           // 5
    HRESULT (STDMETHODCALLTYPE *put_Bounds)(ICoreWebView2Controller *, RECT);                // 6
    void *get_ZoomFactor;                       // 7
    void *put_ZoomFactor;                       // 8
    void *add_ZoomFactorChanged;                // 9
    void *remove_ZoomFactorChanged;             // 10
    void *SetBoundsAndZoomFactor;               // 11
    void *MoveFocus;                            // 12
    void *add_MoveFocusRequested;               // 13
    void *remove_MoveFocusRequested;            // 14
    void *add_GotFocus;                         // 15
    void *remove_GotFocus;                      // 16
    void *add_LostFocus;                        // 17
    void *remove_LostFocus;                     // 18
    void *add_AcceleratorKeyPressed;            // 19
    void *remove_AcceleratorKeyPressed;         // 20
    void *get_ParentWindow;                     // 21
    void *put_ParentWindow;                     // 22
    HRESULT (STDMETHODCALLTYPE *NotifyParentWindowPositionChanged)(ICoreWebView2Controller *); // 23
    HRESULT (STDMETHODCALLTYPE *Close)(ICoreWebView2Controller *);                           // 24
    HRESULT (STDMETHODCALLTYPE *get_CoreWebView2)(ICoreWebView2Controller *, ICoreWebView2 **); // 25
};
struct ICoreWebView2Controller { const struct ICoreWebView2ControllerVtbl *lpVtbl; };

struct ICoreWebView2EnvironmentVtbl {
    WV_UNKNOWN(ICoreWebView2Environment);
    HRESULT (STDMETHODCALLTYPE *CreateCoreWebView2Controller)(ICoreWebView2Environment *, HWND, void *); // 3
};
struct ICoreWebView2Environment { const struct ICoreWebView2EnvironmentVtbl *lpVtbl; };

// Environment10 adds controller options (runtime 112 and later); it extends the environment
// interfaces up to Environment9, whose methods are slots 3..19.
typedef struct ICoreWebView2ControllerOptions ICoreWebView2ControllerOptions;
typedef struct ICoreWebView2Environment10 ICoreWebView2Environment10;

struct ICoreWebView2Environment10Vtbl {
    WV_UNKNOWN(ICoreWebView2Environment10);
    void *environment[17];                      // 3..19
    HRESULT (STDMETHODCALLTYPE *CreateCoreWebView2ControllerOptions)(ICoreWebView2Environment10 *, ICoreWebView2ControllerOptions **); // 20
    HRESULT (STDMETHODCALLTYPE *CreateCoreWebView2ControllerWithOptions)(ICoreWebView2Environment10 *, HWND, ICoreWebView2ControllerOptions *, void *); // 21
};
struct ICoreWebView2Environment10 { const struct ICoreWebView2Environment10Vtbl *lpVtbl; };

struct ICoreWebView2ControllerOptionsVtbl {
    WV_UNKNOWN(ICoreWebView2ControllerOptions);
    void *get_ProfileName;                      // 3
    void *put_ProfileName;                      // 4
    void *get_IsInPrivateModeEnabled;           // 5
    HRESULT (STDMETHODCALLTYPE *put_IsInPrivateModeEnabled)(ICoreWebView2ControllerOptions *, BOOL); // 6
};
struct ICoreWebView2ControllerOptions { const struct ICoreWebView2ControllerOptionsVtbl *lpVtbl; };

// IIDs of the interfaces this file implements or asks for.
static const GUID wv_iid_unknown = { 0x00000000, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
static const GUID wv_iid_env_done = { 0x4e8a3389, 0xc9d8, 0x4bd2, { 0xb6, 0xb5, 0x12, 0x4f, 0xee, 0x6c, 0xc1, 0x4d } };
static const GUID wv_iid_controller_done = { 0x6c4819f3, 0xc9b7, 0x4260, { 0x81, 0x27, 0xc9, 0xf5, 0xbd, 0xe7, 0xf6, 0x8c } };
static const GUID wv_iid_message = { 0x57213f19, 0x00e6, 0x49fa, { 0x8e, 0x07, 0x89, 0x8e, 0xa0, 0x1e, 0xcb, 0xd2 } };
static const GUID wv_iid_navigating = { 0x9adbe429, 0xf36d, 0x432b, { 0x9d, 0xdc, 0xf8, 0x88, 0x1f, 0xbd, 0x76, 0xe3 } };
static const GUID wv_iid_source = { 0x3c067f9f, 0x5388, 0x4772, { 0x81, 0x48, 0x79, 0xf7, 0xef, 0x1a, 0xa1, 0x8e } };
static const GUID wv_iid_new_window = { 0xd4c185fe, 0xc81c, 0x4989, { 0x97, 0xaf, 0x2d, 0x3f, 0xa7, 0xab, 0x56, 0x51 } };
static const GUID wv_iid_settings2 = { 0xee9a0f68, 0xf46c, 0x4e32, { 0xac, 0x23, 0xef, 0x8c, 0xac, 0x22, 0x4d, 0x2a } };
static const GUID wv_iid_options = { 0x2fde08a8, 0x1e9a, 0x4766, { 0x8c, 0x05, 0x95, 0xa9, 0xce, 0xb9, 0xd1, 0xc5 } };
static const GUID wv_iid_env10 = { 0xee0eb9df, 0x6f12, 0x46ce, { 0xb5, 0x3f, 0x3f, 0x47, 0xb9, 0xc9, 0x28, 0xe0 } };

typedef HRESULT (WINAPI *WvCoInitializeEx)(LPVOID, DWORD);
typedef void (WINAPI *WvCoUninitialize)(void);
typedef void (WINAPI *WvCoTaskMemFree)(LPVOID);
typedef LPVOID (WINAPI *WvCoTaskMemAlloc)(SIZE_T);
typedef HRESULT (STDAPICALLTYPE *WvCreateEnv)(PCWSTR, PCWSTR, void *, void *);
typedef HRESULT (STDAPICALLTYPE *WvCreateEnvInternal)(BOOL, int, PCWSTR, void *, void *);

static WvCoInitializeEx    wv_co_initialize;
static WvCoUninitialize    wv_co_uninitialize;
static WvCoTaskMemFree     wv_co_free;
static WvCoTaskMemAlloc    wv_co_alloc;
static WvCreateEnv         wv_create_env;
static WvCreateEnvInternal wv_create_env_internal;
static int                 wv_runtime_state; // 0 not tried, 1 ready, -1 unavailable
static bool                wv_com_started;
static bool                wv_closing;

static bool wv_debug(void) {
    static int on = -1;
    if (on < 0) {
        on = GetEnvironmentVariableW(L"GUI_WEBVIEW_DEBUG", NULL, 0) > 0;
    }
    return on > 0;
}

static void wv_log(const char *fmt, ...) {
    if (!wv_debug()) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    fputs("gui: webview: ", stderr);
    vfprintf(stderr, fmt, args);
    fputc('\n', stderr);
    va_end(args);
}

static char *wv_dup(const char *s) {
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

static void wv_replace(char **dst, const char *s) {
    free(*dst);
    *dst = wv_dup(s);
}

static LPWSTR wv_co_dup(const wchar_t *s) {
    size_t n = (wcslen(s) + 1) * sizeof(wchar_t);
    LPWSTR copy = wv_co_alloc ? wv_co_alloc(n) : NULL;
    if (copy) {
        memcpy(copy, s, n);
    }
    return copy;
}

// Handlers: small COM objects the runtime calls back. One layout serves all of them; only
// Invoke differs, so each handler type has a vtable of its own.

typedef struct WvHandler WvHandler;

struct WvHandlerVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(WvHandler *, REFIID, void **);
    ULONG (STDMETHODCALLTYPE *AddRef)(WvHandler *);
    ULONG (STDMETHODCALLTYPE *Release)(WvHandler *);
    void *Invoke;
};

struct WvHandler {
    const struct WvHandlerVtbl *lpVtbl;
    LONG        refs;
    const GUID *iid;
    uint64_t    id;
    void       *data;
};

static void wv_log_guid(const char *what, REFIID id) {
    wv_log("%s {%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x}", what, (unsigned long)id->Data1, id->Data2,
           id->Data3, id->Data4[0], id->Data4[1], id->Data4[2], id->Data4[3], id->Data4[4], id->Data4[5],
           id->Data4[6], id->Data4[7]);
}

static HRESULT STDMETHODCALLTYPE wv_handler_query(WvHandler *h, REFIID riid, void **out) {
    if (IsEqualGUID(riid, &wv_iid_unknown) || IsEqualGUID(riid, h->iid)) {
        *out = h;
        InterlockedIncrement(&h->refs);
        return S_OK;
    }
    wv_log_guid("handler QueryInterface refused", riid);
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE wv_handler_add_ref(WvHandler *h) {
    return (ULONG)InterlockedIncrement(&h->refs);
}

static ULONG STDMETHODCALLTYPE wv_handler_release(WvHandler *h) {
    LONG refs = InterlockedDecrement(&h->refs);
    if (refs == 0) {
        free(h);
    }
    return (ULONG)refs;
}

static WvHandler *wv_handler_new(const struct WvHandlerVtbl *vtbl, const GUID *iid, uint64_t id, void *data) {
    WvHandler *h = calloc(1, sizeof(*h));
    if (h) {
        h->lpVtbl = vtbl;
        h->refs = 1;
        h->iid = iid;
        h->id = id;
        h->data = data;
    }
    return h;
}

#define WV_HANDLER_VTBL(name, invoke) \
    static const struct WvHandlerVtbl name = { wv_handler_query, wv_handler_add_ref, wv_handler_release, (void *)(invoke) }

// Environment options: the runtime asks for these when it starts. All of them are the SDK's defaults.

typedef struct WvOptions WvOptions;

struct WvOptionsVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(WvOptions *, REFIID, void **);
    ULONG (STDMETHODCALLTYPE *AddRef)(WvOptions *);
    ULONG (STDMETHODCALLTYPE *Release)(WvOptions *);
    HRESULT (STDMETHODCALLTYPE *get_AdditionalBrowserArguments)(WvOptions *, LPWSTR *);
    HRESULT (STDMETHODCALLTYPE *put_AdditionalBrowserArguments)(WvOptions *, LPCWSTR);
    HRESULT (STDMETHODCALLTYPE *get_Language)(WvOptions *, LPWSTR *);
    HRESULT (STDMETHODCALLTYPE *put_Language)(WvOptions *, LPCWSTR);
    HRESULT (STDMETHODCALLTYPE *get_TargetCompatibleBrowserVersion)(WvOptions *, LPWSTR *);
    HRESULT (STDMETHODCALLTYPE *put_TargetCompatibleBrowserVersion)(WvOptions *, LPCWSTR);
    HRESULT (STDMETHODCALLTYPE *get_AllowSingleSignOnUsingOSPrimaryAccount)(WvOptions *, BOOL *);
    HRESULT (STDMETHODCALLTYPE *put_AllowSingleSignOnUsingOSPrimaryAccount)(WvOptions *, BOOL);
};

struct WvOptions {
    const struct WvOptionsVtbl *lpVtbl;
    LONG                        refs;
};

static HRESULT STDMETHODCALLTYPE wv_options_query(WvOptions *o, REFIID riid, void **out) {
    if (IsEqualGUID(riid, &wv_iid_unknown) || IsEqualGUID(riid, &wv_iid_options)) {
        *out = o;
        InterlockedIncrement(&o->refs);
        return S_OK;
    }
    wv_log_guid("options QueryInterface refused", riid);
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE wv_options_add_ref(WvOptions *o) {
    return (ULONG)InterlockedIncrement(&o->refs);
}

static ULONG STDMETHODCALLTYPE wv_options_release(WvOptions *o) {
    LONG refs = InterlockedDecrement(&o->refs);
    if (refs == 0) {
        free(o);
    }
    return (ULONG)refs;
}

static HRESULT STDMETHODCALLTYPE wv_options_get_empty(WvOptions *o, LPWSTR *value) {
    (void)o;
    *value = NULL;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE wv_options_get_version(WvOptions *o, LPWSTR *value) {
    (void)o;
    *value = wv_co_dup(WV_MIN_BROWSER);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE wv_options_get_sso(WvOptions *o, BOOL *value) {
    (void)o;
    *value = FALSE;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE wv_options_put_string(WvOptions *o, LPCWSTR value) {
    (void)o;
    (void)value;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE wv_options_put_bool(WvOptions *o, BOOL value) {
    (void)o;
    (void)value;
    return S_OK;
}

static const struct WvOptionsVtbl wv_options_vtbl = {
    wv_options_query, wv_options_add_ref, wv_options_release,
    wv_options_get_empty, wv_options_put_string,
    wv_options_get_empty, wv_options_put_string,
    wv_options_get_version, wv_options_put_string,
    wv_options_get_sso, wv_options_put_bool,
};

// Runtime

static void wv_free_com(void *p) {
    if (p && wv_co_free) {
        wv_co_free(p);
    }
}

// Finds the installed runtime's EmbeddedBrowserWebView.dll the way the official loader does.
static bool wv_find_runtime_dll(wchar_t *out, size_t cap) {
    static const HKEY hives[] = { HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER };
    for (size_t i = 0; i < sizeof(hives) / sizeof(hives[0]); i++) {
        HKEY key;
        if (RegOpenKeyExW(hives[i], WV_RUNTIME_KEY, 0, KEY_READ | KEY_WOW64_32KEY, &key) != ERROR_SUCCESS) {
            continue;
        }
        wchar_t folder[MAX_PATH];
        DWORD size = (DWORD)(sizeof(folder) - sizeof(wchar_t));
        DWORD type = 0;
        LONG rc = RegQueryValueExW(key, L"EBWebView", NULL, &type, (BYTE *)folder, &size);
        RegCloseKey(key);
        if (rc != ERROR_SUCCESS || type != REG_SZ) {
            continue;
        }
        folder[size / sizeof(wchar_t)] = L'\0';
        if (folder[0] == L'\0') {
            continue;
        }
        _snwprintf(out, cap, L"%ls\\EBWebView\\%ls\\EmbeddedBrowserWebView.dll", folder, WV_ARCH);
        out[cap - 1] = L'\0';
        if (GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES) {
            return true;
        }
    }
    return false;
}

// Starts COM on the UI thread and resolves how to create environments: through WebView2Loader.dll
// when the app ships it next to the executable, else straight through the installed runtime.
static bool wv_runtime(void) {
    if (wv_runtime_state != 0) {
        return wv_runtime_state > 0;
    }
    wv_runtime_state = -1;

    HMODULE ole = LoadLibraryExW(L"ole32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!ole) {
        return false;
    }
    wv_co_initialize = (WvCoInitializeEx)load_proc(ole, "CoInitializeEx");
    wv_co_uninitialize = (WvCoUninitialize)load_proc(ole, "CoUninitialize");
    wv_co_free = (WvCoTaskMemFree)load_proc(ole, "CoTaskMemFree");
    wv_co_alloc = (WvCoTaskMemAlloc)load_proc(ole, "CoTaskMemAlloc");
    if (!wv_co_initialize || !wv_co_uninitialize || !wv_co_free || !wv_co_alloc) {
        return false;
    }
    HRESULT hr = wv_co_initialize(NULL, WV_COINIT_STA);
    if (FAILED(hr)) {
        fprintf(stderr, "gui: WebView precisa de COM em modo STA nesta thread (erro 0x%08lx)\n", (unsigned long)hr);
        return false;
    }
    wv_com_started = true;

    HMODULE loader = LoadLibraryExW(L"WebView2Loader.dll", NULL, LOAD_LIBRARY_SEARCH_APPLICATION_DIR);
    if (loader) {
        wv_create_env = (WvCreateEnv)load_proc(loader, "CreateCoreWebView2EnvironmentWithOptions");
    }
    if (!wv_create_env) {
        wchar_t path[MAX_PATH * 2];
        if (wv_find_runtime_dll(path, sizeof(path) / sizeof(path[0]))) {
            HMODULE dll = LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
            if (dll) {
                wv_create_env_internal = (WvCreateEnvInternal)load_proc(dll, "CreateWebViewEnvironmentWithOptionsInternal");
            }
        }
    }
    if (!wv_create_env && !wv_create_env_internal) {
        fprintf(stderr, "gui: WebView2 Runtime not found; install it from https://developer.microsoft.com/microsoft-edge/webview2/\n");
        return false;
    }
    wv_runtime_state = 1;
    return true;
}

// Environments: one per storage (profile name and private flag); a browser waits for its own.

enum { WV_ENV_IDLE, WV_ENV_CREATING, WV_ENV_READY, WV_ENV_FAILED };

typedef struct {
    char                     *profile;
    bool                      private_mode;
    int                       state;
    ICoreWebView2Environment *env;
    uint64_t                 *waiting;
    size_t                    waiting_len;
    size_t                    waiting_cap;
} WvEnv;

static WvEnv **wv_envs;
static size_t  wv_envs_len;

static WvEnv *wv_env_for(const char *profile, bool private_mode) {
    const char *name = profile ? profile : "";
    for (size_t i = 0; i < wv_envs_len; i++) {
        if (wv_envs[i]->private_mode == private_mode && strcmp(wv_envs[i]->profile, name) == 0) {
            return wv_envs[i];
        }
    }
    WvEnv *e = calloc(1, sizeof(*e));
    WvEnv **grown = realloc(wv_envs, (wv_envs_len + 1) * sizeof(*grown));
    char *copy = malloc(strlen(name) + 1);
    if (!e || !grown || !copy) {
        free(e);
        free(copy);
        if (grown) {
            wv_envs = grown;
        }
        return NULL;
    }
    strcpy(copy, name);
    e->profile = copy;
    e->private_mode = private_mode;
    wv_envs = grown;
    wv_envs[wv_envs_len++] = e;
    return e;
}

static void wv_env_wait(WvEnv *e, uint64_t id) {
    if (e->waiting_len == e->waiting_cap) {
        size_t cap = e->waiting_cap ? e->waiting_cap * 2 : 4;
        uint64_t *grown = realloc(e->waiting, cap * sizeof(*grown));
        if (!grown) {
            return;
        }
        e->waiting = grown;
        e->waiting_cap = cap;
    }
    e->waiting[e->waiting_len++] = id;
}

// %LOCALAPPDATA%\<exe>\WebView2\<profile>, created if missing. The profile name is made file-safe.
static wchar_t *wv_user_data(const WvEnv *e) {
    wchar_t base[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        n = GetTempPathW(MAX_PATH, base);
        if (n == 0 || n >= MAX_PATH) {
            return NULL;
        }
        if (base[n - 1] == L'\\') {
            base[n - 1] = L'\0';
        }
    }

    wchar_t exe[MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, exe, MAX_PATH);
    wchar_t *name = exe;
    if (len == 0 || len >= MAX_PATH) {
        wcscpy(exe, L"app");
    } else {
        for (wchar_t *p = exe; *p; p++) {
            if (*p == L'\\' || *p == L'/') {
                name = p + 1;
            }
        }
        wchar_t *dot = wcsrchr(name, L'.');
        if (dot) {
            *dot = L'\0';
        }
    }

    wchar_t *profile = e->profile[0] ? utf8_to_wide(e->profile) : NULL;
    wchar_t folder[MAX_PATH];
    _snwprintf(folder, MAX_PATH, L"%ls", profile ? profile : L"default");
    folder[MAX_PATH - 1] = L'\0';
    free(profile);
    for (wchar_t *p = folder; *p; p++) {
        if (wcschr(L"\\/:*?\"<>|", *p)) {
            *p = L'_';
        }
    }

    size_t cap = MAX_PATH * 2;
    wchar_t *path = malloc(cap * sizeof(wchar_t));
    if (!path) {
        return NULL;
    }
    _snwprintf(path, cap, L"%ls\\%ls\\WebView2\\%ls%ls", base, name, folder, e->private_mode ? L"-private" : L"");
    path[cap - 1] = L'\0';

    for (wchar_t *p = path + 3; *p; p++) {
        if (*p == L'\\') {
            *p = L'\0';
            CreateDirectoryW(path, NULL);
            *p = L'\\';
        }
    }
    CreateDirectoryW(path, NULL);
    return path;
}

// Browser

struct Browser {
    uint64_t                 id;
    HWND                     parent;
    WvEnv                   *env;
    ICoreWebView2Controller *controller;
    ICoreWebView2           *view;
    char                    *url;
    char                    *html;
    char                    *bridge;
    char                    *user_agent;
    char                   **scripts;
    size_t                   scripts_len;
    char                   **allow;
    size_t                   allow_len;
    bool                     dev_tools;
    int                      x, y, width, height;
    RECT                     bounds;
    bool                     shown;
};

// The browser browser_create is building right now. The runtime may finish a step before
// browser_create returns, which is before the registry knows the browser.
static Browser *wv_creating;

static Browser *wv_browser(uint64_t id) {
    return wv_creating && wv_creating->id == id ? wv_creating : web_find(id);
}

static bool wv_has_script(const Browser *b, const char *js) {
    for (size_t i = 0; i < b->scripts_len; i++) {
        if (strcmp(b->scripts[i], js) == 0) {
            return true;
        }
    }
    return false;
}

static bool wv_push(char ***list, size_t *len, const char *s) {
    char *copy = wv_dup(s);
    char **grown = copy ? realloc(*list, (*len + 1) * sizeof(**list)) : NULL;
    if (!grown) {
        free(copy);
        return false;
    }
    *list = grown;
    grown[(*len)++] = copy;
    return true;
}

static void wv_free_list(char **list, size_t len) {
    for (size_t i = 0; i < len; i++) {
        free(list[i]);
    }
    free(list);
}

static void wv_add_script(Browser *b, const char *js) {
    wchar_t *wide = utf8_to_wide(js);
    if (wide) {
        HRESULT hr = wv_call(b->view, AddScriptToExecuteOnDocumentCreated, wide, NULL);
        wv_log("AddScriptToExecuteOnDocumentCreated -> 0x%08lx", (unsigned long)hr);
        free(wide);
    }
}

static void wv_eval(Browser *b, const char *js) {
    wchar_t *wide = utf8_to_wide(js);
    if (wide) {
        HRESULT hr = wv_call(b->view, ExecuteScript, wide, NULL);
        wv_log("ExecuteScript -> 0x%08lx", (unsigned long)hr);
        free(wide);
    }
}

static void wv_navigate(Browser *b) {
    const char *text = b->html ? b->html : b->url;
    if (!text) {
        return;
    }
    wchar_t *wide = utf8_to_wide(text);
    if (wide) {
        HRESULT hr = b->html ? wv_call(b->view, NavigateToString, wide) : wv_call(b->view, Navigate, wide);
        wv_log("%s -> 0x%08lx", b->html ? "NavigateToString" : "Navigate", (unsigned long)hr);
        free(wide);
    }
}

static void wv_open_external(const wchar_t *uri) {
    wv_log("opening in the system browser: %ls", uri);
    ShellExecuteW(NULL, L"open", uri, NULL, NULL, SW_SHOWNORMAL);
}

static void wv_apply_place(Browser *b) {
    if (!b->controller) {
        return;
    }
    if (b->width <= 0 || b->height <= 0) {
        if (b->shown) {
            wv_call(b->controller, put_IsVisible, FALSE);
            b->shown = false;
        }
        return;
    }
    RECT r = { b->x, b->y, b->x + b->width, b->y + b->height };
    if (memcmp(&r, &b->bounds, sizeof(r)) != 0) {
        wv_call(b->controller, put_Bounds, r);
        b->bounds = r;
    }
    if (!b->shown) {
        wv_call(b->controller, put_IsVisible, TRUE);
        b->shown = true;
    }
}

// Event handlers. They find their browser by id, so one that is gone is simply not found.

static HRESULT STDMETHODCALLTYPE wv_on_navigating(WvHandler *h, ICoreWebView2 *sender,
                                                  ICoreWebView2NavigationStartingEventArgs *args) {
    (void)sender;
    Browser *b = wv_browser(h->id);
    LPWSTR uri = NULL;
    if (b && SUCCEEDED(wv_call(args, get_Uri, &uri)) && uri) {
        char *text = wide_to_utf8(uri, wcslen(uri));
        if (text && !web_allowed((const char *const *)b->allow, b->allow_len, text)) {
            wv_call(args, put_Cancel, TRUE);
            // Only a click hands the address to the system browser; a script never may.
            BOOL user = FALSE;
            wv_call(args, get_IsUserInitiated, &user);
            wv_log("blocked navigation to %s (user initiated: %d)", text, (int)user);
            if (user && web_is_http(text)) {
                wv_open_external(uri);
            }
        }
        free(text);
    }
    wv_free_com(uri);
    return S_OK;
}

// A page asked for a new window (window.open, target=_blank). The runtime never gets one: an allowed
// http(s) address loads in this view, a click on another host's address goes to the system browser,
// and anything else (window.open() with no address, say) is dropped.
static HRESULT STDMETHODCALLTYPE wv_on_new_window(WvHandler *h, ICoreWebView2 *sender,
                                                  ICoreWebView2NewWindowRequestedEventArgs *args) {
    Browser *b = wv_browser(h->id);
    LPWSTR uri = NULL;
    BOOL user = FALSE;
    wv_call(args, put_Handled, TRUE);
    wv_call(args, get_IsUserInitiated, &user);
    if (b && SUCCEEDED(wv_call(args, get_Uri, &uri)) && uri) {
        char *text = wide_to_utf8(uri, wcslen(uri));
        bool allowed = text && web_allowed((const char *const *)b->allow, b->allow_len, text);
        wv_log("new window for %s (allowed: %d, user initiated: %d)", text ? text : "?", (int)allowed, (int)user);
        if (allowed && web_is_http(text)) {
            wv_call(sender, Navigate, uri);
        } else if (!allowed && user && web_is_http(text)) {
            wv_open_external(uri);
        }
        free(text);
    }
    wv_free_com(uri);
    return S_OK;
}

// The address changed. Local pages (SetHTML shows a data: address) are not reported.
static HRESULT STDMETHODCALLTYPE wv_on_source(WvHandler *h, ICoreWebView2 *sender, void *args) {
    (void)args;
    LPWSTR uri = NULL;
    if (wv_browser(h->id) && SUCCEEDED(wv_call(sender, get_Source, &uri)) && uri) {
        char *text = wide_to_utf8(uri, wcslen(uri));
        if (text && strncmp(text, "data:", 5) != 0 && strncmp(text, "about:", 6) != 0) {
            engine_web_event(h->id, WEB_EVENT_URL, text);
        }
        free(text);
    }
    wv_free_com(uri);
    return S_OK;
}

// A page called window.gui.send. Only pages of allowed hosts are heard, and only when the view
// has a bridge, which is what puts window.gui in pages in the first place.
static HRESULT STDMETHODCALLTYPE wv_on_message(WvHandler *h, ICoreWebView2 *sender,
                                               ICoreWebView2WebMessageReceivedEventArgs *args) {
    (void)sender;
    Browser *b = wv_browser(h->id);
    if (!b || !b->bridge) {
        return S_OK;
    }
    LPWSTR source = NULL;
    LPWSTR message = NULL;
    bool allowed = false;
    if (SUCCEEDED(wv_call(args, get_Source, &source)) && source) {
        char *text = wide_to_utf8(source, wcslen(source));
        allowed = text && web_allowed((const char *const *)b->allow, b->allow_len, text);
        free(text);
    }
    if (allowed && SUCCEEDED(wv_call(args, TryGetWebMessageAsString, &message)) && message) {
        char *text = wide_to_utf8(message, wcslen(message));
        if (text) {
            engine_web_event(h->id, WEB_EVENT_MESSAGE, text);
            free(text);
        }
    }
    wv_free_com(source);
    wv_free_com(message);
    return S_OK;
}

WV_HANDLER_VTBL(wv_navigating_vtbl, wv_on_navigating);
WV_HANDLER_VTBL(wv_new_window_vtbl, wv_on_new_window);
WV_HANDLER_VTBL(wv_source_vtbl, wv_on_source);
WV_HANDLER_VTBL(wv_message_vtbl, wv_on_message);

typedef HRESULT (STDMETHODCALLTYPE *WvAddHandler)(ICoreWebView2 *, void *, WvToken *);

static void wv_hook(Browser *b, WvAddHandler add, const struct WvHandlerVtbl *vtbl, const GUID *iid) {
    WvHandler *h = wv_handler_new(vtbl, iid, b->id, NULL);
    if (!h) {
        return;
    }
    WvToken token = 0;
    HRESULT hr = add(b->view, h, &token);
    wv_log("add event -> 0x%08lx", (unsigned long)hr);
    wv_call0(h, Release);
}

// The controller exists: settings, events, scripts, then the page it was asked to show.
static void wv_configure(Browser *b) {
    wv_call(b->controller, put_IsVisible, FALSE); // until it is placed

    ICoreWebView2Settings *settings = NULL;
    if (SUCCEEDED(wv_call(b->view, get_Settings, &settings)) && settings) {
        wv_call(settings, put_AreDevToolsEnabled, b->dev_tools ? TRUE : FALSE);
        ICoreWebView2Settings2 *settings2 = NULL;
        if (b->user_agent && SUCCEEDED(wv_call(settings, QueryInterface, &wv_iid_settings2, (void **)&settings2)) &&
            settings2) {
            wchar_t *agent = utf8_to_wide(b->user_agent);
            if (agent) {
                wv_call(settings2, put_UserAgent, agent);
                free(agent);
            }
            wv_call0(settings2, Release);
        }
        wv_call0(settings, Release);
    }

    const struct ICoreWebView2Vtbl *v = b->view->lpVtbl;
    wv_hook(b, v->add_NavigationStarting, &wv_navigating_vtbl, &wv_iid_navigating);
    wv_hook(b, v->add_FrameNavigationStarting, &wv_navigating_vtbl, &wv_iid_navigating);
    wv_hook(b, v->add_NewWindowRequested, &wv_new_window_vtbl, &wv_iid_new_window);
    wv_hook(b, v->add_SourceChanged, &wv_source_vtbl, &wv_iid_source);
    wv_hook(b, v->add_WebMessageReceived, &wv_message_vtbl, &wv_iid_message);

    if (b->bridge) {
        wv_add_script(b, b->bridge);
    }
    for (size_t i = 0; i < b->scripts_len; i++) {
        wv_add_script(b, b->scripts[i]);
    }
    wv_apply_place(b);
    wv_navigate(b);
}

static HRESULT STDMETHODCALLTYPE wv_on_controller(WvHandler *h, HRESULT hr, ICoreWebView2Controller *controller) {
    Browser *b = wv_browser(h->id);
    if (FAILED(hr) || !controller) {
        fprintf(stderr, "gui: WebView2 did not create the browser (error 0x%08lx)\n", (unsigned long)hr);
        return S_OK;
    }
    if (!b) {
        wv_call0(controller, Close); // the browser was closed while this was being created
        return S_OK;
    }
    wv_call0(controller, AddRef);
    b->controller = controller;
    if (FAILED(wv_call(controller, get_CoreWebView2, &b->view)) || !b->view) {
        b->view = NULL;
        wv_call0(controller, Close);
        wv_call0(controller, Release);
        b->controller = NULL;
        return S_OK;
    }
    wv_configure(b);
    return S_OK;
}

WV_HANDLER_VTBL(wv_controller_vtbl, wv_on_controller);

// A private browser keeps nothing on disk: the runtime has to be asked for it per controller,
// which only newer runtimes can do. Without it the browser is not created rather than made
// non-private.
static HRESULT wv_create_private_controller(Browser *b, WvHandler *h) {
    ICoreWebView2Environment10 *env10 = NULL;
    HRESULT hr = wv_call(b->env->env, QueryInterface, &wv_iid_env10, (void **)&env10);
    if (FAILED(hr) || !env10) {
        fprintf(stderr, "gui: o modo privado do WebView precisa de um WebView2 Runtime mais novo; atualize-o\n");
        return FAILED(hr) ? hr : E_NOINTERFACE;
    }
    ICoreWebView2ControllerOptions *options = NULL;
    hr = wv_call(env10, CreateCoreWebView2ControllerOptions, &options);
    if (SUCCEEDED(hr) && options) {
        hr = wv_call(options, put_IsInPrivateModeEnabled, TRUE);
        if (SUCCEEDED(hr)) {
            hr = wv_call(env10, CreateCoreWebView2ControllerWithOptions, b->parent, options, h);
        }
        wv_call0(options, Release);
    }
    wv_call0(env10, Release);
    return hr;
}

static void wv_request_controller(Browser *b) {
    WvHandler *h = wv_handler_new(&wv_controller_vtbl, &wv_iid_controller_done, b->id, NULL);
    if (!h) {
        return;
    }
    HRESULT hr = b->env->private_mode ? wv_create_private_controller(b, h)
                                      : wv_call(b->env->env, CreateCoreWebView2Controller, b->parent, h);
    wv_log("CreateCoreWebView2Controller -> 0x%08lx", (unsigned long)hr);
    if (FAILED(hr)) {
        fprintf(stderr, "gui: WebView2 did not create the browser (error 0x%08lx)\n", (unsigned long)hr);
    }
    wv_call0(h, Release);
}

static HRESULT STDMETHODCALLTYPE wv_on_env(WvHandler *h, HRESULT hr, ICoreWebView2Environment *env) {
    WvEnv *e = h->data;
    wv_log("environment ready -> 0x%08lx", (unsigned long)hr);
    if (wv_closing) {
        return S_OK;
    }
    size_t waiting = e->waiting_len;
    e->waiting_len = 0;
    if (FAILED(hr) || !env) {
        e->state = WV_ENV_FAILED;
        fprintf(stderr, "gui: WebView2 did not start (error 0x%08lx)\n", (unsigned long)hr);
        return S_OK;
    }
    wv_call0(env, AddRef);
    e->env = env;
    e->state = WV_ENV_READY;
    for (size_t i = 0; i < waiting; i++) {
        Browser *b = wv_browser(e->waiting[i]);
        if (b) {
            wv_request_controller(b);
        }
    }
    return S_OK;
}

WV_HANDLER_VTBL(wv_env_vtbl, wv_on_env);

static bool wv_env_start(WvEnv *e) {
    wchar_t *folder = wv_user_data(e);
    WvOptions *options = calloc(1, sizeof(*options));
    WvHandler *handler = wv_handler_new(&wv_env_vtbl, &wv_iid_env_done, 0, e);
    if (!folder || !options || !handler) {
        free(folder);
        free(options);
        if (handler) {
            wv_call0(handler, Release);
        }
        e->state = WV_ENV_FAILED;
        return false;
    }
    options->lpVtbl = &wv_options_vtbl;
    options->refs = 1;

    // The runtime may call the handler before this returns, so the state is set first and only a
    // failure overwrites it afterwards.
    e->state = WV_ENV_CREATING;
    HRESULT hr = wv_create_env ? wv_create_env(NULL, folder, options, handler)
                               : wv_create_env_internal(TRUE, 0, folder, options, handler);
    wv_log("create environment -> 0x%08lx", (unsigned long)hr);
    wv_call0(options, Release);
    wv_call0(handler, Release);
    free(folder);
    if (FAILED(hr)) {
        fprintf(stderr, "gui: WebView2 did not start (error 0x%08lx)\n", (unsigned long)hr);
        e->state = WV_ENV_FAILED;
        return false;
    }
    return true;
}

static void wv_free_browser(Browser *b) {
    free(b->url);
    free(b->html);
    free(b->bridge);
    free(b->user_agent);
    wv_free_list(b->scripts, b->scripts_len);
    wv_free_list(b->allow, b->allow_len);
    free(b);
}

Browser *browser_create(const WebView *spec, void *parent) {
    if (!wv_runtime()) {
        return NULL;
    }
    wv_closing = false;
    Browser *b = calloc(1, sizeof(*b));
    if (!b) {
        return NULL;
    }
    b->id = spec->view_id;
    b->parent = (HWND)parent;
    b->url = wv_dup(spec->url);
    b->html = wv_dup(spec->html);
    b->bridge = wv_dup(spec->bridge);
    b->user_agent = wv_dup(spec->user_agent);
    b->dev_tools = spec->dev_tools;
    for (size_t i = 0; i < spec->scripts_len; i++) {
        wv_push(&b->scripts, &b->scripts_len, spec->scripts[i]);
    }
    for (size_t i = 0; i < spec->allow_len; i++) {
        wv_push(&b->allow, &b->allow_len, spec->allow[i]);
    }

    b->env = wv_env_for(spec->profile, spec->private_mode);
    wv_creating = b;
    if (b->env && b->env->state == WV_ENV_IDLE) {
        wv_env_start(b->env);
    }
    bool started = b->env && b->env->state != WV_ENV_FAILED && b->env->state != WV_ENV_IDLE;
    if (started && b->env->state == WV_ENV_READY) {
        wv_request_controller(b);
    } else if (started) {
        wv_env_wait(b->env, b->id);
    }
    wv_creating = NULL;
    if (!started) {
        wv_free_browser(b);
        return NULL;
    }
    return b;
}

void browser_destroy(Browser *b) {
    if (b->controller) {
        wv_call0(b->controller, Close);
        wv_call0(b->controller, Release);
    }
    if (b->view) {
        wv_call0(b->view, Release);
    }
    wv_free_browser(b);
}

void browser_place(Browser *b, int x, int y, int width, int height) {
    b->x = x;
    b->y = y;
    b->width = width;
    b->height = height;
    wv_apply_place(b);
}

void browser_parent_moved(Browser *b) {
    if (b->controller) {
        wv_call0(b->controller, NotifyParentWindowPositionChanged);
    }
}

// Commands that need the page wait for it: they only record what the browser should do once created.
void browser_command(Browser *b, int32_t op, const char *arg) {
    switch (op) {
    case WEB_LOAD_URL:
        wv_replace(&b->url, arg);
        free(b->html);
        b->html = NULL;
        if (b->view) {
            wv_navigate(b);
        }
        break;
    case WEB_LOAD_HTML:
        wv_replace(&b->html, arg);
        free(b->url);
        b->url = NULL;
        if (b->view) {
            wv_navigate(b);
        }
        break;
    case WEB_RELOAD:
        if (b->view) {
            wv_call0(b->view, Reload);
        }
        break;
    case WEB_BACK:
        if (b->view) {
            wv_call0(b->view, GoBack);
        }
        break;
    case WEB_FORWARD:
        if (b->view) {
            wv_call0(b->view, GoForward);
        }
        break;
    case WEB_EVAL:
        if (b->view) {
            wv_eval(b, arg);
        }
        break;
    case WEB_ADD_SCRIPT:
        if (arg[0] && !wv_has_script(b, arg) && wv_push(&b->scripts, &b->scripts_len, arg) && b->view) {
            wv_add_script(b, arg);
        }
        break;
    case WEB_BRIDGE:
        if (arg[0] && !b->bridge) {
            b->bridge = wv_dup(arg);
            if (b->bridge && b->view) {
                wv_add_script(b, arg);
                wv_eval(b, arg); // the page already loaded gets window.gui too
            }
        }
        break;
    }
}

// Everything is gone when the window is: releases the environments and COM, so a later Start
// begins from scratch. The WvEnv records stay, as a completion may still point at one.
void browser_backend_shutdown(void) {
    wv_closing = true;
    for (size_t i = 0; i < wv_envs_len; i++) {
        WvEnv *e = wv_envs[i];
        if (e->env) {
            wv_call0(e->env, Release);
        }
        e->env = NULL;
        e->state = WV_ENV_IDLE;
        e->waiting_len = 0;
    }
    if (wv_com_started && wv_co_uninitialize) {
        wv_co_uninitialize();
    }
    wv_com_started = false;
    wv_runtime_state = 0;
    wv_create_env = NULL;
    wv_create_env_internal = NULL;
}
