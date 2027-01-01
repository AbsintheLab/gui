#include <gtk/gtk.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "engine/shared/engine.h"

#include "engine/shared/vulkan/vk.c"
#include "engine/shared/audio/audio.c"
#include "engine/shared/webview/webview.c"
#include "engine/shared/image.c"
#include "engine/linux/webview.c"
#include "engine/linux/async.c"
#include "engine/linux/gamepad.c"
#include "engine/linux/ui.c"

typedef struct {
    size_t size;
    char   records[];
} TextBatch;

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
    bool             done;
    bool             applied;
} RootUpdate;

// engine_running is read by other threads in engine_set_text/engine_set_root; engine_ui is main-thread only.
static pthread_mutex_t engine_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  engine_done = PTHREAD_COND_INITIALIZER;
static bool            engine_running;
static Ui             *engine_ui;
static AsyncScheduler *page_async; // the shown page's tasks; main thread only

// Pointer lock state; main thread only.
static GtkWidget *engine_area;
static bool       mouse_locked;
static bool       mouse_wanted;
static bool       mouse_have_last;
static double     mouse_last_x;
static double     mouse_last_y;

// Window state; main thread only.
#define RESIZE_BORDER 6
static GtkWindow   *engine_toplevel;
static bool         window_frameless;
static bool         window_fullscreen;
static GdkGeometry  window_geometry;
static GdkWindowHints window_hints;
static int          resize_hover = -1; // GdkWindowEdge under the pointer, -1 for none

// The window manager may refuse to grow past the size limits, so they are lifted for fullscreen.
static void set_fullscreen(bool on) {
    if (on == window_fullscreen) {
        return;
    }
    window_fullscreen = on;
    if (on) {
        gtk_window_set_geometry_hints(engine_toplevel, NULL, NULL, 0);
        gtk_window_fullscreen(engine_toplevel);
    } else {
        gtk_window_unfullscreen(engine_toplevel);
        if (window_hints) {
            gtk_window_set_geometry_hints(engine_toplevel, NULL, &window_geometry, window_hints);
        }
    }
}

static void toggle_maximize(void) {
    if (window_fullscreen || (window_hints & GDK_HINT_MAX_SIZE)) {
        return;
    }
    if (gtk_window_is_maximized(engine_toplevel)) {
        gtk_window_unmaximize(engine_toplevel);
    } else {
        gtk_window_maximize(engine_toplevel);
    }
}

static gboolean on_window_command(gpointer data) {
    if (!engine_ui || !engine_toplevel) {
        return G_SOURCE_REMOVE;
    }
    switch (GPOINTER_TO_INT(data)) {
    case GUI_WINDOW_CLOSE:      gtk_window_close(engine_toplevel); break;
    case GUI_WINDOW_MINIMIZE:   gtk_window_iconify(engine_toplevel); break;
    case GUI_WINDOW_MAXIMIZE:   toggle_maximize(); break;
    case GUI_WINDOW_FULLSCREEN: set_fullscreen(true); break;
    case GUI_WINDOW_RESTORE:    set_fullscreen(false); break;
    }
    return G_SOURCE_REMOVE;
}

// Without a system frame the window itself has to say where its resizing edges are.
static int resize_edge(GtkWidget *area, double x, double y) {
    if (!window_frameless || window_fullscreen || gtk_window_is_maximized(engine_toplevel) ||
        !gtk_window_get_resizable(engine_toplevel)) {
        return -1;
    }
    int width = gtk_widget_get_allocated_width(area), height = gtk_widget_get_allocated_height(area);
    bool left = x < RESIZE_BORDER, right = x >= width - RESIZE_BORDER;
    if (y < RESIZE_BORDER) {
        return left ? GDK_WINDOW_EDGE_NORTH_WEST : right ? GDK_WINDOW_EDGE_NORTH_EAST : GDK_WINDOW_EDGE_NORTH;
    }
    if (y >= height - RESIZE_BORDER) {
        return left ? GDK_WINDOW_EDGE_SOUTH_WEST : right ? GDK_WINDOW_EDGE_SOUTH_EAST : GDK_WINDOW_EDGE_SOUTH;
    }
    return left ? GDK_WINDOW_EDGE_WEST : right ? GDK_WINDOW_EDGE_EAST : -1;
}

