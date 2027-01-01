#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "engine/shared/webview/webview.h"

#define INPUT_WIDTH 150.0f
#define VULKAN_WIDTH 300.0f
#define VULKAN_HEIGHT 150.0f
#define WEBVIEW_WIDTH 300.0f
#define WEBVIEW_HEIGHT 150.0f
#define CARET_WIDTH 2.0f
#define FOCUS_COLOR 0x2563ebffu
#define FOCUS_MARGIN 4.0f
#define VISIBLE_MARGIN 8.0f

enum {
    HOVER_PAINT  = 1,
    HOVER_LAYOUT = 2,
    HOVER_Z      = 4,
    HOVER_CURSOR = 8,
};

static const Rect everything = { -FLT_MAX, -FLT_MAX, FLT_MAX, FLT_MAX };

static float maxf(float a, float b) { return a > b ? a : b; }
static float minf(float a, float b) { return a < b ? a : b; }

static float clamp_size(float v, float min, float max) {
    if (max > 0 && v > max) {
        v = max;
    }
    if (min > 0 && v < min) {
        v = min;
    }
    return v;
}

static double ui_clock(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static bool visible(uint32_t c) {
    return (c & 0xFF) != 0;
}

static Rect rect(float left, float top, float right, float bottom) {
    Rect r = { left, top, maxf(left, right), maxf(top, bottom) };
    return r;
}

static bool overlaps(const Rect *a, const Rect *b) {
    return a->right >= b->left && a->left <= b->right && a->bottom >= b->top && a->top <= b->bottom;
}

static bool is_container(const Node *n) {
    return n->kind != ELEMENT_BUTTON && n->kind != ELEMENT_INPUT && n->kind != ELEMENT_TEXT &&
           n->kind != ELEMENT_VULKAN && n->kind != ELEMENT_WEBVIEW && n->kind != ELEMENT_IMAGE;
}

static float inset_x(const Style *s) {
    return s->padding_left + s->padding_right + 2 * maxf(s->border_size, 0);
}

static float inset_y(const Style *s) {
    return s->padding_top + s->padding_bottom + 2 * maxf(s->border_size, 0);
}

static Radii fit_radii(Radii r, float width, float height) {
    r.top_left = maxf(r.top_left, 0);
    r.top_right = maxf(r.top_right, 0);
    r.bottom_right = maxf(r.bottom_right, 0);
    r.bottom_left = maxf(r.bottom_left, 0);

    float sides[4][2] = {
        { width,  r.top_left + r.top_right },
        { width,  r.bottom_left + r.bottom_right },
        { height, r.top_left + r.bottom_left },
        { height, r.top_right + r.bottom_right },
    };
    float scale = 1;
    for (int i = 0; i < 4; i++) {
        if (sides[i][1] > sides[i][0]) {
            scale = minf(scale, sides[i][0] / sides[i][1]);
        }
    }
    if (scale < 1) {
        r.top_left *= scale;
        r.top_right *= scale;
        r.bottom_right *= scale;
        r.bottom_left *= scale;
    }
    return r;
}

static bool square(Radii r) {
    return r.top_left <= 0 && r.top_right <= 0 && r.bottom_left <= 0 && r.bottom_right <= 0;
}

// The color as it looks on an opaque window, whose own background is white.
static uint32_t over_white(uint32_t c) {
    uint32_t a = c & 0xFF, out = 0xFF;
    for (int shift = 8; shift < 32; shift += 8) {
        out |= (((c >> shift & 0xFF) * a + 255 * (255 - a)) / 255) << shift;
    }
    return out;
}

// Asks for a layout before the next frame.
static void relayout(Ui *ui) {
    ui->dirty = true;
    host_layout();
}

// Text

static void tl_free(TextLayout *t) {
    if (!t) {
        return;
    }
    if (t->shaped) {
        text_free(t);
    }
    free(t->utf8);
    free(t);
}

// shortcut: every size and weight ever used stays loaded, drop the unused ones if an app animates them
static const Font *font_of(Ui *ui, const Style *s) {
    Font *f = &ui->font;
    while (f->size != s->font_size || f->weight != s->font_weight) {
        if (!f->next) {
            Font *added = calloc(1, sizeof(*added));
            if (!added) {
                return &ui->font;
            }
            added->size = s->font_size;
            added->weight = s->font_weight;
            text_font(ui, added);
            f->next = added;
        }
        f = f->next;
    }
    return f;
}

static TextLayout *tl_new(const Font *font, const char *text, size_t len) {
    TextLayout *t = calloc(1, sizeof(*t));
    char *copy = malloc(len + 1);
    if (!t || !copy) {
        free(t);
        free(copy);
        return NULL;
    }
    if (len > 0) {
        memcpy(copy, text, len);
    }
    copy[len] = '\0';
    t->utf8 = copy;
    t->len = len;
    t->font = font;
    t->height = font->line_height;
    return t;
}

// Shapes one text now, for a caret that cannot wait for ui_flush.
static void tl_ensure(Ui *ui, TextLayout *t) {
    if (t && !t->shaped) {
        text_shape(ui, &t, 1);
        t->natural = t->width;
        t->shaped = true;
    }
}

static float text_width(const Node *n) {
    return n->text ? n->text->width : 0;
}

static float text_height(const Ui *ui, const Node *n) {
    switch (n->kind) {
    case ELEMENT_VULKAN:  return VULKAN_HEIGHT;
    case ELEMENT_WEBVIEW: return WEBVIEW_HEIGHT;
    case ELEMENT_INPUT:   return n->font->line_height;
    case ELEMENT_IMAGE:
        return !n->image ? 0 : maxf(n->width - inset_x(&n->style), 0) * (float)n->image->height / (float)n->image->width;
    default:              return n->text ? n->text->height : ui->font.line_height;
    }
}

// Shapes every text that changed, in one call, since asking the system one by one is slow.
// Returns whether a size changed; a text that kept its size is only redrawn.
static bool shape_texts(Ui *ui) {
    size_t cap = 0, len = 0;
    TextLayout **list = NULL;
    Node **owners = NULL;
    bool resized = false;
    for (size_t i = 0; i < ui->nodes_len; i++) {
        Node *n = &ui->nodes[i];
        TextLayout *of[2] = { n->text, n->placeholder };
        for (int j = 0; j < 2; j++) {
            if (!of[j] || of[j]->shaped) {
                continue;
            }
            if (len == cap) {
                cap = cap ? cap * 2 : 64;
                TextLayout **grown = realloc(list, cap * sizeof(*list));
                list = grown ? grown : list;
                Node **grown_owners = realloc(owners, cap * sizeof(*owners));
                owners = grown_owners ? grown_owners : owners;
                if (!grown || !grown_owners) {
                    free(list);
                    free(owners);
                    fprintf(stderr, "gui: out of memory while measuring text\n");
                    return true;
                }
            }
            list[len] = of[j];
            owners[len++] = n;
        }
    }
    if (len == 0) {
        return false;
    }
    float *old = malloc(len * 2 * sizeof(*old));
    for (size_t i = 0; i < len && old; i++) {
        old[i * 2] = list[i]->width;
        old[i * 2 + 1] = list[i]->height;
    }
    text_shape(ui, list, len);
    for (size_t i = 0; i < len; i++) {
        TextLayout *t = list[i];
        t->shaped = true;
        t->natural = t->width;
        t->wrap = 0;
        // An input keeps its box whatever it holds.
        if (owners[i]->kind != ELEMENT_INPUT && (!old || old[i * 2] != t->width || old[i * 2 + 1] != t->height)) {
            resized = true;
        } else {
            host_redraw(owners[i]->rect);
        }
    }
    free(old);
    free(list);
    free(owners);
    return resized;
}

// Gives a node the font of its style, which a hover or Mobile style may have changed, or loaded again.
static void refont(Ui *ui, Node *n) {
    n->font = font_of(ui, &n->style);
    TextLayout *of[2] = { n->text, n->placeholder };
    for (int i = 0; i < 2; i++) {
        if (of[i]) {
            if (of[i]->shaped) {
                text_free(of[i]);
            }
            of[i]->shaped = false;
            of[i]->font = n->font;
        }
    }
}

static void set_text(Node *n, const char *text, size_t len) {
    TextLayout *old = n->text;
    n->text = tl_new(n->font, text, len);
    if (n->text && old) { // what shape_texts compares the new size with
        n->text->width = old->width;
        n->text->height = old->height;
    }
    tl_free(old);
}

// Wraps a Text at limit, or keeps it on one line if it fits (with slack for rounding).
static void wrap_text(Ui *ui, TextLayout *t, float limit) {
    float want = t && limit > 0 && t->natural > limit + 0.01f ? limit : 0;
    if (!t || want == t->wrap) {
        return;
    }
    t->wrap = want;
    text_wrap(ui, t);
}

// Takes a kept layout with the same font and text, looking a few ahead so additions and removals
// keep the rest matched in order.
static TextLayout *reuse_text(Ui *ui, const Font *font, const char *text, size_t len) {
    size_t end = ui->reuse_at + 8 < ui->reuse_len ? ui->reuse_at + 8 : ui->reuse_len;
    for (size_t j = ui->reuse_at; j < end; j++) {
        TextLayout *t = ui->reuse[j];
        if (t && t->font == font && t->len == len && memcmp(t->utf8, text, len) == 0) {
            ui->reuse[j] = NULL;
            ui->reuse_at = j + 1;
            return t;
        }
    }
    return NULL;
}

static void init_text(Ui *ui, Node *n, const char *text) {
    text = text ? text : "";
    size_t len = strlen(text);
    n->font = font_of(ui, &n->style);
    n->text = reuse_text(ui, n->font, text, len);
    if (!n->text) {
        n->text = tl_new(n->font, text, len);
    }
}

// Input

static void input_relayout(Node *n) {
    tl_free(n->text);
    n->text = n->value_len > 0 ? tl_new(n->font, n->value, n->value_len) : NULL;
}

static void init_input(Ui *ui, Node *n, const Input *in) {
    n->on_change = in->on_change;
    n->on_submit = in->on_submit;
    n->font = font_of(ui, &n->style);
    const char *value = in->value ? in->value : "";
    n->value_len = strlen(value);
    n->value_cap = n->value_len + 1;
    n->value = malloc(n->value_cap);
    if (n->value) {
        memcpy(n->value, value, n->value_cap);
    } else {
        n->value_len = n->value_cap = 0;
    }
    n->caret = n->value_len;
    input_relayout(n);
    if (in->placeholder && in->placeholder[0]) {
        n->placeholder = tl_new(n->font, in->placeholder, strlen(in->placeholder));
    }
}

static size_t prev_pos(Ui *ui, Node *n, size_t pos) {
    tl_ensure(ui, n->text);
    return pos > 0 && n->text ? text_prev(n->text, pos) : 0;
}

static size_t next_pos(Ui *ui, Node *n, size_t pos) {
    tl_ensure(ui, n->text);
    return pos < n->value_len && n->text ? text_next(n->text, pos) : n->value_len;
}

static float caret_x(Ui *ui, Node *n, size_t pos) {
    tl_ensure(ui, n->text);
    return pos > 0 && n->text ? text_caret(ui, n->text, pos) : 0;
}

static void input_scroll(Ui *ui, Node *n) {
    float width = n->content.right - n->content.left - CARET_WIDTH;
    if (width <= 0) {
        n->scroll = 0;
        return;
    }
    float x = caret_x(ui, n, n->caret);
    if (x - n->scroll > width) {
        n->scroll = x - width;
    }
    if (x < n->scroll) {
        n->scroll = x;
    }
    n->scroll = minf(n->scroll, maxf(text_width(n) - width, 0));
}

static size_t input_hit(Ui *ui, Node *n, float x) {
    if (!n->text) {
        return 0;
    }
    tl_ensure(ui, n->text);
    return text_hit(ui, n->text, x - n->rect.left - n->content.left + n->scroll);
}

static void caret_restart(Ui *ui) {
    ui->caret_on = true;
    bool blink = ui->focused >= 0 && ui->window_active;
    host_blink(blink);
    if (ui->focused >= 0) {
        host_redraw(ui->nodes[ui->focused].rect);
    }
}

static void scroll_into_view(Ui *ui, ptrdiff_t idx);

static void set_focus(Ui *ui, ptrdiff_t idx) {
    if (idx < 0 && ui->focused < 0) {
        return;
    }
    bool changed = idx != ui->focused;
    if (changed && ui->focused >= 0) {
        host_redraw(ui->nodes[ui->focused].rect);
    }
    ui->focused = idx;
    caret_restart(ui);
    if (changed) {
        host_input_focus(idx >= 0);
    }
    if (idx >= 0) {
        host_input_sync();
        scroll_into_view(ui, idx);
    }
}

static void input_changed(Ui *ui, Node *n) {
    input_relayout(n);
    host_layout();
    if (ui->change_handler && n->on_change) {
        ui->change_handler(n->on_change, n->value);
    }
    caret_restart(ui);
    host_input_sync();
}

static bool input_reserve(Node *n, size_t extra) {
    size_t need = n->value_len + extra + 1;
    if (need <= n->value_cap) {
        return true;
    }
    size_t cap = n->value_cap > 16 ? n->value_cap : 16;
    while (cap < need) {
        cap *= 2;
    }
    char *value = realloc(n->value, cap);
    if (!value) {
        return false;
    }
    n->value = value;
    n->value_cap = cap;
    return true;
}

// Replaces from..to with s, dropping control characters; UTF-8 continuation bytes are all >= 0x80,
// so a byte filter is safe.
static void input_replace(Ui *ui, Node *n, size_t from, size_t to, const char *s, size_t len) {
    if (to > n->value_len) {
        to = n->value_len;
    }
    if (from > to) {
        from = to;
    }
    size_t out = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        out += c >= 0x20 && c != 0x7F;
    }
    if (out == 0 && from == to) {
        return;
    }
    if (out > to - from && !input_reserve(n, out - (to - from))) {
        return;
    }
    memmove(n->value + from + out, n->value + to, n->value_len - to + 1);
    for (size_t i = 0, at = from; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 0x20 && c != 0x7F) {
            n->value[at++] = (char)c;
        }
    }
    n->value_len = n->value_len - (to - from) + out;
    n->caret = from + out;
    input_changed(ui, n);
}

