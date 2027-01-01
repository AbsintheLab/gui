#pragma once
#ifndef TYPES_IMAGES_H
#define TYPES_IMAGES_H

#include <stdbool.h>
#include <stdint.h>

#define IMAGE_LEVELS 8

// The pixels of an Image element. They are not copied: Go keeps them while the window may show the
// element. What follows them is the engine's (engine/shared/image.c), used on the UI thread only.
typedef struct Image {
    int32_t       width;
    int32_t       height;
    uint8_t      *pixels;                // premultiplied, 4 bytes each: BGRA, or RGBA on phones
    int32_t       shown;                 // elements on the window that show it
    bool          listed;                // in the list of those that have some bitmap
    struct Image *next;
    void         *bitmaps[IMAGE_LEVELS]; // the system's, each half the size of the one before
} Image;

#endif
