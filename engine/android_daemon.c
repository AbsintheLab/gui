#include <android/keycodes.h>
#include <android/log.h>
#include <android/looper.h>
#include <jni.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>
#include "engine/shared/engine.h"

// The engine's own warnings go to the app's log; Android throws stderr away.
#define fprintf(file, ...) __android_log_print(ANDROID_LOG_WARN, "gui", __VA_ARGS__)

#include "engine/shared/vulkan/vk.c"
#include "engine/shared/audio/audio.c"
#include "engine/shared/webview/webview.c"
#include "engine/android/jni.c"
#include "engine/android/ui.h"
#include "engine/android/webview.c"
#include "engine/android/async.c"
#include "engine/android/gamepad.c"
#include "engine/shared/ui/ui.c"
#include "engine/android/ui.c"
#include "engine/shared/ui/threads.c"

// Android runs the app: its activity (engine/android/java) loads the program as a library and calls
// the natives below on the UI thread. Go's main runs on a thread of its own, and waits in
// engine_start while the window is open.

static bool  window_open;   // engine_start waits for it to be false; under engine_lock
static bool  window_closed; // the activity is gone for good
static bool  window_active;
static float window_scale = 1;
static float window_width, window_height; // logical, like everything that is not in Java
static float window_insets[4];
static float window_keyboard;

static bool  layout_asked;
static bool  redraw_asked;
static bool  input_typing; // the change comes from the keyboard, which already knows about it
static bool  mouse_wanted;
static bool  mouse_locked;
static float mouse_x, mouse_y; // in the page, where the last event was

// The UI thread's queue: main_async runs work there from any thread, in order.

typedef struct {
    void (*fn)(void *);
    void *data;
} MainJob;

typedef struct {
    MainJob *jobs;
    size_t   len;
    size_t   cap;
} MainQueue;

static pthread_mutex_t main_lock = PTHREAD_MUTEX_INITIALIZER;
static MainQueue       main_queue;
static int             main_wake = -1;

static void main_async(void *data, void (*fn)(void *)) {
    pthread_mutex_lock(&main_lock);
    if (main_queue.len == main_queue.cap) {
        size_t cap = main_queue.cap ? main_queue.cap * 2 : 32;
        MainJob *grown = realloc(main_queue.jobs, cap * sizeof(*grown));
        if (!grown) {
            abort(); // somebody would wait for this work forever
        }
        main_queue.jobs = grown;
        main_queue.cap = cap;
    }
    main_queue.jobs[main_queue.len++] = (MainJob){ fn, data };
    bool wake = main_queue.len == 1;
    pthread_mutex_unlock(&main_lock);
    if (wake) {
        eventfd_write(main_wake, 1);
    }
}

static int on_main_wake(int fd, int events, void *data) {
    (void)events;
    (void)data;
    static MainQueue batch;
    eventfd_t n;
    eventfd_read(fd, &n);
    pthread_mutex_lock(&main_lock);
    MainQueue taken = main_queue;
    main_queue = (MainQueue){ batch.jobs, 0, batch.cap };
    pthread_mutex_unlock(&main_lock);
    for (size_t i = 0; i < taken.len; i++) {
        taken.jobs[i].fn(taken.jobs[i].data);
    }
    batch = taken;
    return 1;
}

// What the UI asks of the window (engine/shared/ui/ui.h)

static void host_layout(void) {
    if (!layout_asked) {
        layout_asked = true;
        (*env)->CallStaticVoidMethod(env, gui_class, java.layout);
        java_ok();
    }
}

static void host_redraw(Rect r) {
    (void)r; // the system only knows whole views
    if (!redraw_asked) {
        redraw_asked = true;
        (*env)->CallStaticVoidMethod(env, gui_class, java.redraw);
        java_ok();
    }
}

static void host_scroll_to(float y, bool animated) {
    (*env)->CallStaticVoidMethod(env, gui_class, java.scroll_to, (jint)lroundf(y * window_scale), (jboolean)animated);
    java_ok();
}