static void input_move(Ui *ui, Node *n, size_t caret) {
    n->caret = caret;
    caret_restart(ui);
    host_input_sync();
}

// Layout

static float content_pref_width(const Ui *ui, const Node *n);

static float pref_width(const Ui *ui, const Node *n) {
    const Style *s = &n->style;
    float width = s->width > 0 ? s->width : content_pref_width(ui, n) + inset_x(s);
    return maxf(clamp_size(width, s->min_width, s->max_width), 0);
}

static float content_pref_width(const Ui *ui, const Node *n) {
    switch (n->kind) {
    case ELEMENT_INPUT:   return INPUT_WIDTH;
    case ELEMENT_VULKAN:  return VULKAN_WIDTH;
    case ELEMENT_WEBVIEW: return WEBVIEW_WIDTH;
    case ELEMENT_TEXT:
    case ELEMENT_BUTTON:  return n->text ? n->text->natural : 0;
    case ELEMENT_IMAGE: {
        if (!n->image) {
            return 0;
        }
        // Its own width, or the one that keeps its proportions at the style's height.
        const Style *s = &n->style;
        float height = s->height > 0 ? s->height : (float)n->image->height + inset_y(s);
        height = clamp_size(height, s->min_height, s->max_height) - inset_y(s);
        return maxf(height, 0) * (float)n->image->width / (float)n->image->height;
    }
    default:              break;
    }
    float widest = 0;
    float line = 0;
    for (size_t i = 0; i < n->children_len; i++) {
        const Node *c = &ui->nodes[n->children[i]];
        if (c->style.display == DISPLAY_NONE) {
            continue;
        }
        float outer = c->style.margin_left + pref_width(ui, c) + c->style.margin_right;
        if (c->style.display == DISPLAY_BLOCK) {
            widest = maxf(widest, maxf(line, outer));
            line = 0;
        } else {
            line += outer;
        }
    }
    return maxf(widest, line);
}