static void resize_cursor(GtkWidget *area, Ui *ui, int edge) {
    if (edge == resize_hover) {
        return;
    }
    resize_hover = edge;
    GdkWindow *window = gtk_widget_get_window(area);
    if (edge < 0 || !window) {
        ui_restore_cursor(ui);
        return;
    }
    static const char *const names[] = {
        "nw-resize", "n-resize", "ne-resize", "w-resize", "e-resize", "sw-resize", "s-resize", "se-resize",
    };
    GdkCursor *cursor = gdk_cursor_new_from_name(gdk_window_get_display(window), names[edge]);
    gdk_window_set_cursor(window, cursor);
    if (cursor) {
        g_object_unref(cursor);
    }
}

static void mouse_center(GtkWidget *area, int *x, int *y) {
    *x = gtk_widget_get_allocated_width(area) / 2;
    *y = gtk_widget_get_allocated_height(area) / 2;
}

static void mouse_warp_center(GtkWidget *area) {
    GdkWindow *window = gtk_widget_get_window(area);
    if (!window) {
        return;
    }
    int cx, cy, rx, ry;
    mouse_center(area, &cx, &cy);
    gdk_window_get_root_coords(window, cx, cy, &rx, &ry);
    GdkDevice *pointer = gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(area)));
    gdk_device_warp(pointer, gtk_widget_get_screen(area), rx, ry);
}

// Locking grabs the pointer, hides it and warps it back to the center after every
// move, so movement is measured from the center and never stops at a screen edge.
static void mouse_set_lock(GtkWidget *area, Ui *ui, bool lock) {
    GdkWindow *window = gtk_widget_get_window(area);
    if (lock == mouse_locked || !window) {
        return;
    }
    GtkWidget *top = gtk_widget_get_toplevel(area);
    if (lock && !(GTK_IS_WINDOW(top) && gtk_window_is_active(GTK_WINDOW(top)))) {
        return;
    }
    GdkDisplay *display = gtk_widget_get_display(area);
    GdkSeat *seat = gdk_display_get_default_seat(display);
    if (lock) {
        GdkCursor *blank = gdk_cursor_new_from_name(display, "none");
        gdk_seat_grab(seat, window, GDK_SEAT_CAPABILITY_ALL_POINTING, TRUE, blank, NULL, NULL, NULL);
        gdk_window_set_cursor(window, blank);
        if (blank) {
            g_object_unref(blank);
        }
        mouse_locked = true;
        mouse_warp_center(area);
    } else {
        gdk_seat_ungrab(seat);
        mouse_locked = false;
        ui_restore_cursor(ui);
    }
    mouse_have_last = false;
    engine_mouse(GUI_MOUSE_LOCK, mouse_locked, 0);
}

static gboolean on_mouse_lock(gpointer data) {
    if (engine_ui && engine_area) {
        mouse_set_lock(engine_area, engine_ui, GPOINTER_TO_INT(data) != 0);
    }
    return G_SOURCE_REMOVE;
}

static gboolean on_set_texts(gpointer data) {
    TextBatch *b = data;
    if (engine_ui) {
        size_t at = 0;
        while (at + 16 <= b->size) {
            uint64_t id, len;
            memcpy(&id, b->records + at, 8);
            memcpy(&len, b->records + at + 8, 8);
            at += 16;
            if (len > b->size - at) {
                break;
            }
            if (id >> 63) {
                ui_set_input(engine_ui, (uintptr_t)(id & INT64_MAX), b->records + at, (size_t)len);
            } else {
                ui_set_text(engine_ui, id, b->records + at, (size_t)len);
            }
            at += (size_t)len;
        }
        gtk_widget_queue_draw(engine_ui->widget);
    }
    free(b);
    return G_SOURCE_REMOVE;
}

typedef struct {
    uint64_t id;
    int32_t  op;
    float    position[3];
    int32_t  animation;
} InstanceUpdate;

static gboolean on_instance(gpointer data) {
    InstanceUpdate *u = data;
    if (engine_ui) {
        ui_instance(engine_ui, u->id, u->op, u->position, u->animation);
    }
    free(u);
    return G_SOURCE_REMOVE;
}

typedef struct {
    uint64_t     view_id;
    const Scene *scene;
    bool         done;
    bool         applied;
} ViewApply;