static void host_input_focus(bool focused) {
    (*env)->CallStaticVoidMethod(env, gui_class, java.keyboard, (jboolean)focused);
    java_ok();
}

static void host_input_sync(void) {
    if (input_typing) {
        return;
    }
    size_t len, caret;
    const char *value = ui_input_value(engine_ui, &len, &caret);
    jstring s = java_string(value, len);
    (*env)->CallStaticVoidMethod(env, gui_class, java.input, s, utf16_count(value, caret),
                                 (jboolean)ui_input_has_next(engine_ui));
    java_ok();
    (*env)->DeleteLocalRef(env, s);
}

static void host_blink(bool on) {
    (*env)->CallStaticVoidMethod(env, gui_class, java.blinking, (jboolean)on);
    java_ok();
}

static void host_animate(bool on) {
    (*env)->CallStaticVoidMethod(env, gui_class, java.animate, (jboolean)on);
    java_ok();
}

static void host_background(uint32_t color) {
    uint32_t c = over_white(color);
    (*env)->CallStaticVoidMethod(env, gui_class, java.background, (jint)(c >> 8 | c << 24));
    java_ok();
}

static void host_window_command(int32_t command) {
    (*env)->CallStaticVoidMethod(env, gui_class, java.window, (jint)command);
    java_ok();
}

// Locked, a mouse is held by the window and a finger moves like a mouse instead of tapping.
static void host_mouse_lock(bool lock) {
    if (lock == mouse_locked || (lock && !window_active)) {
        return;
    }
    mouse_locked = lock;
    if (lock && engine_ui) {
        ui_cancel_press(engine_ui);
        ui_mouse_leave(engine_ui);
    }
    (*env)->CallStaticVoidMethod(env, gui_class, java.lock, (jboolean)lock);
    java_ok();
    engine_mouse(GUI_MOUSE_LOCK, lock, 0);
}

static void host_backable(bool on) {
    static bool now;
    if (on != now) {
        now = on;
        (*env)->CallStaticVoidMethod(env, gui_class, java.backable, (jboolean)on);
        java_ok();
    }
}

// The window's life

static void window_ended(void) {
    pthread_mutex_lock(&engine_lock);
    engine_running = window_open = false;
    pthread_cond_broadcast(&engine_done);
    pthread_mutex_unlock(&engine_lock);
}

static void on_launch(void *data) {
    App *app = data;
    if (!window_closed) {
        engine_ui = ui_create(app, NULL, window_width, window_height, window_scale, engine_async_handler(),
                              engine_change_handler());
        if (!engine_ui) {
            fprintf(stderr, "gui: out of memory for the UI\n");
        }
    }
    if (!engine_ui) {
        window_ended();
        return;
    }
    ui_set_insets(engine_ui, window_insets[0], window_insets[1], window_insets[2], window_insets[3]);
    ui_set_keyboard(engine_ui, window_keyboard);
    ui_window_focus(engine_ui, window_active);
    engine_gamepad_focus(window_active);
    pads_again();
    app_async = async_scheduler_start(app->async_tasks, app->async_tasks_len, engine_async_handler());
    page_async = async_scheduler_start(app->page_tasks, app->page_tasks_len, engine_async_handler());
    jstring title = java_text(app->title);
    (*env)->CallStaticVoidMethod(env, gui_class, java.ready, title, (jboolean)app->fullscreen, (jint)app->fps);
    java_ok();
    (*env)->DeleteLocalRef(env, title);
}

void engine_start(App *app) {
    pthread_mutex_lock(&engine_lock);
    mouse_wanted = app->pointer_lock;
    engine_running = window_open = true; // what Go sends from now on is queued behind on_launch
    main_async(app, on_launch);
    while (window_open) {
        pthread_cond_wait(&engine_done, &engine_lock);
    }
    pthread_mutex_unlock(&engine_lock);
}

