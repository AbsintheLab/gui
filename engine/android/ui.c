#include <android/bitmap.h>

// Text and drawing. Java measures the texts and keeps them by id; painting writes a list of
// operations that GuiPage.java replays on the system's canvas, in device pixels.

// Ids for what Java keeps, reused as soon as they are free.
typedef struct {
    int   *free;
    size_t len;
    size_t cap;
    int    next;
} Ids;

static Ids text_ids;
static Ids frame_ids;

static int id_take(Ids *ids) {
    return ids->len > 0 ? ids->free[--ids->len] : ids->next++;
}

static void id_give(Ids *ids, int id) {
    if (ids->len == ids->cap) {
        size_t cap = ids->cap ? ids->cap * 2 : 64;
        int *grown = realloc(ids->free, cap * sizeof(*grown));
        if (!grown) {
            return; // the id is lost, not the memory behind the next ones
        }
        ids->free = grown;
        ids->cap = cap;
    }
    ids->free[ids->len++] = id;
}

static float float_of(jint bits) {
    float f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

static void text_font(Ui *ui, Font *f) {
    static int loaded;
    if (f != &ui->font && f->face == 0) {
        f->face = ++loaded;
    }
    jint m[2] = { 0, 0 };
    jintArray got = (*env)->CallStaticObjectMethod(env, text_class, java.font, (jint)f->face, (jfloat)f->size,
                                                   (jint)f->weight);
    if (java_ok() && got) {
        (*env)->GetIntArrayRegion(env, got, 0, 2, m);
        (*env)->DeleteLocalRef(env, got);
    }
    f->line_height = (float)m[0] / ui->scale;
    f->ascent = (float)m[1] / ui->scale;
}

static void text_shape(Ui *ui, TextLayout *const *texts, size_t len) {
    size_t total = 0;
    for (size_t i = 0; i < len; i++) {
        total += texts[i]->len;
        texts[i]->shape.id = id_take(&text_ids);
        texts[i]->width = 0;
        texts[i]->height = texts[i]->font->line_height;
    }
    jchar *chars = malloc((total + 1) * sizeof(*chars));
    jint *info = malloc(len * 3 * sizeof(*info));
    if (!chars || !info) {
        free(chars);
        free(info);
        return;
    }
    size_t at = 0;
    for (size_t i = 0; i < len; i++) {
        size_t units = utf16_from(texts[i]->utf8, texts[i]->len, chars + at);
        info[i * 3] = texts[i]->shape.id;
        info[i * 3 + 1] = (jint)units;
        info[i * 3 + 2] = texts[i]->font->face;
        at += units;
    }
    jcharArray jchars = (*env)->NewCharArray(env, (jsize)at);
    jintArray jinfo = jchars ? (*env)->NewIntArray(env, (jsize)len * 3) : NULL;
    if (jinfo) {
        (*env)->SetCharArrayRegion(env, jchars, 0, (jsize)at, chars);
        (*env)->SetIntArrayRegion(env, jinfo, 0, (jsize)len * 3, info);
        (*env)->CallStaticVoidMethod(env, text_class, java.shape, jchars, jinfo);
    }
    if (java_ok() && jinfo) {
        (*env)->GetIntArrayRegion(env, jinfo, 0, (jsize)len * 3, info);
        for (size_t i = 0; i < len; i++) {
            texts[i]->width = float_of(info[i * 3]) / ui->scale;
            texts[i]->height = (float)info[i * 3 + 1] * texts[i]->font->line_height;
        }
    }
    (*env)->DeleteLocalRef(env, jinfo);
    (*env)->DeleteLocalRef(env, jchars);
    free(chars);
    free(info);
}

static void text_wrap(Ui *ui, TextLayout *t) {
    jint limit = t->wrap > 0 ? (jint)maxf(ceilf(t->wrap * ui->scale), 1) : 0;
    jlong got = (*env)->CallStaticLongMethod(env, text_class, java.wrap, (jint)t->shape.id, limit);
    if (java_ok()) {
        t->width = float_of((jint)(got >> 32)) / ui->scale;
        t->height = (float)(jint)got * t->font->line_height;
    }
}

static void text_free(TextLayout *t) {
    id_give(&text_ids, t->shape.id);
}

static float text_caret(const Ui *ui, const TextLayout *t, size_t at) {
    jfloat x = (*env)->CallStaticFloatMethod(env, text_class, java.caret, (jint)t->shape.id, utf16_count(t->utf8, at));
    return java_ok() ? x / ui->scale : 0;
}

static size_t text_hit(const Ui *ui, const TextLayout *t, float x) {
    jint at = (*env)->CallStaticIntMethod(env, text_class, java.hit, (jint)t->shape.id, (jfloat)(x * ui->scale));
    return java_ok() ? utf8_offset(t->utf8, t->len, at) : 0;
}

static size_t text_step(const TextLayout *t, size_t at, bool forward) {
    jint to = (*env)->CallStaticIntMethod(env, text_class, java.step, (jint)t->shape.id, utf16_count(t->utf8, at),
                                          (jboolean)forward);
    return java_ok() ? utf8_offset(t->utf8, t->len, to) : at;
}

static size_t text_prev(const TextLayout *t, size_t at) {
    return text_step(t, at, false);
}

static size_t text_next(const TextLayout *t, size_t at) {
    return text_step(t, at, true);
}

// Drawing

// The operations of GuiPage.java.
enum { OP_BOX, OP_ROUND, OP_SHAPE, OP_BORDER, OP_BORDER_SHAPE, OP_TEXT, OP_CLIP, OP_CLIP_SHAPE, OP_RESTORE, OP_FRAME,
       OP_IMAGE };

static jint  *ops;
static size_t ops_len;
static size_t ops_cap;

static void op(jint v) {
    if (ops_len == ops_cap) {
        size_t cap = ops_cap ? ops_cap * 2 : 1024;
        jint *grown = realloc(ops, cap * sizeof(*grown));
        if (!grown) {
            return;
        }
        ops = grown;
        ops_cap = cap;
    }
    ops[ops_len++] = v;
}

static void op_float(float f) {
    jint bits;
    memcpy(&bits, &f, sizeof(bits));
    op(bits);
}

static void op_color(uint32_t rgba) {
    op((jint)(rgba >> 8 | rgba << 24));
}

static void op_rect(Rect r) {
    op_float(r.left);
    op_float(r.top);
    op_float(r.right);
    op_float(r.bottom);
}

static void op_radii(const Ui *ui, Radii r) {
    op_float(r.top_left * ui->scale);
    op_float(r.top_right * ui->scale);
    op_float(r.bottom_right * ui->scale);
    op_float(r.bottom_left * ui->scale);
}

static bool uniform(Radii r) {
    return r.top_left == r.top_right && r.top_left == r.bottom_right && r.top_left == r.bottom_left;
}

// Edges sit on whole pixels, so they are sharp at any density and neighbouring boxes touch. A line
// thinner than a pixel still shows.
static Rect snap(const Ui *ui, Rect r) {
    Rect s = { roundf(r.left * ui->scale), roundf(r.top * ui->scale), roundf(r.right * ui->scale),
               roundf(r.bottom * ui->scale) };
    if (s.right == s.left && r.right > r.left) {
        s.right++;
    }
    if (s.bottom == s.top && r.bottom > r.top) {
        s.bottom++;
    }
    return s;
}

static void draw_box(Ui *ui, Rect r, Radii radii, uint32_t color) {
    bool plain = square(radii), even = uniform(radii);
    op(plain ? OP_BOX : even ? OP_ROUND : OP_SHAPE);
    op_color(color);
    op_rect(snap(ui, r));
    if (!plain && even) {
        op_float(radii.top_left * ui->scale);
    } else if (!plain) {
        op_radii(ui, radii);
    }
}

static void draw_border(Ui *ui, Rect r, Radii radii, float width, uint32_t color) {
    float w = maxf(roundf(width * ui->scale), 1);
    Rect s = snap(ui, r);
    s = (Rect){ s.left + w / 2, s.top + w / 2, s.right - w / 2, s.bottom - w / 2 };
    bool even = uniform(radii);
    op(even ? OP_BORDER : OP_BORDER_SHAPE);
    op_color(color);
    op_float(w);
    op_rect(s);
    if (even) {
        op_float(radii.top_left * ui->scale);
    } else {
        op_radii(ui, radii);
    }
}

static void push_clip(Ui *ui, Rect r) {
    op(OP_CLIP);
    op_rect(snap(ui, r));
}

static void pop_clip(void) {
    op(OP_RESTORE);
}

static void draw_text(Ui *ui, const TextLayout *t, float x, float y, uint32_t color, const Rect *clip) {
    if (!t->shaped) {
        return;
    }
    if (clip) {
        push_clip(ui, *clip);
    }
    op(OP_TEXT);
    op_color(color);
    op(t->shape.id);
    op_float(roundf(x * ui->scale));
    op_float(roundf((y + t->font->ascent) * ui->scale));
    op_float(t->font->line_height * ui->scale);
    if (clip) {
        pop_clip();
    }
}

static void frame_free(Frame *f) {
    if (!f->bitmap) {
        return;
    }
    (*env)->DeleteGlobalRef(env, f->bitmap);
    (*env)->CallStaticObjectMethod(env, gui_class, java.frame, (jint)f->id, 0, 0);
    java_ok();
    id_give(&frame_ids, f->id);
    memset(f, 0, sizeof(*f));
}

static bool frame_size(Frame *f, int width, int height) {
    if (f->bitmap && f->width == width && f->height == height) {
        return true;
    }
    frame_free(f);
    int id = id_take(&frame_ids);
    jobject b = (*env)->CallStaticObjectMethod(env, gui_class, java.frame, (jint)id, (jint)width, (jint)height);
    if (!java_ok() || !b) {
        id_give(&frame_ids, id);
        return false;
    }
    *f = (Frame){ (*env)->NewGlobalRef(env, b), id, width, height };
    (*env)->DeleteLocalRef(env, b);
    return true;
}

void *image_create(void *target, const uint8_t *pixels, int width, int height) {
    (void)target;
    AndroidBitmapInfo info;
    void *to;
    Frame *f = calloc(1, sizeof(*f));
    if (!f || !frame_size(f, width, height)) {
        free(f);
        return NULL;
    }
    if (AndroidBitmap_getInfo(env, f->bitmap, &info) == 0 && AndroidBitmap_lockPixels(env, f->bitmap, &to) == 0) {
        for (int y = 0; y < height; y++) {
            memcpy((uint8_t *)to + (size_t)y * info.stride, pixels + (size_t)y * width * 4, (size_t)width * 4);
        }
        AndroidBitmap_unlockPixels(env, f->bitmap);
    }
    return f;
}

void image_release(void *bitmap) {
    frame_free(bitmap);
    free(bitmap);
}

static void draw_image(Ui *ui, void *bitmap, Rect box, Radii radii, Rect whole) {
    op(OP_IMAGE);
    op(((Frame *)bitmap)->id);
    op_rect(snap(ui, box));
    op_radii(ui, radii);
    op_rect(snap(ui, whole));
}

static void draw_vulkan(Ui *ui, Node *n) {
    Rect box = snap(ui, frame_box(n));
    int width = (int)(box.right - box.left), height = (int)(box.bottom - box.top);
    if (width <= 0 || height <= 0 || !frame_size(&n->frame, width, height)) {
        return;
    }
    AndroidBitmapInfo info;
    void *pixels;
    if (AndroidBitmap_getInfo(env, n->frame.bitmap, &info) != 0 ||
        AndroidBitmap_lockPixels(env, n->frame.bitmap, &pixels) != 0) {
        return;
    }
    bool drawn = vkview_render(n->vk, width, height, ui_clock() - n->vk_start, n->style.background_color, pixels,
                               (int)info.stride);
    AndroidBitmap_unlockPixels(env, n->frame.bitmap);
    if (!drawn) {
        return;
    }
    if (n->on_frame && ui->handler) {
        ui->handler(n->on_frame);
    }
    push_clip(ui, n->seen);
    bool round = !square(n->radii);
    if (round) {
        op(OP_CLIP_SHAPE);
        op_rect(snap(ui, n->rect));
        op_radii(ui, n->radii);
    }
    op(OP_FRAME);
    op(n->frame.id);
    op_float(box.left);
    op_float(box.top);
    if (round) {
        op(OP_RESTORE);
    }
    pop_clip();
}
