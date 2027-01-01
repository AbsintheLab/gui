#include <stdlib.h>
#include "engine/shared/image.h"

static Image *images;

// Each pixel is the average of those it covers.
static uint8_t *image_shrink(const Image *im, int w, int h) {
    uint8_t *out = malloc((size_t)w * h * 4);
    for (int y = 0; out && y < h; y++) {
        int top = (int)((int64_t)y * im->height / h);
        int bottom = (int)((int64_t)(y + 1) * im->height / h);
        for (int x = 0; x < w; x++) {
            int left = (int)((int64_t)x * im->width / w);
            int right = (int)((int64_t)(x + 1) * im->width / w);
            uint32_t sum[4] = { 0 };
            for (int from = top; from < bottom; from++) {
                const uint8_t *p = im->pixels + ((size_t)from * im->width + left) * 4;
                for (int i = left; i < right; i++, p += 4) {
                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                    sum[3] += p[3];
                }
            }
            uint32_t n = (uint32_t)((right - left) * (bottom - top));
            for (int i = 0; i < 4; i++) {
                out[((size_t)y * w + x) * 4 + i] = (uint8_t)((sum[i] + n / 2) / n);
            }
        }
    }
    return out;
}

int image_level(Image *im, void *target, float width, float height) {
    int level = 0;
    while (level + 1 < IMAGE_LEVELS && (float)(im->width >> (level + 1)) >= width &&
           (float)(im->height >> (level + 1)) >= height) {
        level++;
    }
    if (im->bitmaps[level]) {
        return level;
    }
    int w = im->width >> level;
    int h = im->height >> level;
    uint8_t *reduced = level > 0 ? image_shrink(im, w, h) : NULL;
    if (level == 0 || reduced) {
        im->bitmaps[level] = image_create(target, reduced ? reduced : im->pixels, w, h);
    }
    free(reduced);
    if (!im->bitmaps[level]) {
        return -1;
    }
    if (!im->listed) {
        im->listed = true;
        im->next = images;
        images = im;
    }
    return level;
}

void images_sweep(bool all) {
    for (Image **at = &images; *at;) {
        Image *im = *at;
        if (im->shown > 0 && !all) {
            at = &im->next;
            continue;
        }
        for (int i = 0; i < IMAGE_LEVELS; i++) {
            if (im->bitmaps[i]) {
                image_release(im->bitmaps[i]);
                im->bitmaps[i] = NULL;
            }
        }
        im->listed = false;
        *at = im->next;
    }
}
