#include "engine/windows/platform.h"
#include <dwmapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "engine/shared/engine.h"

#include "engine/windows/utf8.c"
#include "engine/windows/async.c"
#include "engine/windows/gamepad.c"
#include "engine/shared/vulkan/vk.c"
#include "engine/shared/audio/audio.c"
#include "engine/shared/webview/webview.c"
#include "engine/shared/image.c"
#include "engine/windows/webview.c"
#include "engine/windows/ui.c"

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif
#ifndef WM_GETDPISCALEDSIZE
#define WM_GETDPISCALEDSIZE 0x02E4
#endif

#define WINDOW_CLASS L"GuiEngineWindow"
#define DPI_CONTEXT_PER_MONITOR_V2 ((HANDLE)(intptr_t)-4)
#define WM_GUI_SET_TEXT (WM_APP + 1)
#define WM_GUI_SET_ROOT (WM_APP + 2)
#define WM_GUI_INSTANCE (WM_APP + 3)
#define WM_GUI_VIEW     (WM_APP + 6)
#define WM_GUI_CAMERA   (WM_APP + 4)
#define WM_GUI_MOUSE    (WM_APP + 5)
#define WM_GUI_WEB      (WM_APP + 7)
#define WM_GUI_WINDOW   (WM_APP + 8)
#define RESIZE_BORDER   6.0f

typedef struct {
    uintptr_t id;
    size_t    len;
    wchar_t   text[];
} TextUpdate;

typedef struct {
    uint64_t id;
    int32_t  op;
    char     arg[];
} WebCommand;

typedef struct {
    Element         *children;
    size_t           len;
    const AsyncFunc *tasks;
    size_t           tasks_len;
    bool             keep; // same page: keep its tasks, scroll and focus
} RootUpdate;

typedef struct {
    uint64_t    id;
    SceneCamera camera;
} CameraUpdate;

typedef struct {
    uint64_t id;
    int32_t  op;
    float    position[3];
    int32_t  animation;
} InstanceUpdate;

typedef struct {
    uint64_t     view_id;
    const Scene *scene;
} ViewApply;

static HWND volatile engine_window;

// Pointer lock state; UI thread only.
static bool mouse_locked;
static bool mouse_wanted;
static bool mouse_have_last;
static int  mouse_last_x;
static int  mouse_last_y;

static void mouse_clip(HWND hwnd) {
    RECT r;
    GetClientRect(hwnd, &r);
    MapWindowPoints(hwnd, NULL, (POINT *)&r, 2);
    ClipCursor(&r);
}

// Locking clips and hides the cursor; movement then comes from raw input,
// which keeps reporting when the cursor is pinned against the clip edge.
static void mouse_set_lock(HWND hwnd, bool lock) {
    if (lock == mouse_locked || (lock && GetFocus() != hwnd)) {
        return;
    }
    RAWINPUTDEVICE rid = { 0x01, 0x02, lock ? 0 : RIDEV_REMOVE, lock ? hwnd : NULL }; // generic mouse
    RegisterRawInputDevices(&rid, 1, sizeof(rid));
    if (lock) {
        mouse_clip(hwnd);
        ShowCursor(FALSE);
    } else {
        ClipCursor(NULL);
        ShowCursor(TRUE);
    }
    mouse_locked = lock;
    mouse_have_last = false;
    engine_mouse(GUI_MOUSE_LOCK, lock, 0);
}

typedef BOOL (WINAPI *SetProcessDpiAwarenessContextFn)(HANDLE);
typedef UINT (WINAPI *GetDpiForWindowFn)(HWND);
typedef BOOL (WINAPI *AdjustWindowRectExForDpiFn)(RECT *, DWORD, BOOL, DWORD, UINT);

static GetDpiForWindowFn          get_dpi_for_window;
static AdjustWindowRectExForDpiFn adjust_window_rect_for_dpi;