static void shape_node(const Ui *ui, Node *n) {
    const Style *s = &n->style;
    float width = n->width;
    float height = n->height;
    float border = minf(maxf(s->border_size, 0), minf(width, height) / 2);

    n->content = rect(border + s->padding_left, border + s->padding_top,
                      width - border - s->padding_right, height - border - s->padding_bottom);
    float content_h = n->content.bottom - n->content.top;

    if (n->kind == ELEMENT_BUTTON || n->kind == ELEMENT_INPUT) {
        n->baseline = n->content.top + (content_h - text_height(ui, n)) / 2 + n->font->ascent;
    } else if (n->kind == ELEMENT_TEXT) {
        n->baseline = n->content.top + n->font->ascent;
    } else {
        n->baseline = height + s->margin_bottom;
    }

    n->radii = fit_radii((Radii){
        s->border_radius_top_left, s->border_radius_top_right,
        s->border_radius_bottom_right, s->border_radius_bottom_left,
    }, width, height);

    if (border > 0) {
        float half = border / 2;
        n->border_radii = fit_radii((Radii){
            n->radii.top_left - half, n->radii.top_right - half,
            n->radii.bottom_right - half, n->radii.bottom_left - half,
        }, width - border, height - border);
    }
    n->border_width = border;
}

static float flow(Ui *ui, const size_t *kids, size_t len, float available, float top);

// A size below 0 is a percentage of the parent's content width (gui.Percent).
static float resolve(float v, float available) {
    return v < 0 ? -v * available / 100 : v;
}

// How much of the page the keyboard covers beyond the safe area, which it takes the place of.
static float keyboard_extra(const Ui *ui) {
    return maxf(ui->keyboard - ui->inset_bottom, 0);
}

// top is where the node's box starts in the page; only a node that fills the rest of the window's
// height (a WebView without a Height) needs it.
static void size_node(Ui *ui, Node *n, float available, float top) {
    const Style *s = &n->style;

    float width = resolve(s->width, available);
    if (n->kind == ELEMENT_TEXT) {
        float box = width > 0 ? width : available - s->margin_left - s->margin_right;
        float max = resolve(s->max_width, available);
        wrap_text(ui, n->text, (max > 0 ? minf(box, max) : box) - inset_x(s));
    }
    if (width <= 0) {
        float fill = available - s->margin_left - s->margin_right;
        if (s->display == DISPLAY_BLOCK && n->kind != ELEMENT_IMAGE) {
            width = fill;
        } else if (is_container(n) || n->kind == ELEMENT_IMAGE) {
            width = minf(content_pref_width(ui, n) + inset_x(s), maxf(fill, 0));
        } else {
            width = (n->kind == ELEMENT_TEXT ? text_width(n) : content_pref_width(ui, n)) + inset_x(s);
        }
    }
    n->width = maxf(clamp_size(width, resolve(s->min_width, available), resolve(s->max_width, available)), 0);

    float content_h;
    if (is_container(n)) {
        content_h = flow(ui, n->children, n->children_len, maxf(n->width - inset_x(s), 0),
                         top + maxf(s->border_size, 0) + s->padding_top);
    } else {
        content_h = text_height(ui, n);
    }
    // Without a Width, a picture's came from its Height and may have been limited, so the height follows it.
    float height = s->height > 0 && (!n->image || s->width != 0) ? s->height : content_h + inset_y(s);
    if (n->kind == ELEMENT_WEBVIEW && s->height <= 0) {
        float bottom = ui->height - ui->pad_bottom - (UI_WEB_ABOVE_KEYBOARD ? keyboard_extra(ui) : 0);
        height = maxf(bottom - top - s->margin_bottom, height);
    }
    n->height = maxf(clamp_size(height, s->min_height, s->max_height), 0);
    n->clips = is_container(n) && content_h + inset_y(s) > n->height + 0.01f;

    shape_node(ui, n);
}

static float flush_line(Ui *ui, const size_t *kids, size_t first, size_t end, float y) {
    float ascent = 0;
    for (size_t i = first; i < end; i++) {
        const Node *n = &ui->nodes[kids[i]];
        if (!is_container(n) && n->style.display != DISPLAY_NONE) {
            ascent = maxf(ascent, n->style.margin_top + n->baseline);
        }
    }

    float line_height = 0;
    for (size_t i = first; i < end; i++) {
        Node *n = &ui->nodes[kids[i]];
        if (n->style.display == DISPLAY_NONE) {
            continue;
        }
        float offset = is_container(n) ? 0 : ascent - (n->style.margin_top + n->baseline);
        n->y = y + offset + n->style.margin_top;
        line_height = maxf(line_height, offset + n->style.margin_top + n->height + n->style.margin_bottom);
    }
    return line_height;
}

static float flow(Ui *ui, const size_t *kids, size_t len, float available, float top) {
    float x = 0;
    float y = 0;
    size_t line_first = 0;

    for (size_t i = 0; i < len; i++) {
        Node *n = &ui->nodes[kids[i]];
        const Style *s = &n->style;

        if (s->display == DISPLAY_NONE) {
            n->width = n->height = 0;
            continue;
        }
        if (s->display == DISPLAY_BLOCK) {
            y += flush_line(ui, kids, line_first, i, y);
            size_node(ui, n, available, top + y + s->margin_top);
            n->x = s->margin_left;
            n->y = y + s->margin_top;
            y += s->margin_top + n->height + s->margin_bottom;
            x = 0;
            line_first = i + 1;
            continue;
        }

        size_node(ui, n, available, top + y + s->margin_top);
        float outer = s->margin_left + n->width + s->margin_right;
        if (i > line_first && x + outer > available + 0.01f) { // slack for percentages that add up to 100
            y += flush_line(ui, kids, line_first, i, y);
            x = 0;
            line_first = i;
        }
        n->x = x + s->margin_left;
        x += outer;
    }
    return y + flush_line(ui, kids, line_first, len, y);
}

static Rect overlap(Rect a, Rect b) {
    return rect(maxf(a.left, b.left), maxf(a.top, b.top), minf(a.right, b.right), minf(a.bottom, b.bottom));
}

