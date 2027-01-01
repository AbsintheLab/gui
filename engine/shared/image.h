#pragma once
#ifndef ENGINE_SHARED_IMAGE_H
#define ENGINE_SHARED_IMAGE_H

#include <stdbool.h>
#include "types/images.h"

// The system's bitmaps of the pictures that Image elements show. They are made when first drawn and
// shared by the elements that show the same picture. UI thread only.

// Backend, one per platform (its ui.c). image_create copies the pixels; target is what image_level
// was given.
void *image_create(void *target, const uint8_t *pixels, int width, int height);
void  image_release(void *bitmap);

// Which of the bitmaps to draw the picture with at width x height screen pixels, or -1. Systems only
// blend the nearest pixels, so a picture shown much smaller than it is needs a reduced one.
int  image_level(Image *im, void *target, float width, float height);
// Frees the bitmaps of the pictures that no element shows, or of all of them.
void images_sweep(bool all);

#endif