static void native_closed(JNIEnv *e, jclass c) {
    (void)e;
    (void)c;
    window_closed = true;
    pthread_mutex_lock(&engine_lock);
    engine_running = false;
    pthread_mutex_unlock(&engine_lock);
    if (!engine_ui) {
        return;
    }
    async_scheduler_stop(app_async);
    async_scheduler_stop(page_async);
    app_async = page_async = NULL;
    web_shutdown();
    ui_destroy(engine_ui);
    engine_ui = NULL;
    window_ended();
}

// The display's density or the system's text size changed.
static void native_font(JNIEnv *e, jclass c, jfloat scale) {
    (void)e;
    (void)c;
    window_scale = scale;
    if (engine_ui) {
        ui_set_font(engine_ui, scale);
    }
}

static void native_resize(JNIEnv *e, jclass c, jint width, jint height) {
    (void)e;
    (void)c;
    window_width = (float)width / window_scale;
    window_height = (float)height / window_scale;
    if (engine_ui) {
        ui_resize(engine_ui, window_width, window_height);
    }
}

static void native_insets(JNIEnv *e, jclass c, jint left, jint top, jint right, jint bottom, jint keyboard) {
    (void)e;
    (void)c;
    window_insets[0] = (float)left / window_scale;
    window_insets[1] = (float)top / window_scale;
    window_insets[2] = (float)right / window_scale;
    window_insets[3] = (float)bottom / window_scale;
    window_keyboard = (float)keyboard / window_scale;
    if (engine_ui) {
        ui_set_insets(engine_ui, window_insets[0], window_insets[1], window_insets[2], window_insets[3]);
        ui_set_keyboard(engine_ui, window_keyboard);
    }
}

// The window has the user's attention, or lost it to a dialog, the notifications or another app.
static void native_active(JNIEnv *e, jclass c, jboolean on) {
    (void)e;
    (void)c;
    window_active = on;
    if (!engine_ui) {
        return;
    }
    ui_window_focus(engine_ui, on);
    engine_gamepad_focus(on);
    if (!on) {
        engine_release_keys();
        host_mouse_lock(false);
    }
}

static void native_visible(JNIEnv *e, jclass c, jboolean on) {
    (void)e;
    (void)c;
    audio_suspend(!on);
}

static void native_back(JNIEnv *e, jclass c) {
    (void)e;
    (void)c;
    engine_back();
}

// Frames

static jint native_flush(JNIEnv *e, jclass c) {
    (void)e;
    (void)c;
    layout_asked = false;
    if (!engine_ui) {
        return (jint)lroundf(window_height * window_scale);
    }
    ui_flush(engine_ui);
    host_backable(engine_can_back());
    return (jint)lroundf(ui_page_height(engine_ui) * window_scale);
}

// Leaves in Gui.ops what to draw between top and bottom, and returns how much of it there is.
static jint native_paint(JNIEnv *e, jclass c, jint top, jint bottom) {
    (void)c;
    redraw_asked = false;
    ops_len = 0;
    if (!engine_ui) {
        return 0;
    }
    ui_paint(engine_ui, (Rect){ -FLT_MAX, (float)top / window_scale, FLT_MAX, (float)bottom / window_scale });
    jintArray out = (*e)->GetStaticObjectField(e, gui_class, java.ops);
    if ((size_t)(*e)->GetArrayLength(e, out) < ops_len) {
        out = (*e)->NewIntArray(e, (jsize)ops_cap);
        if (!out) {
            java_ok();
            return 0;
        }
        (*e)->SetStaticObjectField(e, gui_class, java.ops, out);
    }
    (*e)->SetIntArrayRegion(e, out, 0, (jsize)ops_len, ops);
    return (jint)ops_len;
}

static void native_blink(JNIEnv *e, jclass c) {
    (void)e;
    (void)c;
    if (engine_ui) {
        ui_blink(engine_ui);
    }
}