static gboolean on_view_apply(gpointer data) {
    ViewApply *u = data;
    bool applied = engine_ui && ui_view_apply(engine_ui, u->view_id, u->scene);
    pthread_mutex_lock(&engine_lock);
    u->applied = applied;
    u->done = true;
    pthread_cond_broadcast(&engine_done);
    pthread_mutex_unlock(&engine_lock);
    return G_SOURCE_REMOVE;
}

typedef struct {
    uint64_t    id;
    SceneCamera camera;
} CameraUpdate;

static gboolean on_camera(gpointer data) {
    CameraUpdate *u = data;
    if (engine_ui) {
        ui_set_camera(engine_ui, u->id, &u->camera);
    }
    free(u);
    return G_SOURCE_REMOVE;
}

static gboolean on_web(gpointer data) {
    WebCommand *c = data;
    web_command(c->id, c->op, c->arg);
    free(c);
    return G_SOURCE_REMOVE;
}

static gboolean on_set_root(gpointer data) {
    RootUpdate *u = data;
    if (engine_ui) {
        ui_set_root(engine_ui, u->children, u->len, u->keep);
        if (!u->keep) {
            async_scheduler_stop(page_async);
            page_async = async_scheduler_start(u->tasks, u->tasks_len, engine_async_handler());
        }
    }
    pthread_mutex_lock(&engine_lock);
    u->applied = engine_ui != NULL;
    u->done = true;
    pthread_cond_broadcast(&engine_done);
    pthread_mutex_unlock(&engine_lock);
    return G_SOURCE_REMOVE;
}

static gboolean on_draw(GtkWidget *w, cairo_t *cr, gpointer data) {
    (void)w;
    ui_paint(data, cr);
    return TRUE;
}

static void on_size_allocate(GtkWidget *w, GdkRectangle *alloc, gpointer data) {
    (void)w;
    ui_resize(data, alloc->width, alloc->height);
}

static void on_realize(GtkWidget *w, gpointer data) {
    (void)w;
    ui_realize(data);
}

static const char *button_name(guint button) {
    switch (button) {
    case GDK_BUTTON_PRIMARY:   return "mouseleft";
    case GDK_BUTTON_MIDDLE:    return "mousemiddle";
    case GDK_BUTTON_SECONDARY: return "mouseright";
    }
    return NULL;
}

// The window manager runs moves and resizes and swallows the release, so these presses are not reported.
static bool window_press(GtkWidget *w, GdkEventButton *e, Ui *ui) {
    if (e->button != GDK_BUTTON_PRIMARY || mouse_locked || window_fullscreen) {
        return false;
    }
    int edge = resize_edge(w, e->x, e->y);
    bool drag = edge < 0 && ui_drag_at(ui, (float)e->x, (float)e->y);
    if (edge < 0 && !drag) {
        return false;
    }
    gtk_widget_grab_focus(w);
    if (e->type == GDK_2BUTTON_PRESS) {
        if (drag) {
            toggle_maximize();
        }
    } else if (e->type == GDK_BUTTON_PRESS) {
        if (drag) {
            gtk_window_begin_move_drag(engine_toplevel, (int)e->button, (int)e->x_root, (int)e->y_root, e->time);
        } else {
            gtk_window_begin_resize_drag(engine_toplevel, (GdkWindowEdge)edge, (int)e->button,
                                         (int)e->x_root, (int)e->y_root, e->time);
        }
    }
    return true;
}

static gboolean on_button_press(GtkWidget *w, GdkEventButton *e, gpointer data) {
    if (window_press(w, e, data)) {
        return TRUE;
    }
    if (e->type != GDK_BUTTON_PRESS) {
        return FALSE;
    }
    engine_key(button_name(e->button), true);
    // While locked the cursor is hidden at the center, so clicks are not aimed at elements.
    if (e->button != GDK_BUTTON_PRIMARY || mouse_locked) {
        return FALSE;
    }
    gtk_widget_grab_focus(w);
    ui_mouse_down(data, (float)e->x, (float)e->y);
    return TRUE;
}

static gboolean on_button_release(GtkWidget *w, GdkEventButton *e, gpointer data) {
    (void)w;
    engine_key(button_name(e->button), false);
    if (e->button != GDK_BUTTON_PRIMARY) {
        return FALSE;
    }
    ui_mouse_up(data, (float)e->x, (float)e->y);
    return TRUE;
}

