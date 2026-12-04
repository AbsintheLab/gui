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
} App;

typedef void (*AsyncHandler)(uintptr_t fn_id);
typedef void (*ChangeHandler)(uintptr_t fn_id, const char *value);

void engine_set_async_handler(AsyncHandler handler);
void engine_set_change_handler(ChangeHandler handler);
void engine_start(App *app);

void engine_set_text(uintptr_t id, const char *text, size_t len);

#endif
