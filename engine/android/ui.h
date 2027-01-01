#pragma once
#ifndef ENGINE_ANDROID_UI_H
#define ENGINE_ANDROID_UI_H

#include <jni.h>

// A font is a TextPaint of GuiText.java, found by its id.
typedef int FontFace;

// A shaped text lives in GuiText.java, found by its id.
typedef struct {
    int id;
} TextShape;

// The pixels of a Vulkan view or a picture, in a Bitmap that Gui.java also keeps by its id.
typedef struct {
    jobject bitmap;
    int     id;
    int     width;
    int     height;
} Frame;

// Browsers are placed in device pixels, and one that fills the window ends above the keyboard.
#define UI_WEB_SCALE(ui)      ((ui)->scale)
#define UI_WEB_ABOVE_KEYBOARD 1

#include "engine/shared/ui/ui.h"

#endif