static gboolean on_motion(GtkWidget *w, GdkEventMotion *e, gpointer data) {
    if (mouse_locked) {
        int cx, cy;
        mouse_center(w, &cx, &cy);
        double dx = e->x - cx, dy = e->y - cy;
        if (dx != 0 || dy != 0) {
            engine_mouse(GUI_MOUSE_MOVE, dx, dy);
            mouse_warp_center(w);
        }
        return TRUE;
    }
    if (mouse_wanted) engine_mouse_motion(mouse_have_last ? e->x - mouse_last_x : 0, mouse_have_last ? e->y - mouse_last_y : 0, e->x, e->y);
    mouse_last_x = e->x;
    mouse_last_y = e->y;
    mouse_have_last = true;
    int edge = resize_edge(w, e->x, e->y);
    if (edge < 0) {
        ui_mouse_move(data, (float)e->x, (float)e->y);
    }
    resize_cursor(w, data, edge);
    return TRUE;
}

static gboolean on_scroll(GtkWidget *w, GdkEventScroll *e, gpointer data) {
    (void)w;
    switch (e->direction) {
    case GDK_SCROLL_UP:    engine_mouse(GUI_MOUSE_SCROLL, 0, -1); ui_scroll(data, -1); break;
    case GDK_SCROLL_DOWN:  engine_mouse(GUI_MOUSE_SCROLL, 0, 1); ui_scroll(data, 1); break;
    case GDK_SCROLL_LEFT:  engine_mouse(GUI_MOUSE_SCROLL, -1, 0); break;
    case GDK_SCROLL_RIGHT: engine_mouse(GUI_MOUSE_SCROLL, 1, 0); break;
    case GDK_SCROLL_SMOOTH: {
        double dx = 0, dy = 0;
        if (gdk_event_get_scroll_deltas((GdkEvent *)e, &dx, &dy) && (dx != 0 || dy != 0)) {
            engine_mouse(GUI_MOUSE_SCROLL, dx, dy);
            ui_scroll(data, dy);
        }
        break;
    }
    default:               return FALSE;
    }
    return TRUE;
}

static gboolean on_leave(GtkWidget *w, GdkEventCrossing *e, gpointer data) {
    (void)w;
    (void)e;
    if (!mouse_locked) {
        mouse_have_last = false;
    }
    ui_mouse_leave(data);
    return FALSE;
}

static gboolean on_grab_broken(GtkWidget *w, GdkEvent *e, gpointer data) {
    (void)w;
    (void)e;
    ui_cancel_press(data);
    return FALSE;
}

// Names the physical key without modifiers, so Shift+W and W are both "w".
static const char *key_name(GtkWidget *w, GdkEventKey *e, char buf[8]) {
    guint keyval = e->keyval;
    gdk_keymap_translate_keyboard_state(gdk_keymap_get_for_display(gtk_widget_get_display(w)),
                                        e->hardware_keycode, 0, e->group, &keyval, NULL, NULL, NULL);
    if (keyval >= GDK_KEY_KP_Space && keyval <= GDK_KEY_KP_Equal) {
        keyval = e->keyval; // the keypad follows Num Lock
    }
    if (keyval >= GDK_KEY_F1 && keyval <= GDK_KEY_F12) {
        snprintf(buf, 8, "f%u", keyval - GDK_KEY_F1 + 1);
        return buf;
    }
    switch (keyval) {
    case GDK_KEY_space:                         return "space";
    case GDK_KEY_Shift_L: case GDK_KEY_Shift_R:     return "shift";
    case GDK_KEY_Control_L: case GDK_KEY_Control_R: return "ctrl";
    case GDK_KEY_Alt_L: case GDK_KEY_Alt_R:         return "alt";
    case GDK_KEY_Return: case GDK_KEY_KP_Enter:     return "enter";
    case GDK_KEY_Escape:                        return "escape";
    case GDK_KEY_Tab:                           return "tab";
    case GDK_KEY_BackSpace:                     return "backspace";
    case GDK_KEY_Up: case GDK_KEY_KP_Up:               return "up";
    case GDK_KEY_Down: case GDK_KEY_KP_Down:           return "down";
    case GDK_KEY_Left: case GDK_KEY_KP_Left:           return "left";
    case GDK_KEY_Right: case GDK_KEY_KP_Right:         return "right";
    case GDK_KEY_Delete: case GDK_KEY_KP_Delete:       return "delete";
    case GDK_KEY_Insert: case GDK_KEY_KP_Insert:       return "insert";
    case GDK_KEY_Home: case GDK_KEY_KP_Home:           return "home";
    case GDK_KEY_End: case GDK_KEY_KP_End:             return "end";
    case GDK_KEY_Page_Up: case GDK_KEY_KP_Page_Up:     return "pageup";
    case GDK_KEY_Page_Down: case GDK_KEY_KP_Page_Down: return "pagedown";
    case GDK_KEY_Caps_Lock:                         return "capslock";
    case GDK_KEY_Num_Lock:                          return "numlock";
    case GDK_KEY_Scroll_Lock:                       return "scrolllock";
    case GDK_KEY_Super_L: case GDK_KEY_Super_R:     return "super";
    case GDK_KEY_Menu:                              return "menu";
    case GDK_KEY_Print:                             return "print";
    case GDK_KEY_Pause:                             return "pause";
    case GDK_KEY_dead_acute:                        return "\u00b4";
    case GDK_KEY_dead_grave:                        return "`";
    case GDK_KEY_dead_tilde:                        return "~";
    case GDK_KEY_dead_circumflex:                   return "^";
    case GDK_KEY_dead_diaeresis:                    return "\u00a8";
    }
    gunichar c = g_unichar_tolower(gdk_keyval_to_unicode(keyval));
    if (c <= 0x20 || c == 0x7F) {
        return NULL;
    }
    buf[g_unichar_to_utf8(c, buf)] = '\0';
    return buf;
}

