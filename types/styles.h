#pragma once
#ifndef TYPES_STYLES_H
#define TYPES_STYLES_H

#include <stdint.h>

typedef enum {
    DISPLAY_INLINE,
    DISPLAY_BLOCK,
} Display;

typedef enum {
    CURSOR_AUTO,
    CURSOR_DEFAULT,
    CURSOR_POINTER,
    CURSOR_TEXT,
    CURSOR_MOVE,
    CURSOR_NOT_ALLOWED,
    CURSOR_WAIT,
    CURSOR_PROGRESS,
    CURSOR_CROSSHAIR,
    CURSOR_HELP,
    CURSOR_EW_RESIZE,
    CURSOR_NS_RESIZE,
    CURSOR_NWSE_RESIZE,
    CURSOR_NESW_RESIZE,
    CURSOR_NONE,
} Cursor;

typedef struct {
    Display display;
    float width;
    float height;
    float min_width;
    float min_height;
    float max_width;
    float max_height;
    uint32_t background_color;
    uint32_t color;
    float    border_size;
    uint32_t border_color;
    float border_radius_top_left;
    float border_radius_top_right;
    float border_radius_bottom_left;
    float border_radius_bottom_right;
    float padding_top;
    float padding_right;
    float padding_bottom;
    float padding_left;
    float margin_top;
    float margin_right;
    float margin_bottom;
    float margin_left;
    int32_t z_index;
    Cursor  cursor;
    int32_t drag; // dragging it moves the window
} Style;

#endif
