#pragma once
#ifndef ENGINE_IOS_UI_H
#define ENGINE_IOS_UI_H

#import <CoreText/CoreText.h>

// The attributes of a text in the font.
typedef CFDictionaryRef FontFace;

// A text shaped by CoreText: a line for every line break, its own or a wrap's.
typedef struct {
    CFAttributedStringRef str;
    CTTypesetterRef       setter;
    CTLineRef            *lines;
    size_t                lines_len;
} TextShape;

// A Vulkan view's pixels are in a view of their own.
typedef struct {
    void *view; // GuiFrame, retained
} Frame;

// Browsers are placed in points, and WKWebView keeps what is typed in it above the keyboard.
#define UI_WEB_SCALE(ui)      ((void)(ui), 1.0f)
#define UI_WEB_ABOVE_KEYBOARD 0

#include "engine/shared/ui/ui.h"

#endif