static gboolean on_key_press(GtkWidget *w, GdkEventKey *e, gpointer data) {
    if (mouse_locked && e->keyval == GDK_KEY_Escape) {
        mouse_set_lock(w, data, false); // Escape always frees the mouse
    }
    if (ui_key_press(data, e)) {
        return TRUE;
    }
    if (!ui_input_focused(data)) {
        char buf[8];
        engine_key(key_name(w, e, buf), true);
    }
    return FALSE;
}

static gboolean on_key_release(GtkWidget *w, GdkEventKey *e, gpointer data) {
    // Always report releases, so a key held before focusing an input is not stuck.
    char buf[8];
    engine_key(key_name(w, e, buf), false);
    return ui_key_release(data, e);
}

static gboolean on_focus_in(GtkWidget *w, GdkEventFocus *e, gpointer data) {
    (void)w;
    (void)e;
    ui_window_focus(data, true);
    return FALSE;
}

static gboolean on_focus_out(GtkWidget *w, GdkEventFocus *e, gpointer data) {
    (void)w;
    (void)e;
    ui_window_focus(data, false);
    engine_release_keys();
    mouse_set_lock(w, data, false);
    return FALSE;
}

// The window's activation, not the area's focus: a browser child taking the keyboard keeps the pad working.
static void on_active_changed(GObject *window, GParamSpec *spec, gpointer data) {
    (void)spec;
    (void)data;
    engine_gamepad_focus(gtk_window_is_active(GTK_WINDOW(window)));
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

static int to_px(float logical) {
    return (int)(logical + 0.5f);
}

static void apply_limits(GtkWindow *window, float min_w, float min_h, float max_w, float max_h) {
    GdkGeometry g = { 0 };
    GdkWindowHints hints = 0;
    if (min_w > 0 || min_h > 0) {
        g.min_width = to_px(min_w);
        g.min_height = to_px(min_h);
        hints |= GDK_HINT_MIN_SIZE;
    }
    if (max_w > 0 || max_h > 0) {
        g.max_width = max_w > 0 ? to_px(max_w) : G_MAXSHORT;
        g.max_height = max_h > 0 ? to_px(max_h) : G_MAXSHORT;
        hints |= GDK_HINT_MAX_SIZE;
    }
    window_geometry = g;
    window_hints = hints;
    if (hints) {
        gtk_window_set_geometry_hints(window, NULL, &g, hints);
    }
}

void engine_start(App *app) {
    // GTK 3 cannot lock the pointer on Wayland, so an app that may lock it runs through XWayland.
    if (app->pointer_lock && !getenv("GDK_BACKEND")) {
        gdk_set_allowed_backends("x11,*");
    }
    mouse_locked = false;
    mouse_wanted = app->pointer_lock;
    mouse_have_last = false;
    if (!gtk_init_check(NULL, NULL)) {
        fprintf(stderr, "gui: gtk_init failed (no display? check DISPLAY or WAYLAND_DISPLAY)\n");
        return;
    }

    float min_w = app->style.min_width;
    float min_h = app->style.min_height;
    float max_w = app->style.max_width;
    float max_h = app->style.max_height;
    if (max_w > 0 && max_w < min_w) {
        max_w = min_w;
    }
    if (max_h > 0 && max_h < min_h) {
        max_h = min_h;
    }

    GtkWidget *window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), app->title ? app->title : "");
    gtk_window_set_position(GTK_WINDOW(window), GTK_WIN_POS_CENTER);
    gtk_window_set_default_size(GTK_WINDOW(window),
                                to_px(clampf(app->style.width, min_w, max_w)),
                                to_px(clampf(app->style.height, min_h, max_h)));
    apply_limits(GTK_WINDOW(window), min_w, min_h, max_w, max_h);
    g_signal_connect(window, "destroy", G_CALLBACK(gtk_main_quit), NULL);
    g_signal_connect(window, "notify::is-active", G_CALLBACK(on_active_changed), NULL);

    if (app->frameless) {
        gtk_window_set_decorated(GTK_WINDOW(window), FALSE);
    }
    if (app->transparent) {
        GdkScreen *screen = gtk_widget_get_screen(window);
        GdkVisual *visual = gdk_screen_get_rgba_visual(screen);
        if (visual && gdk_screen_is_composited(screen)) {
            gtk_widget_set_visual(window, visual);
            gtk_widget_set_app_paintable(window, TRUE);
        } else {
            fprintf(stderr, "gui: this desktop has no compositing, so the window stays opaque\n");
        }
    }

    GtkWidget *area = gtk_drawing_area_new();
    gtk_widget_set_can_focus(area, TRUE);
    gtk_widget_add_events(area, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK | GDK_POINTER_MOTION_MASK |
                                GDK_LEAVE_NOTIFY_MASK | GDK_KEY_PRESS_MASK | GDK_KEY_RELEASE_MASK |
                                GDK_FOCUS_CHANGE_MASK | GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK);
    gtk_container_add(GTK_CONTAINER(window), area);

    // An opaque window keeps the theme background, so it must not clear it to the app color.
    App seen = *app;
    seen.transparent = gtk_widget_get_app_paintable(window);

    Ui *ui = ui_create(area, &seen, engine_async_handler(), engine_change_handler());
    if (ui) {
        g_signal_connect(area, "draw", G_CALLBACK(on_draw), ui);
        g_signal_connect(area, "size-allocate", G_CALLBACK(on_size_allocate), ui);
        g_signal_connect(area, "realize", G_CALLBACK(on_realize), ui);
        g_signal_connect(area, "button-press-event", G_CALLBACK(on_button_press), ui);
        g_signal_connect(area, "button-release-event", G_CALLBACK(on_button_release), ui);
        g_signal_connect(area, "motion-notify-event", G_CALLBACK(on_motion), ui);
        g_signal_connect(area, "scroll-event", G_CALLBACK(on_scroll), ui);
        g_signal_connect(area, "leave-notify-event", G_CALLBACK(on_leave), ui);
        g_signal_connect(area, "grab-broken-event", G_CALLBACK(on_grab_broken), ui);
        g_signal_connect(area, "key-press-event", G_CALLBACK(on_key_press), ui);
        g_signal_connect(area, "key-release-event", G_CALLBACK(on_key_release), ui);
        g_signal_connect(area, "focus-in-event", G_CALLBACK(on_focus_in), ui);
        g_signal_connect(area, "focus-out-event", G_CALLBACK(on_focus_out), ui);
    } else {
        fprintf(stderr, "gui: out of memory for the UI, elements will not be drawn\n");
    }

    engine_ui = ui;
    engine_area = area;
    engine_toplevel = GTK_WINDOW(window);
    window_frameless = app->frameless;
    window_fullscreen = false;
    resize_hover = -1;
    if (app->fullscreen) {
        set_fullscreen(true);
    }
    pthread_mutex_lock(&engine_lock);
    engine_running = ui != NULL;
    pthread_mutex_unlock(&engine_lock);

    gtk_widget_show_all(window);
    gtk_widget_grab_focus(area);

    AsyncScheduler *scheduler =
        async_scheduler_start(app->async_tasks, app->async_tasks_len, engine_async_handler());
    page_async = async_scheduler_start(app->page_tasks, app->page_tasks_len, engine_async_handler());
    gamepad_start();

    gtk_main();

    // GTK took the browsers down with the window; this releases what is left of them, before any
    // command still queued for one can reach it.
    web_shutdown();
    async_scheduler_stop(scheduler);
    gamepad_stop();

    pthread_mutex_lock(&engine_lock);
    engine_running = false;
    pthread_mutex_unlock(&engine_lock);

    // No new text updates can be queued now; run the queued ones so they free themselves.
    engine_ui = NULL;
    engine_area = NULL;
    engine_toplevel = NULL;
    ui_destroy(ui);
    while (g_main_context_pending(NULL)) {
        g_main_context_iteration(NULL, FALSE);
    }
    async_scheduler_stop(page_async);
    page_async = NULL;
}