// clip is what the node's ancestors leave to be seen.
static void place_node(Ui *ui, Node *n, float left, float top, Rect clip, bool hidden) {
    n->rect = rect(left, top, left + n->width, top + n->height);
    n->seen = overlap(n->rect, clip);
    hidden = hidden || n->style.display == DISPLAY_NONE;
    n->hidden = hidden || n->rect.left >= clip.right || n->rect.right <= clip.left ||
                n->rect.top >= clip.bottom || n->rect.bottom <= clip.top;
    if (n->clips) { // shortcut: a straight cut inside the border, clip to a shape if BorderRadius must round it
        float border = n->border_width;
        clip = overlap(clip, rect(left + border, top + border, n->rect.right - border, n->rect.bottom - border));
    }
    for (size_t i = 0; i < n->children_len; i++) {
        Node *c = &ui->nodes[n->children[i]];
        place_node(ui, c, n->rect.left + n->content.left + c->x, n->rect.top + n->content.top + c->y, clip, hidden);
    }
}

// Where a picture or a Vulkan view's pixels go: its content box, with corners that follow the box's own.
static Rect frame_box(const Node *n) {
    return (Rect){ n->rect.left + n->content.left, n->rect.top + n->content.top, n->rect.left + n->content.right,
                   n->rect.top + n->content.bottom };
}

static Radii frame_radii(const Node *n) {
    float left = n->content.left, top = n->content.top;
    float right = n->width - n->content.right, bottom = n->height - n->content.bottom;
    return (Radii){
        maxf(n->radii.top_left - maxf(left, top), 0),
        maxf(n->radii.top_right - maxf(right, top), 0),
        maxf(n->radii.bottom_right - maxf(right, bottom), 0),
        maxf(n->radii.bottom_left - maxf(left, bottom), 0),
    };
}

static int web_px(const Ui *ui, float logical) {
    return (int)lroundf(logical * UI_WEB_SCALE(ui));
}

// A browser is a view of its own over the page, placed at its content box. Both edges are rounded
// rather than the size, so neighbouring boxes still touch.
static void place_webviews(Ui *ui) {
    for (size_t i = 0; i < ui->nodes_len; i++) {
        const Node *n = &ui->nodes[i];
        if (n->kind != ELEMENT_WEBVIEW) {
            continue;
        }
        if (n->hidden) {
            web_place(n->view_id, 0, 0, 0, 0);
            continue;
        }
        // shortcut: a Div that cuts it squeezes the page, give browser_place a clip if that matters
        Rect box = overlap(n->seen, frame_box(n));
        int left = web_px(ui, box.left);
        int top = web_px(ui, box.top);
        int right = web_px(ui, box.right);
        int bottom = web_px(ui, box.bottom);
        web_place(n->view_id, left, top, right - left, bottom - top);
    }
}

float ui_page_height(const Ui *ui) {
    return maxf(ui->content_h + keyboard_extra(ui), ui->height);
}

// Vulkan views animate, so every frame is drawn while one shows.
static void sync_animation(Ui *ui) {
    Rect window = { 0, ui->scroll_y, ui->width, ui->scroll_y + ui->height };
    bool any = false;
    for (size_t i = 0; i < ui->nodes_len && !any; i++) {
        const Node *n = &ui->nodes[i];
        any = n->vk && !n->hidden && overlaps(&n->rect, &window);
    }
    if (any != ui->animating) {
        ui->animating = any;
        host_animate(any);
    }
}

static void set_mobile(Ui *ui, bool mobile);

static void layout(Ui *ui) {
    float available = maxf(ui->width - ui->pad_left - ui->pad_right, 0);
    ui->content_h = ui->pad_top + flow(ui, ui->roots, ui->roots_len, available, ui->pad_top) + ui->pad_bottom;
    for (size_t i = 0; i < ui->roots_len; i++) {
        Node *n = &ui->nodes[ui->roots[i]];
        place_node(ui, n, ui->pad_left + n->x, ui->pad_top + n->y, everything, false);
    }
    place_webviews(ui);
    sync_animation(ui);
}

void ui_flush(Ui *ui) {
    if ((ui->width <= GUI_MOBILE_WIDTH) != ui->mobile) {
        set_mobile(ui, !ui->mobile); // before the texts are shaped, since it may change their font
    }
    bool resized = shape_texts(ui);
    if (!ui->dirty && !resized) {
        return;
    }
    ui->dirty = false;
    layout(ui);
    host_redraw(everything);
}

static void sort_by_z(Ui *ui) {
    for (size_t i = 1; i < ui->nodes_len; i++) {
        size_t idx = ui->order[i];
        int32_t z = ui->nodes[idx].style.z_index;
        size_t j = i;
        while (j > 0 && ui->nodes[ui->order[j - 1]].style.z_index > z) {
            ui->order[j] = ui->order[j - 1];
            j--;
        }
        ui->order[j] = idx;
    }
}

static size_t count_elements(const Element *elements, size_t len) {
    size_t total = len;
    for (size_t i = 0; i < len; i++) {
        total += count_elements(elements[i].children, elements[i].children_len);
    }
    return total;
}

static uint8_t hover_effect(const Style *a, const Style *b) {
    uint8_t effect = 0;
    if (a->background_color != b->background_color || a->color != b->color || a->border_color != b->border_color) {
        effect |= HOVER_PAINT;
    }
    if (a->z_index != b->z_index) {
        effect |= HOVER_Z;
    }
    if (a->cursor != b->cursor) {
        effect |= HOVER_CURSOR;
    }
    Style rest = *b;
    rest.background_color = a->background_color;
    rest.color = a->color;
    rest.border_color = a->border_color;
    rest.z_index = a->z_index;
    rest.cursor = a->cursor;
    if (memcmp(&rest, a, sizeof(rest)) != 0) {
        effect |= HOVER_LAYOUT;
    }
    return effect;
}

static bool add_elements(Ui *ui, const Element *elements, size_t len, size_t *out, ptrdiff_t parent) {
    for (size_t i = 0; i < len; i++) {
        const Element *e = &elements[i];
        size_t idx = ui->nodes_len++;
        Node *n = &ui->nodes[idx];
        out[i] = idx;
        n->kind = e->kind;
        n->style = e->style;
        n->parent = parent;
        n->end = idx + 1;
        n->has_hover = e->has_hover;
        if (e->has_hover) {
            n->other = e->hover;
            n->hover_effect = hover_effect(&e->style, &e->hover);
        }
        if (e->has_mobile) {
            n->alt = malloc(2 * sizeof(*n->alt));
            if (!n->alt) {
                return false;
            }
            n->alt[0] = e->mobile;
            n->alt[1] = e->has_hover ? e->mobile_hover : e->mobile;
            ui->track = ui->track || e->has_hover;
        }
        if (n->hover_effect) {
            ui->track = true;
        }

        switch (e->kind) {
        case ELEMENT_BUTTON:
            n->on_click = e->button.on_click;
            init_text(ui, n, e->button.text);
            break;
        case ELEMENT_TEXT:
            init_text(ui, n, e->text.text);
            break;
        case ELEMENT_INPUT:
            init_input(ui, n, &e->input);
            break;
        case ELEMENT_VULKAN:
            n->vk = vkview_create(&e->scene);
            n->vk_start = ui_clock();
            n->on_frame = e->scene.on_frame;
            break;
        case ELEMENT_WEBVIEW:
            n->view_id = e->webview.view_id;
            web_attach(&e->webview, ui->web_parent);
            break;
        case ELEMENT_IMAGE:
            if ((n->image = e->image)) {
                n->image->shown++;
            }
            break;
        default:
            if (e->children_len == 0) {
                break;
            }
            n->children = calloc(e->children_len, sizeof(*n->children));
            if (!n->children) {
                return false;
            }
            n->children_len = e->children_len;
            if (!add_elements(ui, e->children, e->children_len, n->children, (ptrdiff_t)idx)) {
                return false;
            }
            n->end = ui->nodes_len;
        }
    }
    return true;
}

