#pragma once
#ifndef TYPES_APP_H
#define TYPES_APP_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "types/styles.h"
#include "types/elements.h"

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

void engine_set_async_handler(AsyncHandler handler);
void engine_set_change_handler(ChangeHandler handler);
void engine_set_key_handler(KeyHandler handler);
void engine_set_mouse_handler(MouseHandler handler);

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

#endif