void engine_set_texts(const char *records, size_t size) {
    TextBatch *b = malloc(sizeof(*b) + size);
    if (!b) {
        return;
    }
    b->size = size;
    memcpy(b->records, records, size);

    pthread_mutex_lock(&engine_lock);
    bool running = engine_running;
    if (running) {
        g_idle_add(on_set_texts, b);
    }
    pthread_mutex_unlock(&engine_lock);

    if (!running) {
        free(b);
    }
}

static bool set_root(RootUpdate u) {
    pthread_mutex_lock(&engine_lock);
    if (!engine_running) {
        pthread_mutex_unlock(&engine_lock);
        return false;
    }
    g_idle_add(on_set_root, &u);
    // On shutdown the queued source still runs (see the drain in engine_start), so this always wakes.
    while (!u.done) {
        pthread_cond_wait(&engine_done, &engine_lock);
    }
    pthread_mutex_unlock(&engine_lock);
    return u.applied;
}

bool engine_set_root(Element *children, size_t len, const AsyncFunc *tasks, size_t tasks_len) {
    return set_root((RootUpdate){ .children = children, .len = len, .tasks = tasks, .tasks_len = tasks_len });
}

bool engine_update_root(Element *children, size_t len) {
    return set_root((RootUpdate){ .children = children, .len = len, .keep = true });
}