// A finger that scrolls counts as a wheel for Go.
static void native_scrolled(JNIEnv *e, jclass c, jint y, jboolean by_hand) {
    (void)e;
    (void)c;
    if (!engine_ui) {
        return;
    }
    float to = (float)y / window_scale;
    if (by_hand) {
        engine_mouse(GUI_MOUSE_SCROLL, 0, (to - engine_ui->scroll_y) / (engine_ui->line_height * 3));
    }
    ui_scrolled(engine_ui, to);
}

// Pointer

// The kinds of Gui.java.
enum { POINTER_DOWN, POINTER_UP, POINTER_MOVE, POINTER_HOVER, POINTER_LEAVE, POINTER_PRESS, POINTER_RELEASE,
       POINTER_CANCEL };

static const char *button_name(int button) {
    return button == 1 ? "mouseright" : button == 2 ? "mousemiddle" : "mouseleft";
}

static void native_pointer(JNIEnv *e, jclass c, jint kind, jfloat px, jfloat py, jint button) {
    (void)e;
    (void)c;
    if (!engine_ui) {
        return;
    }
    float x = px / window_scale, y = py / window_scale;
    float dx = x - mouse_x, dy = y - mouse_y;
    switch (kind) {
    case POINTER_DOWN:
        engine_key(button_name(button), true);
        if (mouse_wanted && !mouse_locked) {
            engine_mouse_motion(0, 0, x, y - engine_ui->scroll_y);
        }
        break;
    case POINTER_UP:
        engine_key(button_name(button), false);
        return;
    case POINTER_MOVE:
        if (mouse_locked) {
            engine_mouse(GUI_MOUSE_MOVE, dx, dy);
        } else if (mouse_wanted) {
            engine_mouse_motion(dx, dy, x, y - engine_ui->scroll_y);
        }
        break;
    case POINTER_HOVER:   ui_mouse_move(engine_ui, x, y); return;
    case POINTER_LEAVE:   ui_mouse_leave(engine_ui); return;
    case POINTER_PRESS:   ui_mouse_down(engine_ui, x, y); return;
    case POINTER_RELEASE: ui_mouse_up(engine_ui, x, y); return;
    case POINTER_CANCEL:  ui_cancel_press(engine_ui); return;
    }
    mouse_x = x;
    mouse_y = y;
}

// Movement of a captured mouse.
static void native_motion(JNIEnv *e, jclass c, jfloat dx, jfloat dy) {
    (void)e;
    (void)c;
    if (mouse_locked) {
        engine_mouse(GUI_MOUSE_MOVE, dx, dy);
    }
}

static void native_wheel(JNIEnv *e, jclass c, jfloat x, jfloat y) {
    (void)e;
    (void)c;
    engine_mouse(GUI_MOUSE_SCROLL, x, y);
}

// The system took the captured mouse back.
static void native_unlock(JNIEnv *e, jclass c) {
    (void)e;
    (void)c;
    host_mouse_lock(false);
}

static jboolean native_input_at(JNIEnv *e, jclass c, jfloat x, jfloat y) {
    (void)e;
    (void)c;
    return engine_ui && ui_input_at(engine_ui, x / window_scale, y / window_scale);
}

// The PointerIcon.TYPE_* for what is at x, y.
static jint native_cursor(JNIEnv *e, jclass c, jfloat x, jfloat y) {
    (void)e;
    (void)c;
    switch (engine_ui ? ui_cursor_at(engine_ui, x / window_scale, y / window_scale) : CURSOR_AUTO) {
    case CURSOR_POINTER:     return 1002;
    case CURSOR_TEXT:        return 1008;
    case CURSOR_MOVE:        return 1013;
    case CURSOR_NOT_ALLOWED: return 1012;
    case CURSOR_WAIT:
    case CURSOR_PROGRESS:    return 1004;
    case CURSOR_CROSSHAIR:   return 1007;
    case CURSOR_HELP:        return 1003;
    case CURSOR_EW_RESIZE:   return 1014;
    case CURSOR_NS_RESIZE:   return 1015;
    case CURSOR_NESW_RESIZE: return 1016;
    case CURSOR_NWSE_RESIZE: return 1017;
    case CURSOR_NONE:        return 0;
    default:                 return 1000;
    }
}

