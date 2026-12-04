#pragma once
#ifndef TYPES_INPUTS_H
#define TYPES_INPUTS_H

#include <stdint.h>

typedef struct {
    const char *value;
    const char *placeholder;
    uintptr_t   on_change;
} Input;

#endif