// Drawing

static void draw_input(Ui *ui, Node *n) {
    const Style *s = &n->style;
    bool focused = ui->focused >= 0 && &ui->nodes[ui->focused] == n;
    if (focused) {
        input_scroll(ui, n);
    } else {
        n->scroll = 0;
    }
    float line_height = n->font->line_height;
    float left = n->rect.left + n->content.left;
    float top = n->rect.top + n->content.top + (n->content.bottom - n->content.top - line_height) / 2;
    Rect box = { left, n->rect.top + n->content.top, n->rect.left + n->content.right, n->rect.top + n->content.bottom };

    if (n->value_len == 0 && n->placeholder) {
        uint32_t faded = (s->color & ~0xFFu) | ((s->color & 0xFF) / 2);
        bool fits = n->placeholder->width <= box.right - box.left && line_height <= box.bottom - box.top;
        draw_text(ui, n->placeholder, left, top, faded, fits ? NULL : &box);
    } else if (n->text) {
        bool fits = n->scroll <= 0 && n->text->width <= box.right - box.left && line_height <= box.bottom - box.top;
        draw_text(ui, n->text, left - n->scroll, top, s->color, fits ? NULL : &box);
    }
    if (focused && ui->window_active && ui->caret_on) {
        float x = left - n->scroll + caret_x(ui, n, n->caret);
        if (x >= box.left && x <= box.right) {
            draw_box(ui, rect(x, top, x + CARET_WIDTH, top + line_height), (Radii){ 0 }, s->color);
        }
    }
}

static void draw_picture(Ui *ui, Node *n) {
    Rect box = frame_box(n);
    float width = box.right - box.left, height = box.bottom - box.top;
    if (width <= 0 || height <= 0) {
        return;
    }
    // It covers the box; what a box of other proportions leaves out is cut evenly.
    float scale = maxf(width / (float)n->image->width, height / (float)n->image->height);
    float w = (float)n->image->width * scale, h = (float)n->image->height * scale;
    int level = image_level(n->image, NULL, w * ui->scale, h * ui->scale);
    if (level >= 0) {
        float left = box.left + (width - w) / 2, top = box.top + (height - h) / 2;
        draw_image(ui, n->image->bitmaps[level], box, frame_radii(n), rect(left, top, left + w, top + h));
    }
}

static void draw_node(Ui *ui, Node *n) {
    const Style *s = &n->style;
    bool cut = memcmp(&n->seen, &n->rect, sizeof(n->rect)) != 0;
    if (cut) {
        push_clip(ui, n->seen);
    }
    if (visible(s->background_color)) {
        draw_box(ui, n->rect, n->radii, s->background_color);
    }
    if (n->image) {
        draw_picture(ui, n);
    }
    if (n->border_width > 0 && visible(s->border_color)) {
        draw_border(ui, n->rect, n->border_radii, n->border_width, s->border_color);
    }
    if ((n->kind == ELEMENT_BUTTON || n->kind == ELEMENT_TEXT) && n->text && n->text->len > 0 && visible(s->color)) {
        Rect box = { n->rect.left + n->content.left, n->rect.top + n->content.top,
                     n->rect.left + n->content.right, n->rect.top + n->content.bottom };
        float cw = box.right - box.left, ch = box.bottom - box.top;
        float x = box.left, y = box.top;
        if (n->kind == ELEMENT_BUTTON) {
            x += (cw - n->text->width) / 2;
            y += (ch - n->text->height) / 2;
        }
        bool fits = n->text->width <= cw + 0.5f && n->text->height <= ch + 0.5f;
        draw_text(ui, n->text, x, y, s->color, fits ? NULL : &box);
    }
    if (n->kind == ELEMENT_INPUT) {
        draw_input(ui, n);
    }
    if (cut) {
        pop_clip();
    }
    if (n->vk) {
        draw_vulkan(ui, n); // cuts itself
    }
}

// The keyboard focus ring; false when there is none.
static bool nav_ring(const Ui *ui, Rect *ring) {
    if (ui->nav < 0 || ui->nodes[ui->nav].hidden) {
        return false;
    }
    const Rect *r = &ui->nodes[ui->nav].seen;
    *ring = (Rect){ r->left - FOCUS_MARGIN, r->top - FOCUS_MARGIN, r->right + FOCUS_MARGIN, r->bottom + FOCUS_MARGIN };
    return true;
}

static void paint_from(Ui *ui, size_t at, Rect dirty) {
    for (size_t i = at; i < ui->nodes_len; i++) {
        Node *n = &ui->nodes[ui->order[i]];
        if (!n->hidden && overlaps(&n->rect, &dirty)) {
            draw_node(ui, n);
        }
    }
    Rect ring;
    if (nav_ring(ui, &ring)) {
        draw_border(ui, ring, ui->nodes[ui->nav].radii, 3, FOCUS_COLOR);
    }
}

void ui_paint(Ui *ui, Rect dirty) {
    paint_from(ui, 0, dirty);
}

static size_t order_of(const Ui *ui, const Node *n) {
    size_t i = 0;
    while (i < ui->nodes_len && &ui->nodes[ui->order[i]] != n) {
        i++;
    }
    return i;
}

void ui_paint_above(Ui *ui, const Node *n, Rect dirty) {
    paint_from(ui, order_of(ui, n) + 1, dirty);
}

bool ui_covered(const Ui *ui, const Node *n) {
    Rect ring;
    if (nav_ring(ui, &ring) && overlaps(&ring, &n->seen)) {
        return true;
    }
    for (size_t i = order_of(ui, n) + 1; i < ui->nodes_len; i++) {
        const Node *m = &ui->nodes[ui->order[i]];
        if (!m->hidden && m->kind != ELEMENT_WEBVIEW && m->seen.right > n->seen.left &&
            m->seen.left < n->seen.right && m->seen.bottom > n->seen.top && m->seen.top < n->seen.bottom) {
            return true;
        }
    }
    return false;
}

// Pointer

// Whether a point of the node's box is inside its rounded corners.
static bool inside_corners(const Node *n, float x, float y) {
    const Radii *r = &n->radii;
    x -= n->rect.left;
    y -= n->rect.top;
    bool left = x < n->width / 2, top = y < n->height / 2;
    float radius = top ? (left ? r->top_left : r->top_right) : (left ? r->bottom_left : r->bottom_right);
    float dx = radius - (left ? x : n->width - x);
    float dy = radius - (top ? y : n->height - y);
    return dx <= 0 || dy <= 0 || dx * dx + dy * dy <= radius * radius;
}

static ptrdiff_t hit_test(Ui *ui, float x, float y) {
    for (size_t i = ui->nodes_len; i-- > 0;) {
        size_t idx = ui->order[i];
        const Node *n = &ui->nodes[idx];
        if (!n->hidden && x >= n->seen.left && x < n->seen.right && y >= n->seen.top && y < n->seen.bottom &&
            inside_corners(n, x, y)) {
            return (ptrdiff_t)idx;
        }
    }
    return -1;
}

Cursor ui_cursor_at(Ui *ui, float x, float y) {
    for (ptrdiff_t i = hit_test(ui, x, y); i >= 0; i = ui->nodes[i].parent) {
        const Node *n = &ui->nodes[i];
        if (n->style.cursor != CURSOR_AUTO) {
            return n->style.cursor;
        }
        if (n->kind == ELEMENT_INPUT) {
            return CURSOR_TEXT;
        }
    }
    return ui->app_cursor;
}

