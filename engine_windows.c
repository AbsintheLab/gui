#ifdef _WIN32

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include "engine_internal.h"

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif
#ifndef WM_GETDPISCALEDSIZE
#define WM_GETDPISCALEDSIZE 0x02E4
#endif

#define BASE_DPI     96
#define WINDOW_CLASS L"GuiEngineWindow"
#define DPI_CONTEXT_PER_MONITOR_V2 ((HANDLE)(intptr_t)-4)

typedef BOOL (WINAPI *SetProcessDpiAwarenessContextFn)(HANDLE);
typedef UINT (WINAPI *GetDpiForWindowFn)(HWND);
typedef BOOL (WINAPI *AdjustWindowRectExForDpiFn)(RECT *, DWORD, BOOL, DWORD, UINT);

#define load_proc(module, name) (void (*)(void))GetProcAddress(module, name)

static GetDpiForWindowFn          get_dpi_for_window;
static AdjustWindowRectExForDpiFn adjust_window_rect_for_dpi;

typedef struct {
    float min_width;
    float min_height;
    float max_width;
    float max_height;
} Window;

static void dpi_init(void) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32) {
        return;
    }

    SetProcessDpiAwarenessContextFn set_awareness = (SetProcessDpiAwarenessContextFn)load_proc(user32, "SetProcessDpiAwarenessContext");
    if (set_awareness) {
        set_awareness(DPI_CONTEXT_PER_MONITOR_V2);
    } else {
        SetProcessDPIAware();
    }

    get_dpi_for_window =
        (GetDpiForWindowFn)load_proc(user32, "GetDpiForWindow");
    adjust_window_rect_for_dpi =
        (AdjustWindowRectExForDpiFn)load_proc(user32, "AdjustWindowRectExForDpi");
}

static UINT window_dpi(HWND hwnd) {
    UINT dpi = get_dpi_for_window ? get_dpi_for_window(hwnd) : 0;
    return dpi ? dpi : BASE_DPI;
}

static int to_px(float logical, UINT dpi) {
    return (int)(logical * (float)dpi / BASE_DPI + 0.5f);
}

// Tamanho externo da janela (bordas + barra de título) para uma área cliente.
static SIZE outer_size(HWND hwnd, int client_w, int client_h, UINT dpi) {
    RECT r = { 0, 0, client_w, client_h };
    DWORD style = (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE);
    DWORD ex_style = (DWORD)GetWindowLongPtrW(hwnd, GWL_EXSTYLE);

    if (adjust_window_rect_for_dpi) {
        adjust_window_rect_for_dpi(&r, style, FALSE, ex_style, dpi);
    } else {
        AdjustWindowRectEx(&r, style, FALSE, ex_style);
    }

    SIZE size = { r.right - r.left, r.bottom - r.top };
    return size;
}

static void apply_limits(HWND hwnd, const Window *w, MINMAXINFO *mmi) {
    UINT dpi = window_dpi(hwnd);

    if (w->min_width > 0 || w->min_height > 0) {
        SIZE min = outer_size(hwnd, to_px(w->min_width, dpi), to_px(w->min_height, dpi), dpi);
        if (w->min_width > 0 && min.cx > mmi->ptMinTrackSize.x) {
            mmi->ptMinTrackSize.x = min.cx;
        }
        if (w->min_height > 0 && min.cy > mmi->ptMinTrackSize.y) {
            mmi->ptMinTrackSize.y = min.cy;
        }
    }

    if (w->max_width > 0 || w->max_height > 0) {
        SIZE max = outer_size(hwnd, to_px(w->max_width, dpi), to_px(w->max_height, dpi), dpi);
        if (w->max_width > 0) {
            mmi->ptMaxTrackSize.x = max.cx > mmi->ptMinTrackSize.x ? max.cx : mmi->ptMinTrackSize.x;
        }
        if (w->max_height > 0) {
            mmi->ptMaxTrackSize.y = max.cy > mmi->ptMinTrackSize.y ? max.cy : mmi->ptMinTrackSize.y;
        }
    }
}

