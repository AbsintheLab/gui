#pragma once
#ifndef ENGINE_SHARED_ENGINE_H
#define ENGINE_SHARED_ENGINE_H

#include "types/app.h"

AsyncHandler  engine_async_handler(void);
ChangeHandler engine_change_handler(void);
KeyHandler    engine_key_handler(void);

// Reports a mouse event to Go, if a mouse handler is set. kind is a GUI_MOUSE_*.
void engine_mouse(int32_t kind, double x, double y);
void engine_mouse_motion(double dx, double dy, double x, double y);

// Reports a key to Go, if a key handler is set.
void engine_key(const char *key, bool down);

// Releases every key, for when the window stops receiving them.
void engine_release_keys(void);

// Reports the pad in a slot to Go; state must be zeroed before it is filled.
void engine_gamepad(int32_t index, GamepadState *state);

// Tells Go whether the window is the active one; gamepad input only counts while it is.
void engine_gamepad_focus(bool focused);

// Reports a browser event to Go, if a web handler is set. kind is a WEB_EVENT_*.
void engine_web_event(uint64_t view_id, int32_t kind, const char *data);

// Whether the app has a page to go back to, and going there, for a phone's back button or gesture.
bool engine_can_back(void);
void engine_back(void);

#endif