// Keys

static int ui_key_for(int code) {
    switch (code) {
    case AKEYCODE_TAB:          return UI_KEY_TAB;
    case AKEYCODE_DPAD_UP:      return UI_KEY_UP;
    case AKEYCODE_DPAD_DOWN:    return UI_KEY_DOWN;
    case AKEYCODE_DPAD_LEFT:    return UI_KEY_LEFT;
    case AKEYCODE_DPAD_RIGHT:   return UI_KEY_RIGHT;
    case AKEYCODE_MOVE_HOME:    return UI_KEY_HOME;
    case AKEYCODE_MOVE_END:     return UI_KEY_END;
    case AKEYCODE_DPAD_CENTER:
    case AKEYCODE_ENTER:
    case AKEYCODE_NUMPAD_ENTER: return UI_KEY_ENTER;
    case AKEYCODE_SPACE:        return UI_KEY_SPACE;
    case AKEYCODE_ESCAPE:       return UI_KEY_ESCAPE;
    case AKEYCODE_FORWARD_DEL:  return UI_KEY_DELETE;
    default:                    return -1;
    }
}

// Names the physical key: unicode is what it types without modifiers, so Shift+W and W are both "w".
static const char *key_name(int code, uint32_t unicode) {
    static char buf[8];
    if (code >= AKEYCODE_F1 && code <= AKEYCODE_F12) {
        snprintf(buf, sizeof(buf), "f%d", code - AKEYCODE_F1 + 1);
        return buf;
    }
    switch (code) {
    case AKEYCODE_SPACE:        return "space";
    case AKEYCODE_SHIFT_LEFT:
    case AKEYCODE_SHIFT_RIGHT:  return "shift";
    case AKEYCODE_CTRL_LEFT:
    case AKEYCODE_CTRL_RIGHT:   return "ctrl";
    case AKEYCODE_ALT_LEFT:
    case AKEYCODE_ALT_RIGHT:    return "alt";
    case AKEYCODE_META_LEFT:
    case AKEYCODE_META_RIGHT:   return "super";
    case AKEYCODE_DPAD_CENTER:
    case AKEYCODE_ENTER:
    case AKEYCODE_NUMPAD_ENTER: return "enter";
    case AKEYCODE_ESCAPE:       return "escape";
    case AKEYCODE_TAB:          return "tab";
    case AKEYCODE_DEL:          return "backspace";
    case AKEYCODE_FORWARD_DEL:  return "delete";
    case AKEYCODE_INSERT:       return "insert";
    case AKEYCODE_MOVE_HOME:    return "home";
    case AKEYCODE_MOVE_END:     return "end";
    case AKEYCODE_PAGE_UP:      return "pageup";
    case AKEYCODE_PAGE_DOWN:    return "pagedown";
    case AKEYCODE_DPAD_UP:      return "up";
    case AKEYCODE_DPAD_DOWN:    return "down";
    case AKEYCODE_DPAD_LEFT:    return "left";
    case AKEYCODE_DPAD_RIGHT:   return "right";
    case AKEYCODE_CAPS_LOCK:    return "capslock";
    case AKEYCODE_NUM_LOCK:     return "numlock";
    case AKEYCODE_SCROLL_LOCK:  return "scrolllock";
    case AKEYCODE_SYSRQ:        return "print";
    case AKEYCODE_BREAK:        return "pause";
    default:                    break;
    }
    uint32_t u = unicode & 0x7FFFFFFF; // a dead key has the top bit set
    if (u <= 0x20 || u == 0x7F) {
        return NULL;
    }
    if (u >= 'A' && u <= 'Z') {
        u += 'a' - 'A';
    }
    size_t n = 0;
    if (u < 0x80) {
        buf[n++] = (char)u;
    } else if (u < 0x800) {
        buf[n++] = (char)(0xC0 | u >> 6);
        buf[n++] = (char)(0x80 | (u & 0x3F));
    } else {
        buf[n++] = (char)(0xE0 | (u >> 12 & 0x0F));
        buf[n++] = (char)(0x80 | (u >> 6 & 0x3F));
        buf[n++] = (char)(0x80 | (u & 0x3F));
    }
    buf[n] = '\0';
    return buf;
}

