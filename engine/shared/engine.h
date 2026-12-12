#pragma once
#ifndef ENGINE_SHARED_ENGINE_H
#define ENGINE_SHARED_ENGINE_H

#include "types/app.h"

AsyncHandler  engine_async_handler(void);
ChangeHandler engine_change_handler(void);
KeyHandler    engine_key_handler(void);

// Reports mouse movement and the lock state to Go, if a mouse handler is set.
void engine_mouse(double dx, double dy, bool locked);

// Reports a key to Go, if a key handler is set.
void engine_key(const char *key, bool down);

// Reports a browser event to Go, if a web handler is set. kind is a WEB_EVENT_*.
void engine_web_event(uint64_t view_id, int32_t kind, const char *data);

#endif