typedef struct {
    float min_width;
    float min_height;
    float max_width;
    float max_height;
    Ui   *ui;
    AsyncScheduler *page_async; // the shown page's tasks; UI thread only
    bool  page_set;             // a WM_GUI_SET_ROOT already started them
    bool  frameless;
    bool  transparent;
    bool  fullscreen;
    DWORD           restore_style;
    WINDOWPLACEMENT restore_place;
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

static SIZE outer_size(HWND hwnd, int client_w, int client_h, UINT dpi) {
    RECT r = { 0, 0, client_w, client_h };
    DWORD style = (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE);
    DWORD ex_style = (DWORD)GetWindowLongPtrW(hwnd, GWL_EXSTYLE);

    const Window *w = (const Window *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (w && w->frameless) {
        SIZE client = { client_w, client_h };
        return client;
    }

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

static bool monitor_of(HWND hwnd, MONITORINFO *mi) {
    mi->cbSize = sizeof(*mi);
    return GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), mi);
}

static void fit_monitor(HWND hwnd) {
    MONITORINFO mi;
    if (monitor_of(hwnd, &mi)) {
        RECT r = mi.rcMonitor;
        SetWindowPos(hwnd, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
}

static void set_fullscreen(HWND hwnd, Window *w, bool on) {
    if (on == w->fullscreen) {
        return;
    }
    if (on) {
        w->restore_style = (DWORD)GetWindowLongPtrW(hwnd, GWL_STYLE);
        w->restore_place.length = sizeof(w->restore_place);
        GetWindowPlacement(hwnd, &w->restore_place);
        w->fullscreen = true;
        SetWindowLongPtrW(hwnd, GWL_STYLE, w->restore_style & ~(DWORD)(WS_OVERLAPPEDWINDOW | WS_MAXIMIZE));
        fit_monitor(hwnd);
    } else {
        w->fullscreen = false;
        SetWindowLongPtrW(hwnd, GWL_STYLE, w->restore_style | (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_VISIBLE));
        SetWindowPlacement(hwnd, &w->restore_place);
        SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
    }
}

static void window_command(HWND hwnd, Window *w, int32_t command) {
    switch (command) {
    case GUI_WINDOW_CLOSE:
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
        break;
    case GUI_WINDOW_MINIMIZE:
        ShowWindow(hwnd, SW_MINIMIZE);
        break;
    case GUI_WINDOW_MAXIMIZE:
        if (!w->fullscreen && (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_MAXIMIZEBOX)) {
            ShowWindow(hwnd, IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
        }
        break;
    case GUI_WINDOW_FULLSCREEN:
    case GUI_WINDOW_RESTORE:
        set_fullscreen(hwnd, w, command == GUI_WINDOW_FULLSCREEN);
        break;
    }
}

// Without a system frame the window itself has to say where its resizing edges are.
static LRESULT resize_edge(HWND hwnd, const Window *w, LPARAM lp) {
    if (!w->frameless || w->fullscreen || IsZoomed(hwnd) ||
        !(GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_THICKFRAME)) {
        return HTCLIENT;
    }
    RECT r;
    GetWindowRect(hwnd, &r);
    int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
    int border = to_px(RESIZE_BORDER, window_dpi(hwnd));
    bool left = x < r.left + border, right = x >= r.right - border;
    bool top = y < r.top + border, bottom = y >= r.bottom - border;
    if (top) {
        return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
    }
    if (bottom) {
        return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
    }
    return left ? HTLEFT : right ? HTRIGHT : HTCLIENT;
}

// DWM honors the alpha of what the window draws when blur-behind is on for an empty region.
static void enable_transparency(HWND hwnd) {
    HMODULE dll = LoadLibraryExW(L"dwmapi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) {
        return;
    }
    typedef HRESULT (WINAPI *BlurBehindFn)(HWND, const DWM_BLURBEHIND *);
    BlurBehindFn blur_behind = (BlurBehindFn)load_proc(dll, "DwmEnableBlurBehindWindow");
    HRGN region = CreateRectRgn(0, 0, -1, -1);
    if (blur_behind && region) {
        DWM_BLURBEHIND bb = { .dwFlags = DWM_BB_ENABLE | DWM_BB_BLURREGION, .fEnable = TRUE, .hRgnBlur = region };
        blur_behind(hwnd, &bb);
    }
    if (region) {
        DeleteObject(region);
    }
    FreeLibrary(dll);
}

// Names a virtual key without modifiers, so Shift+W is still "w".
static const char *key_name(WPARAM vk, char buf[8]) {
    switch (vk) {
    case VK_SPACE:   return "space";
    case VK_SHIFT:   return "shift";
    case VK_CONTROL: return "ctrl";
    case VK_MENU:    return "alt";
    case VK_RETURN:  return "enter";
    case VK_ESCAPE:  return "escape";
    case VK_TAB:     return "tab";
    case VK_BACK:    return "backspace";
    case VK_UP:      return "up";
    case VK_DOWN:    return "down";
    case VK_LEFT:    return "left";
    case VK_RIGHT:   return "right";
    case VK_DELETE:  return "delete";
    case VK_INSERT:  return "insert";
    case VK_HOME:    return "home";
    case VK_END:     return "end";
    case VK_PRIOR:   return "pageup";
    case VK_NEXT:    return "pagedown";
    case VK_CAPITAL: return "capslock";
    case VK_NUMLOCK: return "numlock";
    case VK_SCROLL:  return "scrolllock";
    case VK_LWIN: case VK_RWIN: return "super";
    case VK_APPS:    return "menu";
    case VK_SNAPSHOT: return "print";
    case VK_PAUSE:   return "pause";
    }
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
        buf[0] = (char)(vk >= 'A' ? vk - 'A' + 'a' : vk);
        buf[1] = '\0';
        return buf;
    }
    if (vk >= VK_F1 && vk <= VK_F12) {
        snprintf(buf, 8, "f%d", (int)(vk - VK_F1 + 1));
        return buf;
    }
    // Punctuation and keypad: the character the key types on the current layout.
    wchar_t c = (wchar_t)(MapVirtualKeyW((UINT)vk, MAPVK_VK_TO_CHAR) & 0xFFFF);
    if (c <= 0x20 || c == 0x7F) {
        return NULL;
    }
    CharLowerBuffW(&c, 1);
    int len = WideCharToMultiByte(CP_UTF8, 0, &c, 1, buf, 7, NULL, NULL);
    buf[len] = '\0';
    return len > 0 ? buf : NULL;
}

// A sent message overtakes the posted ones, so whoever handles one runs the queue first to keep
// the order of the calls. Bounded by the queue's own limit, as other threads may keep posting.
static void run_posted(HWND hwnd) {
    MSG msg;
    for (int i = 0; i < 10000 && PeekMessageW(&msg, hwnd, WM_GUI_SET_TEXT, WM_GUI_WEB, PM_REMOVE); i++) {
        DispatchMessageW(&msg);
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
        if (w && !w->fullscreen) {
            apply_limits(hwnd, w, (MINMAXINFO *)lp);
            return 0;
        }
        break;

    case WM_NCCALCSIZE:
        // The whole window is client area. A maximized one hangs over the screen by the size
        // of the frame it no longer has, so it is brought back to the work area.
        if (w && w->frameless && wp) {
            MONITORINFO mi;
            if (!w->fullscreen && IsZoomed(hwnd) && monitor_of(hwnd, &mi)) {
                ((NCCALCSIZE_PARAMS *)lp)->rgrc[0] = mi.rcWork;
            }
            return 0;
        }
        break;

    case WM_NCHITTEST:
        if (w && w->frameless) {
            return resize_edge(hwnd, w, lp);
        }
        break;

    case WM_GUI_WINDOW:
        if (w) {
            window_command(hwnd, w, (int32_t)wp);
        }
        return 0;

    case WM_DISPLAYCHANGE:
        if (w && w->fullscreen) {
            fit_monitor(hwnd);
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
        if (w && w->ui) {
            ui_set_dpi(w->ui, HIWORD(wp));
        }
        if (w && w->fullscreen) {
            fit_monitor(hwnd);
            return 0;
        }
        SetWindowPos(hwnd, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }

    case WM_GUI_SET_TEXT: {
        TextUpdate *u = (TextUpdate *)lp;
        if (w && w->ui) {
            if (u->id >> 63) {
                ui_set_input(w->ui, (uintptr_t)(u->id & INT64_MAX), u->text, u->len);
            } else {
                ui_set_text(w->ui, u->id, u->text, u->len);
            }
        }
        free(u);
        return 0;
    }

    case WM_GUI_SET_ROOT: {
        const RootUpdate *u = (const RootUpdate *)lp;
        run_posted(hwnd);
        if (w && w->ui) {
            ui_set_root(w->ui, u->children, u->len, u->keep);
            if (!u->keep) {
                async_scheduler_stop(w->page_async);
                w->page_async = async_scheduler_start(u->tasks, u->tasks_len, engine_async_handler());
                w->page_set = true;
            }
            return 1;
        }
        return 0;
    }

    case WM_GUI_CAMERA: {
        CameraUpdate *u = (CameraUpdate *)lp;
        if (w && w->ui) {
            ui_set_camera(w->ui, u->id, &u->camera);
        }
        free(u);
        return 0;
    }

    case WM_GUI_MOUSE:
        mouse_set_lock(hwnd, wp != 0);
        return 0;

    case WM_INPUT: {
        RAWINPUT ri;
        UINT size = sizeof(ri);
        if (mouse_locked &&
            GetRawInputData((HRAWINPUT)lp, RID_INPUT, &ri, &size, sizeof(RAWINPUTHEADER)) != (UINT)-1 &&
            ri.header.dwType == RIM_TYPEMOUSE && !(ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) &&
            (ri.data.mouse.lLastX != 0 || ri.data.mouse.lLastY != 0)) {
            engine_mouse(GUI_MOUSE_MOVE, ri.data.mouse.lLastX, ri.data.mouse.lLastY);
        }
        break; // DefWindowProc releases the raw input buffer
    }

    case WM_GUI_INSTANCE: {
        InstanceUpdate *u = (InstanceUpdate *)lp;
        if (w && w->ui) {
            ui_instance(w->ui, u->id, u->op, u->position, u->animation);
        }
        free(u);
        return 0;
    }

    case WM_GUI_VIEW: {
        const ViewApply *u = (const ViewApply *)lp;
        run_posted(hwnd);
        return w && w->ui && ui_view_apply(w->ui, u->view_id, u->scene) ? 1 : 0;
    }

    case WM_GUI_WEB: {
        WebCommand *c = (WebCommand *)lp;
        web_command(c->id, c->op, c->arg);
        free(c);
        return 0;
    }

    // Activation, not keyboard focus: a browser child taking the keyboard keeps the pad working.
    case WM_ACTIVATE:
        engine_gamepad_focus(LOWORD(wp) != WA_INACTIVE);
        break;

    case WM_DESTROY:
        web_shutdown();
        mouse_set_lock(hwnd, false);
        InterlockedExchangePointer((void *volatile *)&engine_window, NULL);
        PostQuitMessage(0);
        return 0;
    }

    if (!w || !w->ui) {
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        ui_paint(w->ui);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_SIZE:
        ui_resize(w->ui, LOWORD(lp), HIWORD(lp));
        if (mouse_locked) {
            mouse_clip(hwnd);
        }
        return 0;

    case WM_MOVE:
        web_parent_moved();
        if (mouse_locked) {
            mouse_clip(hwnd);
        }
        break;

    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        // The system runs the move, so snapping works; it swallows the release, so the button is not reported.
        if (!mouse_locked && !w->fullscreen && ui_drag_at(w->ui, (short)LOWORD(lp), (short)HIWORD(lp))) {
            SetFocus(hwnd);
            if (msg == WM_LBUTTONDBLCLK) {
                window_command(hwnd, w, GUI_WINDOW_MAXIMIZE);
            } else {
                ReleaseCapture();
                SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            }
            return 0;
        }
        // A browser child may hold the keyboard focus; clicking the window takes it back.
        if (GetFocus() != hwnd) {
            SetFocus(hwnd);
        }
        engine_key("mouseleft", true);
        // While locked the cursor is hidden, so clicks are not aimed at elements.
        if (!mouse_locked) {
            ui_mouse_down(w->ui, (short)LOWORD(lp), (short)HIWORD(lp));
        }
        return 0;

    case WM_LBUTTONUP:
        engine_key("mouseleft", false);
        ui_mouse_up(w->ui, (short)LOWORD(lp), (short)HIWORD(lp));
        return 0;

    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
        engine_key("mouseright", msg == WM_RBUTTONDOWN);
        break;

    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
        engine_key("mousemiddle", msg == WM_MBUTTONDOWN);
        break;

    case WM_MOUSEMOVE: {
        if (mouse_locked) {
            return 0; // raw input reports locked movement
        }
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
        double scale = (double)BASE_DPI / window_dpi(hwnd);
        if (mouse_wanted) engine_mouse_motion(mouse_have_last ? x - mouse_last_x : 0, mouse_have_last ? y - mouse_last_y : 0, x * scale, y * scale);
        mouse_last_x = x;
        mouse_last_y = y;
        mouse_have_last = true;
        ui_mouse_move(w->ui, x, y);
        return 0;
    }

    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        double notches = (double)(short)HIWORD(wp) / WHEEL_DELTA;
        // A positive vertical delta is the wheel rolling away, which scrolls up.
        engine_mouse(GUI_MOUSE_SCROLL, msg == WM_MOUSEHWHEEL ? notches : 0, msg == WM_MOUSEWHEEL ? -notches : 0);
        if (msg == WM_MOUSEWHEEL) {
            ui_scroll(w->ui, -notches);
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        mouse_have_last = false;
        ui_mouse_leave(w->ui);
        return 0;

    case WM_CAPTURECHANGED:
        ui_cancel_press(w->ui);
        return 0;

    case WM_SYSCOMMAND:
        // Alt or F10 alone would open the window menu, which swallows the keys that follow.
        if ((wp & 0xFFF0) == SC_KEYMENU && lp == 0) {
            return 0;
        }
        break;

    case WM_CHAR:
        ui_char(w->ui, (wchar_t)wp);
        return 0;

    case WM_KEYDOWN:
        if (mouse_locked && wp == VK_ESCAPE) {
            mouse_set_lock(hwnd, false); // Escape always frees the mouse
        }
        if (ui_key_down(w->ui, (UINT)wp)) {
            return 0;
        }
        if (!ui_input_focused(w->ui)) {
            char buf[8];
            engine_key(key_name(wp, buf), true);
        }
        break;

    case WM_SYSKEYDOWN:
        if (!ui_input_focused(w->ui)) {
            char buf[8];
            engine_key(key_name(wp, buf), true);
        }
        break; // DefWindowProc still handles Alt+F4 and the menu keys

    case WM_KEYUP:
    case WM_SYSKEYUP: {
        // Always report releases, so a key held before focusing an input is not stuck.
        char buf[8];
        engine_key(key_name(wp, buf), false);
        break;
    }

    case WM_TIMER:
        ui_timer(w->ui, wp);
        return 0;

    case WM_SETFOCUS:
        ui_window_focus(w->ui, true);
        return 0;

    case WM_KILLFOCUS:
        ui_window_focus(w->ui, false);
        engine_release_keys();
        mouse_set_lock(hwnd, false);
        return 0;

    case WM_SETCURSOR:
        // A browser child asks its parent first; only the window's own area is the engine's to set.
        if ((HWND)wp == hwnd && LOWORD(lp) == HTCLIENT && ui_set_cursor(w->ui)) {
            return TRUE;
        }
        break;
    }

    return DefWindowProcW(hwnd, msg, wp, lp);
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

void engine_start(App *app) {
    dpi_init();
    mouse_locked = false;
    mouse_wanted = app->pointer_lock;
    mouse_have_last = false;

    Window win = {
        .min_width  = app->style.min_width,
        .min_height = app->style.min_height,
        .max_width  = app->style.max_width,
        .max_height = app->style.max_height,
        .frameless   = app->frameless,
        .transparent = app->transparent,
    };

    if (win.max_width > 0 && win.max_width < win.min_width) {
        win.max_width = win.min_width;
    }

    if (win.max_height > 0 && win.max_height < win.min_height) {
        win.max_height = win.min_height;
    }

    float width = clampf(app->style.width, win.min_width, win.max_width);
    float height = clampf(app->style.height, win.min_height, win.max_height);

    DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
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
        .style         = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS,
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

    win.ui = ui_create(hwnd, app, engine_async_handler(), engine_change_handler(), window_dpi(hwnd));
    if (!win.ui) {
        fprintf(stderr, "gui: Direct2D is unavailable, elements will not be drawn\n");
    }

    InterlockedExchangePointer((void *volatile *)&engine_window, hwnd);

    if (win.transparent) {
        enable_transparency(hwnd);
    }
    if (win.frameless) {
        // The frame is only recalculated on request, and WM_NCCREATE already measured it.
        SetWindowPos(hwnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    }
    place_window(hwnd, width, height);
    set_fullscreen(hwnd, &win, app->fullscreen);
    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    AsyncScheduler *scheduler =
        async_scheduler_start(app->async_tasks, app->async_tasks_len, engine_async_handler());
    if (!win.page_set) {
        win.page_async = async_scheduler_start(app->page_tasks, app->page_tasks_len, engine_async_handler());
    }
    gamepad_start();

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    async_scheduler_stop(scheduler);
    gamepad_stop();

    if (IsWindow(hwnd)) {
        DestroyWindow(hwnd);
        PeekMessageW(&msg, NULL, WM_QUIT, WM_QUIT, PM_REMOVE);
    }
    while (PeekMessageW(&msg, NULL, WM_GUI_SET_TEXT, WM_GUI_SET_TEXT, PM_REMOVE) ||
           PeekMessageW(&msg, NULL, WM_GUI_CAMERA, WM_GUI_CAMERA, PM_REMOVE) ||
           PeekMessageW(&msg, NULL, WM_GUI_INSTANCE, WM_GUI_INSTANCE, PM_REMOVE) ||
           PeekMessageW(&msg, NULL, WM_GUI_WEB, WM_GUI_WEB, PM_REMOVE)) {
        free((void *)msg.lParam);
    }
    async_scheduler_stop(win.page_async);
    ui_destroy(win.ui);
    UnregisterClassW(WINDOW_CLASS, instance);
}

void engine_set_text(uintptr_t id, const char *text, size_t len) {
    HWND hwnd = engine_window;
    if (!hwnd) {
        return;
    }
    int n = len > 0 ? MultiByteToWideChar(CP_UTF8, 0, text, (int)len, NULL, 0) : 0;
    if (n < 0) {
        n = 0;
    }
    TextUpdate *u = malloc(sizeof(*u) + (size_t)n * sizeof(wchar_t));
    if (!u) {
        return;
    }
    u->id = id;
    u->len = (size_t)n;
    if (n > 0) {
        MultiByteToWideChar(CP_UTF8, 0, text, (int)len, u->text, n);
    }
    if (!PostMessageW(hwnd, WM_GUI_SET_TEXT, 0, (LPARAM)u)) {
        free(u);
    }
}

void engine_set_texts(const char *records, size_t size) {
    size_t at = 0;
    while (at + 16 <= size) {
        uint64_t id, len;
        memcpy(&id, records + at, 8);
        memcpy(&len, records + at + 8, 8);
        at += 16;
        if (len > size - at) {
            break;
        }
        engine_set_text((uintptr_t)id, records + at, (size_t)len);
        at += (size_t)len;
    }
}

bool engine_set_root(Element *children, size_t len, const AsyncFunc *tasks, size_t tasks_len) {
    HWND hwnd = engine_window;
    if (!hwnd) {
        return false;
    }
    // SendMessage blocks until the UI thread has copied the elements; it fails once the window is gone.
    RootUpdate u = { children, len, tasks, tasks_len, false };
    return SendMessageW(hwnd, WM_GUI_SET_ROOT, 0, (LPARAM)&u) == 1;
}

bool engine_update_root(Element *children, size_t len) {
    HWND hwnd = engine_window;
    if (!hwnd) {
        return false;
    }
    RootUpdate u = { children, len, NULL, 0, true };
    return SendMessageW(hwnd, WM_GUI_SET_ROOT, 0, (LPARAM)&u) == 1;
}

void engine_instance(uint64_t id, int32_t op, const float *position, int32_t animation) {
    HWND hwnd = engine_window;
    if (!hwnd) {
        return;
    }
    InstanceUpdate *u = calloc(1, sizeof(*u));
    if (!u) {
        return;
    }
    u->id = id;
    u->op = op;
    if (position) {
        memcpy(u->position, position, sizeof(u->position));
    }
    u->animation = animation;
    if (!PostMessageW(hwnd, WM_GUI_INSTANCE, 0, (LPARAM)u)) {
        free(u);
    }
}

bool engine_view_apply(uint64_t view_id, const Scene *additions) {
    HWND hwnd = engine_window;
    if (!hwnd) {
        return false;
    }
    // SendMessage blocks until the UI thread has copied the additions; it fails once the window is gone.
    ViewApply u = { view_id, additions };
    return SendMessageW(hwnd, WM_GUI_VIEW, 0, (LPARAM)&u) == 1;
}

void engine_set_camera(uint64_t id, const SceneCamera *camera) {
    HWND hwnd = engine_window;
    if (!hwnd) {
        return;
    }
    CameraUpdate *u = malloc(sizeof(*u));
    if (!u) {
        return;
    }
    u->id = id;
    u->camera = *camera;
    if (!PostMessageW(hwnd, WM_GUI_CAMERA, 0, (LPARAM)u)) {
        free(u);
    }
}

void engine_window_command(int32_t command) {
    HWND hwnd = engine_window;
    if (hwnd) {
        PostMessageW(hwnd, WM_GUI_WINDOW, (WPARAM)command, 0);
    }
}

void engine_set_mouse_lock(bool lock) {
    HWND hwnd = engine_window;
    if (hwnd) {
        PostMessageW(hwnd, WM_GUI_MOUSE, lock ? 1 : 0, 0);
    }
}

// Posted, never sent: the UI thread may be waiting on Go (a click handler), so this must not wait on it.
void engine_web(uint64_t view_id, int32_t op, const char *arg, size_t arg_len) {
    HWND hwnd = engine_window;
    if (!hwnd) {
        return;
    }
    WebCommand *c = malloc(sizeof(*c) + arg_len + 1);
    if (!c) {
        return;
    }
    c->id = view_id;
    c->op = op;
    if (arg_len > 0) {
        memcpy(c->arg, arg, arg_len);
    }
    c->arg[arg_len] = '\0';
    if (!PostMessageW(hwnd, WM_GUI_WEB, 0, (LPARAM)c)) {
        free(c);
    }
}

bool engine_audio_load(uint64_t sound_id, const char *path, size_t path_len, bool stream, const char **error) {
    return audio_load(sound_id, path, path_len, stream, error);
}

void engine_audio(uint64_t sound_id, int32_t op, float value) {
    audio_command(sound_id, op, value);
}

bool engine_audio_playing(uint64_t sound_id) {
    return audio_is_playing(sound_id);
}
