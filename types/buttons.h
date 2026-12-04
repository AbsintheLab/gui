#pragma once
#ifndef TYPES_BUTTONS_H
#define TYPES_BUTTONS_H

#include <stdint.h>

typedef struct {
    const char *text;
    uintptr_t   on_click;
} Button;

#endif