// Enter, or the keyboard's Next or Done.
static void input_done(void) {
    if (ui_input_has_next(engine_ui)) {
        ui_input_next(engine_ui);
    } else {
        ui_blur(engine_ui);
    }
}

// The flags of Gui.java.
enum { KEY_SHIFT = 1, KEY_REMOTE = 2, KEY_REPEAT = 4 };

// Returns false for a key the focused input types, which Java's text system handles.
static jboolean native_key(JNIEnv *e, jclass c, jint code, jint unicode, jint flags, jboolean down) {
    (void)e;
    (void)c;
    if (!engine_ui) {
        return false;
    }
    const char *name = key_name(code, (uint32_t)unicode);
    if (!down) {
        engine_key(name, false);
        return name != NULL && !ui_input_focused(engine_ui);
    }
    int key = ui_key_for(code);
    if (key == UI_KEY_ESCAPE) {
        host_mouse_lock(false); // Escape always frees the mouse
    }
    if (key == UI_KEY_ENTER || key == UI_KEY_SPACE) {
        if (flags & KEY_REPEAT && engine_ui->nav >= 0) {
            return true; // held down is still one click
        }
    }
    bool arrow = key == UI_KEY_UP || key == UI_KEY_DOWN || key == UI_KEY_LEFT || key == UI_KEY_RIGHT;
    if (flags & KEY_REMOTE && (arrow || key == UI_KEY_ENTER) && ui_nav_start(engine_ui)) {
        return true;
    }
    if (key >= 0 && ui_key(engine_ui, key, flags & KEY_SHIFT)) {
        return true;
    }
    if (ui_input_focused(engine_ui)) {
        if (key == UI_KEY_ENTER) {
            input_done();
        } else if (key == UI_KEY_ESCAPE) {
            ui_blur(engine_ui);
        } else {
            return false;
        }
        return true;
    }
    engine_key(name, true);
    return name != NULL;
}

// The focused input

static void native_edited(JNIEnv *e, jclass c, jstring text, jint caret) {
    (void)c;
    if (!engine_ui || !ui_input_focused(engine_ui)) {
        return;
    }
    size_t len, at = (size_t)caret;
    char *utf8 = utf8_from(e, text, &len, &at);
    if (!utf8) {
        return;
    }
    size_t old_len, old_caret;
    const char *old = ui_input_value(engine_ui, &old_len, &old_caret);
    input_typing = true;
    if (old_len != len || memcmp(old, utf8, len) != 0) {
        ui_input_replace(engine_ui, 0, old_len, utf8, len);
    }
    ui_input_set_caret(engine_ui, at);
    input_typing = false;

    const char *now = ui_input_value(engine_ui, &old_len, &old_caret);
    if (old_len != len || memcmp(now, utf8, len) != 0) {
        host_input_sync(); // it dropped something, such as a line break
    }
    free(utf8);
}

static void native_done(JNIEnv *e, jclass c) {
    (void)e;
    (void)c;
    if (engine_ui && ui_input_focused(engine_ui)) {
        input_done();
    }
}

// Something else in the window, a browser, took the keyboard.
static void native_blurred(JNIEnv *e, jclass c) {
    (void)e;
    (void)c;
    if (engine_ui) {
        ui_blur(engine_ui);
    }
}

static void native_pad_button(JNIEnv *e, jclass c, jint device, jint code, jboolean down) {
    (void)e;
    (void)c;
    pad_key(device, code, down);
}

static void native_pad_axes(JNIEnv *e, jclass c, jint device, jfloatArray axes) {
    (void)c;
    float a[8];
    (*e)->GetFloatArrayRegion(e, axes, 0, 8, a);
    pad_axes(device, a);
}

