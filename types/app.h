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
    Element    *children;
    size_t      children_len;
    AsyncFunc  *async_tasks;
    size_t      async_tasks_len;
    int32_t     fps; // cap for continuous redraws (Vulkan views); 0 = follow the display
    bool        pointer_lock; // the app may lock the mouse (Linux prefers X11 so it can)
} App;

typedef void (*AsyncHandler)(uintptr_t fn_id);
typedef void (*ChangeHandler)(uintptr_t fn_id, const char *value);
// key is a lowercase name ("w", "space", "up"...); NULL with down = false releases every key.
typedef void (*KeyHandler)(const char *key, bool down);
// Mouse movement since the last call, and whether the pointer is locked now.
typedef void (*MouseHandler)(double dx, double dy, bool locked);
// An event of the browser with this id: kind is a WEB_EVENT_* and data its text.
typedef void (*WebHandler)(uint64_t view_id, int32_t kind, const char *data);

void engine_set_async_handler(AsyncHandler handler);
void engine_set_change_handler(ChangeHandler handler);
void engine_set_key_handler(KeyHandler handler);
void engine_set_mouse_handler(MouseHandler handler);
void engine_set_web_handler(WebHandler handler);

// Hides the cursor and keeps it in the window, reporting only movement. Escape or losing focus unlocks.
void engine_set_mouse_lock(bool lock);
void engine_start(App *app);

void engine_set_text(uintptr_t id, const char *text, size_t len);

// Swaps the window's elements. Blocks until the engine has copied them; false if no window is open.
bool engine_set_root(Element *children, size_t len);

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