static uint8_t set_hovered(Ui *ui, size_t idx, bool on) {
    Node *n = &ui->nodes[idx];
    if (!n->hover_effect || n->hovered == on) {
        return 0;
    }
    Style tmp = n->style;
    n->style = n->other;
    n->other = tmp;
    n->hovered = on;
    if (n->font && n->font != font_of(ui, &n->style)) {
        refont(ui, n);
    }
    if (n->hover_effect & (HOVER_PAINT | HOVER_Z)) {
        host_redraw(n->rect);
    }
    return n->hover_effect;
}

static bool in_subtree(const Ui *ui, ptrdiff_t root, ptrdiff_t idx) {
    return idx >= root && (size_t)idx < ui->nodes[root].end;
}

static void set_hot(Ui *ui, ptrdiff_t hot) {
    if (hot == ui->hot) {
        return;
    }
    ptrdiff_t old = ui->hot;
    ui->hot = hot;
    uint8_t effect = 0;
    for (ptrdiff_t i = old; i >= 0 && !in_subtree(ui, i, hot); i = ui->nodes[i].parent) {
        effect |= set_hovered(ui, (size_t)i, false);
    }
    for (ptrdiff_t i = hot; i >= 0 && !in_subtree(ui, i, old); i = ui->nodes[i].parent) {
        effect |= set_hovered(ui, (size_t)i, true);
    }
    if (effect & HOVER_Z) {
        sort_by_z(ui);
    }
    if (effect & HOVER_LAYOUT) {
        relayout(ui);
    }
}

void ui_mouse_move(Ui *ui, float x, float y) {
    ui->pointer_x = x;
    ui->pointer_y = y - ui->scroll_y; // stays put while the page moves under it
    ui->has_pointer = true;
    if (ui->track) {
        set_hot(ui, hit_test(ui, x, y));
    }
}

void ui_mouse_leave(Ui *ui) {
    ui->has_pointer = false;
    set_hot(ui, -1);
}

void ui_scrolled(Ui *ui, float y) {
    ui->scroll_y = y;
    if (ui->has_pointer && ui->track) {
        set_hot(ui, hit_test(ui, ui->pointer_x, ui->pointer_y + y));
    }
    sync_animation(ui);
}

void ui_mouse_down(Ui *ui, float x, float y) {
    if (ui->nav >= 0) {
        ui->nav = -1;
        host_redraw(everything);
    }
    ptrdiff_t hit = hit_test(ui, x, y);
    if (hit >= 0 && ui->nodes[hit].kind == ELEMENT_INPUT) {
        Node *n = &ui->nodes[hit];
        n->caret = input_hit(ui, n, x);
        set_focus(ui, hit);
    } else {
        set_focus(ui, -1);
    }
    if (hit >= 0 && ui->nodes[hit].on_click) {
        ui->pressed = hit;
    }
}

void ui_mouse_up(Ui *ui, float x, float y) {
    ptrdiff_t pressed = ui->pressed;
    if (pressed < 0) {
        return;
    }
    ui->pressed = -1;
    if (hit_test(ui, x, y) == pressed && ui->handler) {
        ui->handler(ui->nodes[pressed].on_click);
    }
}

void ui_cancel_press(Ui *ui) {
    ui->pressed = -1;
}

// Styles of the window

static void apply_app_style(Ui *ui) {
    const Style *s = ui->mobile && ui->app_has_mobile ? &ui->app_mobile : &ui->app_style;
    ui->pad_left = s->padding_left + ui->inset_left;
    ui->pad_top = s->padding_top + ui->inset_top;
    ui->pad_right = s->padding_right + ui->inset_right;
    ui->pad_bottom = s->padding_bottom + ui->inset_bottom;
    ui->app_cursor = s->cursor;
    if (ui->background != s->background_color) {
        ui->background = s->background_color;
        host_background(ui->background);
    }
}

// Swaps every node between its desktop and Mobile styles, keeping what is hovered.
static void set_mobile(Ui *ui, bool mobile) {
    ui->mobile = mobile;
    apply_app_style(ui);
    bool any = false;
    for (size_t i = 0; i < ui->nodes_len; i++) {
        Node *n = &ui->nodes[i];
        if (!n->alt) {
            continue;
        }
        any = true;
        Style normal = n->hovered ? n->other : n->style;
        Style hover = n->hovered ? n->style : n->other;
        Style next = n->alt[0];
        Style next_hover = n->alt[1];
        n->alt[0] = normal;
        n->alt[1] = n->has_hover ? hover : normal;
        n->hover_effect = n->has_hover ? hover_effect(&next, &next_hover) : 0;
        n->hovered = n->hovered && n->hover_effect;
        n->style = n->hovered ? next_hover : next;
        n->other = n->hovered ? next : next_hover;
        if (n->font && n->font != font_of(ui, &n->style)) {
            refont(ui, n);
        }
    }
    if (any) {
        sort_by_z(ui);
    }
}

// Building

static void free_nodes(Ui *ui) {
    for (size_t i = 0; i < ui->nodes_len; i++) {
        Node *n = &ui->nodes[i];
        tl_free(n->text);
        tl_free(n->placeholder);
        frame_free(&n->frame);
        vkview_destroy(n->vk);
        if (n->kind == ELEMENT_WEBVIEW) {
            web_detach(n->view_id);
        }
        if (n->image) {
            n->image->shown--;
        }
        free(n->children);
        free(n->value);
        free(n->alt);
    }
    free(ui->nodes);
    free(ui->order);
    free(ui->roots);
    ui->nodes = NULL;
    ui->order = NULL;
    ui->roots = NULL;
    ui->nodes_len = 0;
    ui->roots_len = 0;
}

// Copies everything it needs out of elements, so the caller may free them afterwards.
static bool build_nodes(Ui *ui, const Element *elements, size_t len) {
    // New nodes hold their desktop styles; layout switches them if the window is narrow.
    ui->mobile = false;
    ui->track = false;
    ui->dirty = true;
    size_t total = count_elements(elements, len);
    if (total == 0) {
        return true;
    }
    ui->nodes = calloc(total, sizeof(*ui->nodes));
    ui->order = calloc(total, sizeof(*ui->order));
    ui->roots = calloc(len, sizeof(*ui->roots));
    if (!ui->nodes || !ui->order || !ui->roots || !add_elements(ui, elements, len, ui->roots, -1)) {
        return false;
    }
    ui->roots_len = len;
    for (size_t i = 0; i < total; i++) {
        ui->order[i] = i;
    }
    sort_by_z(ui);
    return true;
}

Ui *ui_create(const App *app, void *web_parent, float width, float height, float scale, AsyncHandler handler,
              ChangeHandler change) {
    Ui *ui = calloc(1, sizeof(*ui));
    if (!ui) {
        return NULL;
    }
    ui->handler = handler;
    ui->change_handler = change;
    ui->web_parent = web_parent;
    ui->pressed = ui->hot = ui->focused = ui->nav = -1;
    ui->app_style = app->style;
    ui->app_mobile = app->mobile;
    ui->app_has_mobile = app->has_mobile;
    ui->width = width;
    ui->height = height;
    ui->scale = scale;
    ui->background = ~app->style.background_color; // so apply_app_style reports the first one
    apply_app_style(ui);
    text_font(ui, &ui->font);
    if (!build_nodes(ui, app->children, app->children_len)) {
        ui_destroy(ui);
        return NULL;
    }
    return ui;
}

void ui_destroy(Ui *ui) {
    if (!ui) {
        return;
    }
    host_blink(false);
    if (ui->animating) {
        host_animate(false);
    }
    free_nodes(ui);
    images_sweep(true);
    for (Font *f = ui->font.next, *next; f; f = next) {
        next = f->next;
        free(f);
    }
    free(ui);
}