static void native_pad_gone(JNIEnv *e, jclass c, jint device) {
    (void)e;
    (void)c;
    pad_gone(device);
}

// Browsers

static void native_web_event(JNIEnv *e, jclass c, jlong id, jint kind, jstring data) {
    (void)c;
    char *utf8 = utf8_from(e, data, NULL, NULL);
    if (utf8) {
        engine_web_event((uint64_t)id, kind, utf8);
        free(utf8);
    }
}

// Called from any thread.
static jboolean native_web_allowed(JNIEnv *e, jclass c, jobjectArray allow, jstring url) {
    (void)c;
    jsize len = (*e)->GetArrayLength(e, allow);
    if (len == 0) {
        return true;
    }
    char **list = calloc((size_t)len, sizeof(*list));
    char *address = utf8_from(e, url, NULL, NULL);
    bool ok = false;
    if (list && address) {
        for (jsize i = 0; i < len; i++) {
            jstring s = (*e)->GetObjectArrayElement(e, allow, i);
            list[i] = utf8_from(e, s, NULL, NULL);
            (*e)->DeleteLocalRef(e, s);
        }
        ok = web_allowed((const char *const *)list, (size_t)len, address);
        for (jsize i = 0; i < len; i++) {
            free(list[i]);
        }
    }
    free(list);
    free(address);
    return ok;
}

// The program

typedef struct {
    const char *apk;
    const char *files;
    const char *cache;
    const char *zone;
    int         terminal;
} AndroidStart;

static AndroidStart    app_start;
static bool            app_started;
static pthread_mutex_t app_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  app_ready = PTHREAD_COND_INITIALIZER;

extern void guiMain(void); // android.go

// Where the app lives; waits for the activity to say, since Go starts as soon as it is loaded.
AndroidStart engine_android_start(void) {
    pthread_mutex_lock(&app_lock);
    while (!app_started) {
        pthread_cond_wait(&app_ready, &app_lock);
    }
    pthread_mutex_unlock(&app_lock);
    return app_start;
}

void engine_log(const char *line) {
    __android_log_write(ANDROID_LOG_INFO, "gui", line);
}

static void on_main_end(void *data) {
    (void)data;
    if (window_closed) {
        (*env)->CallStaticVoidMethod(env, gui_class, java.over);
    }
    _exit(0); // at once: the system must not open the app again in this process
}

// Go's main returned.
void engine_android_end(void) {
    main_async(NULL, on_main_end);
}

static void *program_main(void *arg) {
    (void)arg;
    guiMain();
    return NULL;
}

static void native_start(JNIEnv *e, jclass c, jstring apk, jstring files, jstring cache, jstring zone,
                         jint terminal) {
    (void)c;
    pthread_mutex_lock(&app_lock);
    app_start = (AndroidStart){ utf8_from(e, apk, NULL, NULL), utf8_from(e, files, NULL, NULL),
                                utf8_from(e, cache, NULL, NULL), utf8_from(e, zone, NULL, NULL), terminal };
    app_started = true;
    pthread_cond_broadcast(&app_ready);
    pthread_mutex_unlock(&app_lock);
    pthread_t program;
    pthread_create(&program, NULL, program_main, NULL);
    pthread_detach(program);
}