void engine_instance(uint64_t id, int32_t op, const float *position, int32_t animation) {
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
    pthread_mutex_lock(&engine_lock);
    bool running = engine_running;
    if (running) {
        g_idle_add(on_instance, u);
    }
    pthread_mutex_unlock(&engine_lock);
    if (!running) {
        free(u);
    }
}

bool engine_view_apply(uint64_t view_id, const Scene *additions) {
    ViewApply u = { .view_id = view_id, .scene = additions };
    pthread_mutex_lock(&engine_lock);
    if (!engine_running) {
        pthread_mutex_unlock(&engine_lock);
        return false;
    }
    g_idle_add(on_view_apply, &u);
    // On shutdown the queued source still runs (see the drain in engine_start), so this always wakes.
    while (!u.done) {
        pthread_cond_wait(&engine_done, &engine_lock);
    }
    pthread_mutex_unlock(&engine_lock);
    return u.applied;
}

void engine_set_camera(uint64_t id, const SceneCamera *camera) {
    CameraUpdate *u = malloc(sizeof(*u));
    if (!u) {
        return;
    }
    u->id = id;
    u->camera = *camera;
    pthread_mutex_lock(&engine_lock);
    bool running = engine_running;
    if (running) {
        g_idle_add(on_camera, u);
    }
    pthread_mutex_unlock(&engine_lock);
    if (!running) {
        free(u);
    }
}

// Queued, never waited on: the UI thread may be waiting on Go (a click handler), so this must not
// wait on it.
void engine_web(uint64_t view_id, int32_t op, const char *arg, size_t arg_len) {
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

    pthread_mutex_lock(&engine_lock);
    bool running = engine_running;
    if (running) {
        g_idle_add(on_web, c);
    }
    pthread_mutex_unlock(&engine_lock);
    if (!running) {
        free(c);
    }
}

void engine_window_command(int32_t command) {
    pthread_mutex_lock(&engine_lock);
    if (engine_running) {
        g_idle_add(on_window_command, GINT_TO_POINTER(command));
    }
    pthread_mutex_unlock(&engine_lock);
}

void engine_set_mouse_lock(bool lock) {
    pthread_mutex_lock(&engine_lock);
    if (engine_running) {
        g_idle_add(on_mouse_lock, GINT_TO_POINTER(lock ? 1 : 0));
    }
    pthread_mutex_unlock(&engine_lock);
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
