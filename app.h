#pragma once
#ifndef APP_H
#define APP_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    int64_t ticks_ns;     
    bool    await_end;    
    int64_t *exec_in_ns;  
    size_t  exec_in_len;
    uintptr_t fn_id;
} AsyncFunc;

typedef struct {
    const char *title; 
    float width;
    float height;
    float min_width;
    float min_height;
    float max_width;
    float max_height;
    AsyncFunc *async_tasks;
    size_t     async_tasks_len;
} App;

typedef void (*AsyncHandler)(uintptr_t fn_id);

void engine_set_async_handler(AsyncHandler handler);
void engine_start(App *app);

#endif