static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Window *w = (Window *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
    case WM_NCCREATE: {
        CREATESTRUCTW *cs = (CREATESTRUCTW *)lp;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        break;
    }

    case WM_GETMINMAXINFO:
        if (w) {
            apply_limits(hwnd, w, (MINMAXINFO *)lp);
            return 0;
        }
        break;

    case WM_GETDPISCALEDSIZE: {
        UINT new_dpi = (UINT)wp;
        UINT old_dpi = window_dpi(hwnd);
        RECT client;
        GetClientRect(hwnd, &client);
        *(SIZE *)lp = outer_size(hwnd,
                                 MulDiv(client.right, (int)new_dpi, (int)old_dpi),
                                 MulDiv(client.bottom, (int)new_dpi, (int)old_dpi),
                                 new_dpi);
        return TRUE;
    }

    case WM_DPICHANGED: {
        const RECT *r = (const RECT *)lp;
        SetWindowPos(hwnd, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcW(hwnd, msg, wp, lp);
}

static wchar_t *utf8_to_wide(const char *s) {
    if (!s) {
        return NULL;
    }
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) {
        return NULL;
    }
    wchar_t *w = malloc((size_t)n * sizeof(wchar_t));
    if (w) {
        MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    }
    return w;
}

static float clampf(float v, float min, float max) {
    if (min > 0 && v < min) {
        v = min;
    }
    if (max > 0 && v > max) {
        v = max;
    }
    return v;
}

static void place_window(HWND hwnd, float width, float height) {
    UINT dpi = window_dpi(hwnd);
    SIZE outer = outer_size(hwnd, to_px(width, dpi), to_px(height, dpi), dpi);

    MONITORINFO mi = { .cbSize = sizeof(mi) };
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
        SetWindowPos(hwnd, NULL, 0, 0, outer.cx, outer.cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }

    RECT work = mi.rcWork;
    int x = work.left + ((work.right - work.left) - outer.cx) / 2;
    int y = work.top + ((work.bottom - work.top) - outer.cy) / 2;
    if (x < work.left) {
        x = work.left;
    }
    if (y < work.top) {
        y = work.top;
    }
    SetWindowPos(hwnd, NULL, x, y, outer.cx, outer.cy, SWP_NOZORDER | SWP_NOACTIVATE);
}

static void report_error(const char *what) {
    fprintf(stderr, "gui: %s falhou (erro %lu)\n", what, GetLastError());
}

void windows_runner(App *app) {
    dpi_init();

    Window win = {
        .min_width  = app->min_width,
        .min_height = app->min_height,
        .max_width  = app->max_width,
        .max_height = app->max_height,
    };

    if (win.max_width > 0 && win.max_width < win.min_width) {
        win.max_width = win.min_width;
    }

    if (win.max_height > 0 && win.max_height < win.min_height) {
        win.max_height = win.min_height;
    }

    float width = clampf(app->width, win.min_width, win.max_width);
    float height = clampf(app->height, win.min_height, win.max_height);

    DWORD style = WS_OVERLAPPEDWINDOW;
    if (win.max_width > 0 || win.max_height > 0) {
        style &= ~WS_MAXIMIZEBOX;
    }

    if (win.min_width > 0 && win.min_width == win.max_width &&
        win.min_height > 0 && win.min_height == win.max_height) {
        style &= ~WS_THICKFRAME;
    }

    HINSTANCE instance = GetModuleHandleW(NULL);

    WNDCLASSEXW wc = {
        .cbSize        = sizeof(wc),
        .style         = CS_HREDRAW | CS_VREDRAW,
        .lpfnWndProc   = window_proc,
        .hInstance     = instance,
        .hIcon         = LoadIconW(NULL, IDI_APPLICATION),
        .hCursor       = LoadCursorW(NULL, IDC_ARROW),
        .hbrBackground = (HBRUSH)(COLOR_WINDOW + 1),
        .lpszClassName = WINDOW_CLASS,
    };
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        report_error("RegisterClassExW");
        return;
    }

    wchar_t *title = utf8_to_wide(app->title);
    HWND hwnd = CreateWindowExW(0, WINDOW_CLASS, title, style,
                                CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                                NULL, NULL, instance, &win);
    free(title);
    if (!hwnd) {
        report_error("CreateWindowExW");
        UnregisterClassW(WINDOW_CLASS, instance);
        return;
    }

    place_window(hwnd, width, height);
    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    AsyncScheduler *scheduler =
        async_scheduler_start(app->async_tasks, app->async_tasks_len, engine_async_handler());

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    async_scheduler_stop(scheduler);

    if (IsWindow(hwnd)) {
        DestroyWindow(hwnd);
        PeekMessageW(&msg, NULL, WM_QUIT, WM_QUIT, PM_REMOVE);
    }
    UnregisterClassW(WINDOW_CLASS, instance);
}

#endif