static bool focusable(const Node *n) {
    return !n->hidden && (n->on_click || n->kind == ELEMENT_BUTTON || n->kind == ELEMENT_INPUT);
}

void ui_set_root(Ui *ui, const Element *children, size_t len, bool keep) {
    ptrdiff_t input_rank = -1;
    ptrdiff_t nav_rank = -1;
    size_t caret = 0;
    if (keep) { // remember focus as the rank among inputs or clickables, which survives added elements
        for (ptrdiff_t i = 0, inputs = 0, clicks = 0; i < (ptrdiff_t)ui->nodes_len; i++) {
            const Node *n = &ui->nodes[i];
            if (n->kind == ELEMENT_INPUT) {
                if (i == ui->focused) {
                    input_rank = inputs;
                    caret = n->caret;
                }
                inputs++;
            } else if (n->on_click || n->kind == ELEMENT_BUTTON) {
                if (i == ui->nav) {
                    nav_rank = clicks;
                }
                clicks++;
            }
        }
    }
    // The keyboard stays up when the same page keeps an input focused.
    bool had_input = ui->focused >= 0;
    ui->focused = ui->nav = ui->pressed = ui->hot = -1;
    if (keep && ui->nodes_len > 0 && (ui->reuse = calloc(ui->nodes_len, sizeof(*ui->reuse)))) {
        for (size_t i = 0; i < ui->nodes_len; i++) {
            Node *n = &ui->nodes[i];
            if (n->text && n->text->shaped && (n->kind == ELEMENT_TEXT || n->kind == ELEMENT_BUTTON)) {
                ui->reuse[ui->reuse_len++] = n->text;
                n->text = NULL;
            }
        }
    }
    free_nodes(ui);
    if (!build_nodes(ui, children, len)) {
        free_nodes(ui);
        fprintf(stderr, "gui: out of memory while switching pages\n");
    }
    for (size_t i = 0; i < ui->reuse_len; i++) {
        tl_free(ui->reuse[i]);
    }
    free(ui->reuse);
    ui->reuse = NULL;
    ui->reuse_len = ui->reuse_at = 0;

    for (ptrdiff_t i = 0, inputs = 0, clicks = 0; keep && i < (ptrdiff_t)ui->nodes_len; i++) {
        Node *n = &ui->nodes[i];
        if (n->kind == ELEMENT_INPUT) {
            if (inputs++ == input_rank) {
                n->caret = caret < n->value_len ? caret : n->value_len;
                ui->focused = i;
            }
        } else if ((n->on_click || n->kind == ELEMENT_BUTTON) && clicks++ == nav_rank) {
            ui->nav = i;
        }
    }
    web_sweep();
    images_sweep(false);
    host_layout();
    if (!keep) {
        host_scroll_to(0, false);
    }
    caret_restart(ui);
    if (had_input != (ui->focused >= 0)) {
        host_input_focus(ui->focused >= 0);
    }
    if (ui->focused >= 0) {
        host_input_sync();
    }
}

// The window

void ui_resize(Ui *ui, float width, float height) {
    if (width == ui->width && height == ui->height) {
        return;
    }
    ui->width = width;
    ui->height = height;
    relayout(ui);
    if (ui->focused >= 0) {
        scroll_into_view(ui, ui->focused);
    }
}

void ui_set_insets(Ui *ui, float left, float top, float right, float bottom) {
    if (left == ui->inset_left && top == ui->inset_top && right == ui->inset_right && bottom == ui->inset_bottom) {
        return;
    }
    ui->inset_left = left;
    ui->inset_top = top;
    ui->inset_right = right;
    ui->inset_bottom = bottom;
    apply_app_style(ui);
    relayout(ui);
}

void ui_set_keyboard(Ui *ui, float covered) {
    covered = maxf(covered, 0);
    if (covered == ui->keyboard) {
        return;
    }
    ui->keyboard = covered;
    relayout(ui);
    if (ui->focused >= 0) {
        scroll_into_view(ui, ui->focused);
    }
}

void ui_set_font(Ui *ui, float scale) {
    ui->scale = scale;
    for (Font *f = &ui->font; f; f = f->next) {
        text_font(ui, f);
    }
    for (size_t i = 0; i < ui->nodes_len; i++) {
        if (ui->nodes[i].font) {
            refont(ui, &ui->nodes[i]);
        }
    }
    relayout(ui);
}

void ui_window_focus(Ui *ui, bool focused) {
    ui->window_active = focused;
    caret_restart(ui);
}

void ui_blink(Ui *ui) {
    if (ui->focused >= 0) {
        ui->caret_on = !ui->caret_on;
        host_redraw(ui->nodes[ui->focused].rect);
    }
}

// Keyboard focus: Tab and Shift+Tab walk the buttons and inputs in order, arrows move to the
// nearest one in that direction, Enter or Space clicks and Escape lets go. A keyboard, a TV remote
// and game controllers arrive as these keys.

static float max_scroll(const Ui *ui) {
    return maxf(ui_page_height(ui) - ui->height, 0);
}

static void scroll_into_view(Ui *ui, ptrdiff_t idx) {
    ui_flush(ui);
    const Node *n = &ui->nodes[idx];
    float top = ui->scroll_y + ui->inset_top + VISIBLE_MARGIN;
    float bottom = ui->scroll_y + ui->height - maxf(ui->keyboard, ui->inset_bottom) - VISIBLE_MARGIN;
    float dy = n->rect.top < top ? n->rect.top - top : n->rect.bottom > bottom ? n->rect.bottom - bottom : 0;
    if (n->rect.bottom - n->rect.top > bottom - top && dy > 0) {
        dy = n->rect.top - top; // taller than what shows: its top
    }
    float y = minf(maxf(ui->scroll_y + dy, 0), max_scroll(ui));
    if (y != ui->scroll_y) {
        host_scroll_to(y, true);
    }
}

static void nav_set(Ui *ui, ptrdiff_t idx) {
    if (idx >= 0 && ui->nodes[idx].kind == ELEMENT_INPUT) {
        Node *n = &ui->nodes[idx];
        n->caret = n->value_len;
        ui->nav = -1;
        set_focus(ui, idx);
    } else {
        set_focus(ui, -1);
        ui->nav = idx;
        if (idx >= 0) {
            scroll_into_view(ui, idx);
        }
    }
    host_redraw(everything);
}

static bool nav_tab(Ui *ui, bool back) {
    ptrdiff_t len = (ptrdiff_t)ui->nodes_len;
    ptrdiff_t from = ui->nav >= 0 ? ui->nav : ui->focused;
    for (ptrdiff_t step = 1; step <= len; step++) {
        ptrdiff_t i = from < 0 ? (back ? len - step : step - 1) : ((from + (back ? -step : step)) % len + len) % len;
        if (focusable(&ui->nodes[i])) {
            nav_set(ui, i);
            return true;
        }
    }
    return false;
}