static const JNINativeMethod natives[] = {
    { "start", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;I)V", native_start },
    { "font", "(F)V", native_font },
    { "resize", "(II)V", native_resize },
    { "insets", "(IIIII)V", native_insets },
    { "flush", "()I", native_flush },
    { "paint", "(II)I", native_paint },
    { "scrolled", "(IZ)V", native_scrolled },
    { "active", "(Z)V", native_active },
    { "visible", "(Z)V", native_visible },
    { "closed", "()V", native_closed },
    { "back", "()V", native_back },
    { "blink", "()V", native_blink },
    { "pointer", "(IFFI)V", native_pointer },
    { "motion", "(FF)V", native_motion },
    { "wheel", "(FF)V", native_wheel },
    { "unlock", "()V", native_unlock },
    { "inputAt", "(FF)Z", native_input_at },
    { "cursor", "(FF)I", native_cursor },
    { "key", "(IIIZ)Z", native_key },
    { "edited", "(Ljava/lang/String;I)V", native_edited },
    { "done", "()V", native_done },
    { "blurred", "()V", native_blurred },
    { "padButton", "(IIZ)V", native_pad_button },
    { "padAxes", "(I[F)V", native_pad_axes },
    { "padGone", "(I)V", native_pad_gone },
    { "webEvent", "(JILjava/lang/String;)V", native_web_event },
    { "webAllowed", "([Ljava/lang/String;Ljava/lang/String;)Z", native_web_allowed },
};

static jclass find_class(const char *name) {
    jclass local = (*env)->FindClass(env, name);
    return local ? (*env)->NewGlobalRef(env, local) : NULL;
}

// Called by System.loadLibrary, on the UI thread.
JNIEXPORT jint JNI_OnLoad(JavaVM *vm, void *reserved) {
    (void)reserved;
    if ((*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK) {
        return JNI_ERR;
    }
    gui_class = find_class("com/absinthelab/gui/Gui");
    text_class = find_class("com/absinthelab/gui/GuiText");
    web_class = find_class("com/absinthelab/gui/GuiWeb");
    string_class = find_class("java/lang/String");
    if (!gui_class || !text_class || !web_class || !string_class) {
        return JNI_ERR;
    }

#define METHOD(class, field, name, signature) \
    if (!(java.field = (*env)->GetStaticMethodID(env, class, name, signature))) return JNI_ERR
    METHOD(gui_class, ready, "ready", "(Ljava/lang/String;ZI)V");
    METHOD(gui_class, layout, "layout", "()V");
    METHOD(gui_class, redraw, "redraw", "()V");
    METHOD(gui_class, scroll_to, "scrollTo", "(IZ)V");
    METHOD(gui_class, background, "background", "(I)V");
    METHOD(gui_class, blinking, "blinking", "(Z)V");
    METHOD(gui_class, animate, "animate", "(Z)V");
    METHOD(gui_class, keyboard, "keyboard", "(Z)V");
    METHOD(gui_class, input, "input", "(Ljava/lang/String;IZ)V");
    METHOD(gui_class, lock, "lock", "(Z)V");
    METHOD(gui_class, backable, "backable", "(Z)V");
    METHOD(gui_class, window, "window", "(I)V");
    METHOD(gui_class, frame, "frame", "(III)Landroid/graphics/Bitmap;");
    METHOD(gui_class, over, "over", "()V");
    METHOD(text_class, metrics, "metrics", "()[I");
    METHOD(text_class, shape, "shape", "([C[I)V");
    METHOD(text_class, wrap, "wrap", "(II)J");
    METHOD(text_class, caret, "caret", "(II)F");
    METHOD(text_class, hit, "hit", "(IF)I");
    METHOD(text_class, step, "step", "(IIZ)I");
    METHOD(web_class, web_create, "create",
           "(JLjava/lang/String;Ljava/lang/String;[Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;"
           "ZLjava/lang/String;Z[Ljava/lang/String;)Z");
    METHOD(web_class, web_destroy, "destroy", "(J)V");
    METHOD(web_class, web_place, "place", "(JIIII)V");
    METHOD(web_class, web_command, "command", "(JILjava/lang/String;)V");
#undef METHOD
    java.ops = (*env)->GetStaticFieldID(env, gui_class, "ops", "[I");
    if (!java.ops || (*env)->RegisterNatives(env, gui_class, natives, sizeof(natives) / sizeof(*natives)) != JNI_OK) {
        return JNI_ERR;
    }

    main_wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (main_wake < 0 ||
        ALooper_addFd(ALooper_prepare(0), main_wake, ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT, on_main_wake, NULL) != 1) {
        return JNI_ERR;
    }
    return JNI_VERSION_1_6;
}
