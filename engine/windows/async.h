#pragma once
#ifndef ENGINE_WINDOWS_ASYNC_H
#define ENGINE_WINDOWS_ASYNC_H

#include "types/app.h"

typedef struct AsyncScheduler AsyncScheduler;

AsyncScheduler *async_scheduler_start(const AsyncFunc *tasks, size_t len, AsyncHandler handler);

void async_scheduler_stop(AsyncScheduler *s);

#endif