// Moves to the nearest one in that direction; with none, up and down scroll the page.
static void nav_move(Ui *ui, int dx, int dy) {
    const Node *f = &ui->nodes[ui->nav];
    float fx = (f->rect.left + f->rect.right) / 2;
    float fy = (f->rect.top + f->rect.bottom) / 2;
    ptrdiff_t best = -1;
    float best_score = FLT_MAX;
    for (size_t i = 0; i < ui->nodes_len; i++) {
        const Node *n = &ui->nodes[i];
        if ((ptrdiff_t)i == ui->nav || !focusable(n)) {
            continue;
        }
        float ox = (n->rect.left + n->rect.right) / 2 - fx;
        float oy = (n->rect.top + n->rect.bottom) / 2 - fy;
        float along = dx ? ox * dx : oy * dy;
        if (along < 1) {
            continue;
        }
        float score = along + 2 * fabsf(dx ? oy : ox); // prefer what is straight ahead
        if (score < best_score) {
            best_score = score;
            best = (ptrdiff_t)i;
        }
    }
    if (best >= 0) {
        nav_set(ui, best);
    } else if (dy) {
        host_scroll_to(minf(maxf(ui->scroll_y + dy * ui->height / 3, 0), max_scroll(ui)), true);
    }
}

bool ui_nav_start(Ui *ui) {
    if (ui->nav >= 0 || ui->focused >= 0) {
        return false;
    }
    float top = ui->scroll_y + ui->inset_top, bottom = ui->scroll_y + ui->height;
    for (size_t i = 0; i < ui->nodes_len; i++) {
        const Node *n = &ui->nodes[i];
        if (focusable(n) && n->rect.top >= top && n->rect.top < bottom) {
            // An input would raise the keyboard at once, so it only takes focus with Enter or Tab.
            if (n->kind != ELEMENT_INPUT) {
                nav_set(ui, (ptrdiff_t)i);
                return true;
            }
        }
    }
    return nav_tab(ui, false);
}

bool ui_key(Ui *ui, int key, bool shift) {
    if (key == UI_KEY_TAB) {
        return nav_tab(ui, shift);
    }
    if (ui->nav >= 0) {
        switch (key) {
        case UI_KEY_UP:    nav_move(ui, 0, -1); return true;
        case UI_KEY_DOWN:  nav_move(ui, 0, 1);  return true;
        case UI_KEY_LEFT:  nav_move(ui, -1, 0); return true;
        case UI_KEY_RIGHT: nav_move(ui, 1, 0);  return true;
        case UI_KEY_ENTER:
        case UI_KEY_SPACE:
            if (ui->handler && ui->nodes[ui->nav].on_click) {
                ui->handler(ui->nodes[ui->nav].on_click);
            }
            return true;
        case UI_KEY_ESCAPE:
            nav_set(ui, -1);
            return true;
        }
        return false;
    }
    if (ui->focused < 0) {
        return false;
    }
    Node *n = &ui->nodes[ui->focused];
    switch (key) {
    case UI_KEY_LEFT:   input_move(ui, n, prev_pos(ui, n, n->caret)); return true;
    case UI_KEY_RIGHT:  input_move(ui, n, next_pos(ui, n, n->caret)); return true;
    case UI_KEY_HOME:   input_move(ui, n, 0); return true;
    case UI_KEY_END:    input_move(ui, n, n->value_len); return true;
    case UI_KEY_DELETE: input_replace(ui, n, n->caret, next_pos(ui, n, n->caret), "", 0); return true;
    }
    return false;
}

// The focused input

bool ui_input_focused(const Ui *ui) {
    return ui->focused >= 0;
}

const char *ui_input_value(const Ui *ui, size_t *len, size_t *caret) {
    if (ui->focused < 0) {
        *len = *caret = 0;
        return "";
    }
    const Node *n = &ui->nodes[ui->focused];
    *len = n->value_len;
    *caret = n->caret;
    return n->value ? n->value : "";
}

void ui_input_replace(Ui *ui, size_t from, size_t to, const char *text, size_t len) {
    if (ui->focused >= 0) {
        input_replace(ui, &ui->nodes[ui->focused], from, to, text, len);
    }
}

void ui_input_set_caret(Ui *ui, size_t caret) {
    if (ui->focused >= 0) {
        Node *n = &ui->nodes[ui->focused];
        n->caret = caret < n->value_len ? caret : n->value_len;
        caret_restart(ui);
    }
}

size_t ui_input_offset_at(const Ui *ui, float x) {
    return ui->focused >= 0 ? input_hit((Ui *)ui, &ui->nodes[ui->focused], x) : 0;
}

Rect ui_input_caret(Ui *ui, size_t at) {
    if (ui->focused < 0) {
        return (Rect){ 0 };
    }
    Node *n = &ui->nodes[ui->focused];
    input_scroll(ui, n);
    float top = n->rect.top + n->content.top + (n->content.bottom - n->content.top - n->font->line_height) / 2;
    float x = n->rect.left + n->content.left - n->scroll + caret_x(ui, n, at < n->value_len ? at : n->value_len);
    return rect(x, top, x + CARET_WIDTH, top + n->font->line_height);
}

static ptrdiff_t next_input(const Ui *ui) {
    if (ui->focused < 0 || ui->nodes[ui->focused].on_submit) {
        return -1;
    }
    for (size_t i = (size_t)(ui->focused + 1); i < ui->nodes_len; i++) {
        if (ui->nodes[i].kind == ELEMENT_INPUT && !ui->nodes[i].hidden) {
            return (ptrdiff_t)i;
        }
    }
    return -1;
}

bool ui_input_has_next(const Ui *ui) {
    return next_input(ui) >= 0;
}

void ui_input_done(Ui *ui) {
    if (ui->focused < 0) {
        return;
    }
    uintptr_t submit = ui->nodes[ui->focused].on_submit;
    nav_set(ui, next_input(ui));
    if (submit && ui->handler) {
        ui->handler(submit);
    }
}

bool ui_input_at(Ui *ui, float x, float y) {
    ptrdiff_t hit = hit_test(ui, x, y);
    return hit >= 0 && ui->nodes[hit].kind == ELEMENT_INPUT;
}

void ui_blur(Ui *ui) {
    set_focus(ui, -1);
}

// Updates from Go

void ui_set_text(Ui *ui, uintptr_t id, const char *text, size_t len) {
    if (id >= ui->nodes_len || (ui->nodes[id].kind != ELEMENT_TEXT && ui->nodes[id].kind != ELEMENT_BUTTON)) {
        return;
    }
    set_text(&ui->nodes[id], text, len);
    host_layout(); // shape_texts tells whether anything else has to move
}

void ui_set_input(Ui *ui, uintptr_t id, const char *text, size_t len) {
    if (id >= ui->nodes_len || ui->nodes[id].kind != ELEMENT_INPUT) {
        return;
    }
    Node *n = &ui->nodes[id];
    n->value_len = 0;
    if (input_reserve(n, len)) {
        memcpy(n->value, text, len);
        n->value_len = len;
        n->value[len] = 0;
    }
    n->caret = n->value_len;
    input_relayout(n);
    host_layout();
    host_redraw(n->rect);
    if ((ptrdiff_t)id == ui->focused) {
        host_input_sync();
    }
}

void ui_instance(Ui *ui, uint64_t id, int32_t op, const float *position, int32_t animation) {
    for (size_t i = 0; i < ui->nodes_len; i++) {
        if (ui->nodes[i].vk) {
            vkview_instance(ui->nodes[i].vk, id, op, position, animation);
        }
    }
}

bool ui_view_apply(Ui *ui, uint64_t view_id, const Scene *additions) {
    for (size_t i = 0; i < ui->nodes_len; i++) {
        if (ui->nodes[i].vk && vkview_apply(ui->nodes[i].vk, view_id, additions)) {
            return true;
        }
    }
    return false;
}

void ui_set_camera(Ui *ui, uint64_t id, const SceneCamera *camera) {
    for (size_t i = 0; i < ui->nodes_len; i++) {
        if (ui->nodes[i].vk) {
            vkview_set_camera(ui->nodes[i].vk, id, camera);
        }
    }
}
