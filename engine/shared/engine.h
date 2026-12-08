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

#endif
