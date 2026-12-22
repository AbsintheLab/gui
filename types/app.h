#pragma once
#ifndef TYPES_APP_H
#define TYPES_APP_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "types/styles.h"
#include "types/elements.h"
#include "types/audio.h"

typedef struct {
    int64_t ticks_ns;
    bool    await_end;
    int64_t *exec_in_ns;
    size_t  exec_in_len;
    uintptr_t fn_id;
} AsyncFunc;

typedef struct {
    const char *title;
    Style       style;
    Style       mobile;      // style while the window is narrow, if has_mobile
    bool        has_mobile;
    Element    *children;
    size_t      children_len;
    AsyncFunc  *async_tasks;      // run while the window is open
    size_t      async_tasks_len;
    AsyncFunc  *page_tasks;       // run while the first page is shown
    size_t      page_tasks_len;
    int32_t     fps; // cap for continuous redraws (Vulkan views); 0 = follow the display
    bool        pointer_lock; // the app may lock the mouse (Linux prefers X11 so it can)
    bool        fullscreen;
    bool        frameless;    // no title bar or borders from the system
    bool        transparent;  // the desktop shows through the alpha of what the window draws
} App;

typedef void (*AsyncHandler)(uintptr_t fn_id);
typedef void (*ChangeHandler)(uintptr_t fn_id, const char *value);
// key is a lowercase name ("w", "space", "up"...); NULL with down = false releases every key.
typedef void (*KeyHandler)(const char *key, bool down);
// x and y by kind: movement since the last GUI_MOUSE_MOVE, the cursor in logical pixels, wheel
// notches (right and down positive), or, for GUI_MOUSE_LOCK, x = 1 while the pointer is locked.
enum { GUI_MOUSE_MOVE, GUI_MOUSE_POSITION, GUI_MOUSE_SCROLL, GUI_MOUSE_LOCK };
typedef void (*MouseHandler)(int32_t kind, double x, double y);
typedef void (*MotionHandler)(double dx, double dy, double x, double y);
// An event of the browser with this id: kind is a WEB_EVENT_* and data its text.
typedef void (*WebHandler)(uint64_t view_id, int32_t kind, const char *data);
typedef void (*BackHandler)(void);

#define GUI_GAMEPADS 4
// Bits of GamepadState.buttons.
enum {
    GUI_PAD_A = 1 << 0,     GUI_PAD_B = 1 << 1,     GUI_PAD_X = 1 << 2,      GUI_PAD_Y = 1 << 3,
    GUI_PAD_LB = 1 << 4,    GUI_PAD_RB = 1 << 5,    GUI_PAD_LT = 1 << 6,     GUI_PAD_RT = 1 << 7,
    GUI_PAD_BACK = 1 << 8,  GUI_PAD_START = 1 << 9, GUI_PAD_LS = 1 << 10,    GUI_PAD_RS = 1 << 11,
    GUI_PAD_UP = 1 << 12,   GUI_PAD_DOWN = 1 << 13, GUI_PAD_LEFT = 1 << 14,  GUI_PAD_RIGHT = 1 << 15,
};
// Sticks go from -1 to 1, right and down positive; triggers from 0 to 1.
typedef struct {
    bool     connected;
    uint32_t buttons;
    float    lx, ly, rx, ry;
    float    lt, rt;
} GamepadState;
// Called from the gamepad thread when the pad in slot index changes.
typedef void (*GamepadHandler)(int32_t index, GamepadState *state);
typedef void (*GamepadFocusHandler)(bool focused);

void engine_set_async_handler(AsyncHandler handler);
void engine_set_change_handler(ChangeHandler handler);
void engine_set_key_handler(KeyHandler handler);
void engine_set_mouse_handler(MouseHandler handler);
void engine_set_motion_handler(MotionHandler handler);
void engine_set_web_handler(WebHandler handler);
void engine_set_gamepad_handlers(GamepadHandler changed, GamepadFocusHandler focus);
// Called by the phone's back button or gesture; NULL, while there is no page to go back to, leaves
// it to the system. Set it before engine_set_root, which applies it.
void engine_set_back_handler(BackHandler handler);

enum { GUI_WINDOW_CLOSE, GUI_WINDOW_MINIMIZE, GUI_WINDOW_MAXIMIZE, GUI_WINDOW_FULLSCREEN, GUI_WINDOW_RESTORE };
// Queues a GUI_WINDOW_* for the open window; GUI_WINDOW_MAXIMIZE toggles.
void engine_window_command(int32_t command);

// Hides the cursor and keeps it in the window, reporting only movement. Escape or losing focus unlocks.
void engine_set_mouse_lock(bool lock);
void engine_start(App *app);

void engine_set_text(uintptr_t id, const char *text, size_t len);
void engine_set_texts(const char *records, size_t size);

// Swaps the window's elements and the page's Async tasks: the old tasks stop, these start.
// Blocks until the engine has copied both; false if no window is open.
bool engine_set_root(Element *children, size_t len, const AsyncFunc *tasks, size_t tasks_len);

// Swaps the window's elements for an updated copy of the same page, keeping its Async tasks,
// scroll and focus. Blocks until the engine has copied them; false if no window is open.
bool engine_update_root(Element *children, size_t len);

// Adds a camera, lights and instances to a view that is on screen. Blocks until the engine
// has copied them; false if no such view is on screen (the caller keeps them for the next mount).
bool engine_view_apply(uint64_t view_id, const Scene *additions);

// Moves (position), animates (animation, -1 = rest pose) or removes an instance in every view.
void engine_instance(uint64_t id, int32_t op, const float *position, int32_t animation);

// Moves the camera with this id in every view that uses it.
void engine_set_camera(uint64_t id, const SceneCamera *camera);

// Tells the browser with this id to act: op is a WEB_* and arg its text (arg_len bytes of UTF-8).
// The engine queues it and returns. It reaches any browser that was created, on screen or not, and
// is dropped for one that was not yet (the WEB_EVENT_CREATED event says when it was).
void engine_web(uint64_t view_id, int32_t op, const char *arg, size_t arg_len);

// Loads the file at path (path_len bytes of UTF-8) as the sound with this id: all of it in memory,
// or read while it plays when stream is true. Needs no window. On failure returns false and sets
// *error to a message that stays valid. Call it from one goroutine at a time.
bool engine_audio_load(uint64_t sound_id, const char *path, size_t path_len, bool stream, const char **error);

// Acts on the sound with this id: op is an AUDIO_* and value its number. A sound that is not
// loaded is ignored. Sound id 0 with AUDIO_VOLUME sets the volume of everything and starts the
// audio engine if it was not started; call it from one goroutine at a time with engine_audio_load.
void engine_audio(uint64_t sound_id, int32_t op, float value);

bool engine_audio_playing(uint64_t sound_id);

#endif
