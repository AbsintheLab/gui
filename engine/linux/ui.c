#include <gtk/gtk.h>
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "engine/linux/ui.h"
#include "engine/shared/image.h"
#include "engine/shared/vulkan/vk.h"
#include "engine/shared/webview/webview.h"

#define INPUT_WIDTH 150.0f
#define VULKAN_WIDTH 300.0f
#define VULKAN_HEIGHT 150.0f
#define WEBVIEW_WIDTH 300.0f
#define WEBVIEW_HEIGHT 150.0f
#define CARET_WIDTH 1.0f
#define FOCUS_COLOR 0x2563ebffu

typedef struct {
    float top_left;
    float top_right;
    float bottom_right;
    float bottom_left;
} Radii;

typedef struct {
    float left;
    float top;
    float right;
    float bottom;
} Rect;

enum {
    HOVER_PAINT  = 1,
    HOVER_LAYOUT = 2,
    HOVER_Z      = 4,
    HOVER_CURSOR = 8,
};

typedef struct {
    ElementKind  kind;
    Style        style;
    Style        other;
    uint8_t      hover_effect;
    bool         hovered;
    bool         has_hover;
    bool         hidden; // Display none, itself or an ancestor, or cut whole by one
    bool         clips;  // a Div whose content does not fit its height, so it cuts it
    Style       *alt; // the other width class's style and hover (Mobile), or NULL
    ptrdiff_t    parent;
    size_t       end;
    uintptr_t    on_click;
    uintptr_t    on_change;
    uintptr_t    on_submit;
    size_t      *children;
    size_t       children_len;
    PangoLayout *text;
    PangoLayout *placeholder;
    float        text_width;
    float        text_height;
    float        text_baseline;
    float        natural_width; // a Text's width on one line
    float        wrap_width;    // the width a Text wraps at, or 0
    char        *value;
    size_t       value_len;
    size_t       value_cap;
    size_t       caret;
    float        scroll;
    float        width;
    float        height;
    float        x;
    float        y;
    Rect         rect;
    Rect         seen; // the part of rect that no ancestor cuts
    Rect         content;
    float        baseline;
    Radii        radii;
    Radii        border_radii;
    float        border_width;
    VkView      *vk;
    cairo_surface_t *frame;
    gint64       vk_start;
    uintptr_t    on_frame;
    uint64_t     view_id;
    Image       *image;
} Node;

// A text layout kept from the previous build of the same page, with its measurements.
typedef struct {
    ElementKind  kind;
    float        font_size;
    int32_t      font_weight;
    PangoLayout *text;
    float        width, height, baseline, natural, wrap;
} Reuse;

struct Ui {
    GtkWidget    *widget;
    GtkIMContext *im;
    bool          im_active;
    cairo_t      *probe;
    AsyncHandler  handler;
    ChangeHandler change_handler;
    uint32_t      background;
    float         pad_left;
    float         pad_top;
    float         pad_right;
    float         pad_bottom;
    Style         app_style;
    Style         app_mobile;
    bool          app_has_mobile;
    bool          mobile; // the nodes hold their Mobile styles
    float         layout_h;
    float         content_h;
    float         scroll_y;
    float         pointer_x;
    float         pointer_y;
    bool          has_pointer;
    float         line_height;
    Node         *nodes;
    size_t       *order;
    size_t        nodes_len;
    size_t       *roots;
    size_t        roots_len;
    ptrdiff_t     pressed;
    ptrdiff_t     hot;
    bool          track;
    bool          app_drag;
    bool          transparent;
    Cursor        app_cursor;
    Cursor        cursor_kind;
    ptrdiff_t     focused;
    ptrdiff_t     nav; // the clickable node keyboard focus is on (Tab, arrows), or -1
    Reuse        *reuse; // layouts a rebuild of the same page can take instead of shaping again
    size_t        reuse_len;
    size_t        reuse_at;
    bool          has_focus;
    bool          caret_on;
    guint         caret_timer;
    guint         vk_tick;
    int32_t       fps;
    gint64        next_frame;
    bool          dirty;
};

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

static void set_color(cairo_t *cr, uint32_t c, float alpha) {
    cairo_set_source_rgba(cr,
                          (double)((c >> 24) & 0xFF) / 255.0,
                          (double)((c >> 16) & 0xFF) / 255.0,
                          (double)((c >> 8) & 0xFF) / 255.0,
                          (double)(c & 0xFF) / 255.0 * alpha);
}

static bool visible(uint32_t c) {
    return (c & 0xFF) != 0;
}

static Rect rect(float left, float top, float right, float bottom) {
    Rect r = { left, top, maxf(left, right), maxf(top, bottom) };
    return r;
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

static void rounded_rect(cairo_t *cr, Rect r, Radii rad) {
    cairo_new_path(cr);
    cairo_move_to(cr, r.left + rad.top_left, r.top);
    cairo_line_to(cr, r.right - rad.top_right, r.top);
    if (rad.top_right > 0) {
        cairo_arc(cr, r.right - rad.top_right, r.top + rad.top_right, rad.top_right, -G_PI / 2, 0);
    }
    cairo_line_to(cr, r.right, r.bottom - rad.bottom_right);
    if (rad.bottom_right > 0) {
        cairo_arc(cr, r.right - rad.bottom_right, r.bottom - rad.bottom_right, rad.bottom_right, 0, G_PI / 2);
    }
    cairo_line_to(cr, r.left + rad.bottom_left, r.bottom);
    if (rad.bottom_left > 0) {
        cairo_arc(cr, r.left + rad.bottom_left, r.bottom - rad.bottom_left, rad.bottom_left, G_PI / 2, G_PI);
    }
    cairo_line_to(cr, r.left, r.top + rad.top_left);
    if (rad.top_left > 0) {
        cairo_arc(cr, r.left + rad.top_left, r.top + rad.top_left, rad.top_left, G_PI, 3 * G_PI / 2);
    }
    cairo_close_path(cr);
}

static bool same_font(const Style *a, const Style *b) {
    return a->font_size == b->font_size && a->font_weight == b->font_weight;
}

// What is not set here is the system's. A size in points grows with the text size picked in Settings.
static void set_font(PangoLayout *layout, const Style *s) {
    PangoFontDescription *font = pango_font_description_new();
    if (s->font_size > 0) {
        pango_font_description_set_size(font, (int)(s->font_size * 0.75f * PANGO_SCALE + 0.5f));
    }
    if (s->font_weight > 0) {
        pango_font_description_set_weight(font, (PangoWeight)s->font_weight);
    }
    pango_layout_set_font_description(layout, font);
    pango_font_description_free(font);
}

static PangoLayout *text_layout(Ui *ui, const Style *s, const char *text, size_t len) {
    // One shared context: a context per layout costs memory and time on every page build.
    PangoLayout *layout = pango_layout_new(gtk_widget_get_pango_context(ui->widget));
    if (s->font_size > 0 || s->font_weight > 0) {
        set_font(layout, s);
    }
    pango_layout_set_text(layout, text ? text : "", text ? (int)len : 0);
    return layout;
}

static void measure_text(PangoLayout *layout, float *width, float *height, float *baseline) {
    PangoRectangle logical;
    pango_layout_get_extents(layout, NULL, &logical);
    *width = (float)logical.width / PANGO_SCALE;
    *height = (float)logical.height / PANGO_SCALE;
    *baseline = (float)pango_layout_get_baseline(layout) / PANGO_SCALE;
}

static void measure_line(Ui *ui, const Style *s, float *height, float *baseline) {
    PangoLayout *probe = text_layout(ui, s, "Ag", 2);
    float width;
    measure_text(probe, &width, height, baseline);
    g_object_unref(probe);
}

static void set_text(Ui *ui, Node *n, const char *text, size_t len) {
    if (n->text) {
        pango_layout_set_text(n->text, text ? text : "", text ? (int)len : 0);
    } else {
        n->text = text_layout(ui, &n->style, text, len);
    }
    if (n->wrap_width > 0) {
        pango_layout_set_width(n->text, -1); // layout wraps it again to the new width
        n->wrap_width = 0;
    }
    measure_text(n->text, &n->text_width, &n->text_height, &n->text_baseline);
    n->natural_width = n->text_width;
}

// Wraps a Text at limit, or keeps it on one line if it fits.
static void wrap_text(Node *n, float limit) {
    float want = limit > 0 && n->natural_width > limit ? limit : 0;
    if (!n->text || want == n->wrap_width) {
        return;
    }
    n->wrap_width = want;
    pango_layout_set_width(n->text, want > 0 ? (int)(want * PANGO_SCALE) : -1);
    measure_text(n->text, &n->text_width, &n->text_height, &n->text_baseline);
}

// Takes a kept layout with the same kind, font and text, looking a few ahead so additions and
// removals keep the rest matched in order.
static bool reuse_text(Ui *ui, Node *n, const char *text) {
    size_t end = ui->reuse_at + 8 < ui->reuse_len ? ui->reuse_at + 8 : ui->reuse_len;
    for (size_t j = ui->reuse_at; j < end; j++) {
        Reuse *r = &ui->reuse[j];
        if (r->text && r->kind == n->kind && r->font_size == n->style.font_size && r->font_weight == n->style.font_weight &&
            strcmp(pango_layout_get_text(r->text), text ? text : "") == 0) {
            n->text = r->text;
            n->text_width = r->width;
            n->text_height = r->height;
            n->text_baseline = r->baseline;
            n->natural_width = r->natural;
            n->wrap_width = r->wrap;
            r->text = NULL;
            ui->reuse_at = j + 1;
            return true;
        }
    }
    return false;
}

static void init_button(Ui *ui, Node *n, const Button *b) {
    n->on_click = b->on_click;
    if (!reuse_text(ui, n, b->text)) {
        set_text(ui, n, b->text, b->text ? strlen(b->text) : 0);
    }
}

static void init_text(Ui *ui, Node *n, const Text *t) {
    if (!reuse_text(ui, n, t->text)) {
        set_text(ui, n, t->text, t->text ? strlen(t->text) : 0);
        pango_layout_set_wrap(n->text, PANGO_WRAP_WORD_CHAR);
    }
}

// Input

static void input_relayout(Ui *ui, Node *n) {
    if (n->text) {
        g_object_unref(n->text);
        n->text = NULL;
    }
    n->text_width = 0;
    if (n->value_len > 0) {
        float height, baseline;
        n->text = text_layout(ui, &n->style, n->value, n->value_len);
        measure_text(n->text, &n->text_width, &height, &baseline);
    }
}

// Measures a node again when a hover or Mobile style with another font took over.
static void refont(Ui *ui, Node *n) {
    if (n->kind == ELEMENT_INPUT) {
        measure_line(ui, &n->style, &n->text_height, &n->text_baseline);
        input_relayout(ui, n);
        if (n->placeholder) {
            set_font(n->placeholder, &n->style);
        }
        return;
    }
    if (n->text) {
        set_font(n->text, &n->style);
        pango_layout_set_width(n->text, -1);
        measure_text(n->text, &n->text_width, &n->text_height, &n->text_baseline);
        n->natural_width = n->text_width;
        n->wrap_width = 0;
    }
}

static void init_input(Ui *ui, Node *n, const Input *in) {
    n->on_change = in->on_change;
    n->on_submit = in->on_submit;
    measure_line(ui, &n->style, &n->text_height, &n->text_baseline);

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
    input_relayout(ui, n);

    if (in->placeholder && in->placeholder[0]) {
        n->placeholder = text_layout(ui, &n->style, in->placeholder, strlen(in->placeholder));
    }
}

static size_t prev_pos(const Node *n, size_t pos) {
    if (pos == 0) {
        return 0;
    }
    const char *p = g_utf8_find_prev_char(n->value, n->value + pos);
    return p ? (size_t)(p - n->value) : 0;
}

static size_t next_pos(const Node *n, size_t pos) {
    if (pos >= n->value_len) {
        return n->value_len;
    }
    size_t next = (size_t)(g_utf8_next_char(n->value + pos) - n->value);
    return next > n->value_len ? n->value_len : next;
}

static float caret_x(const Node *n) {
    if (!n->text || n->caret == 0) {
        return 0;
    }
    PangoRectangle strong;
    pango_layout_get_cursor_pos(n->text, (int)n->caret, &strong, NULL);
    return (float)strong.x / PANGO_SCALE;
}

static void input_scroll(Node *n) {
    float width = n->content.right - n->content.left - CARET_WIDTH;
    if (width <= 0) {
        n->scroll = 0;
        return;
    }
    float x = caret_x(n);
    if (x - n->scroll > width) {
        n->scroll = x - width;
    }
    if (x < n->scroll) {
        n->scroll = x;
    }
    n->scroll = minf(n->scroll, maxf(n->text_width - width, 0));
}

static size_t input_hit(const Node *n, float x) {
    if (!n->text) {
        return 0;
    }
    int index = 0, trailing = 0;
    float local = x - n->rect.left - n->content.left + n->scroll;
    pango_layout_xy_to_index(n->text, (int)(local * PANGO_SCALE), (int)(n->text_height / 2 * PANGO_SCALE),
                             &index, &trailing);
    size_t pos = (size_t)index;
    while (trailing-- > 0) {
        pos = next_pos(n, pos);
    }
    return pos > n->value_len ? n->value_len : pos;
}

static gboolean caret_blink(gpointer data) {
    Ui *ui = data;
    ui->caret_on = !ui->caret_on;
    gtk_widget_queue_draw(ui->widget);
    return G_SOURCE_CONTINUE;
}

static void caret_restart(Ui *ui) {
    ui->caret_on = true;
    if (ui->caret_timer) {
        g_source_remove(ui->caret_timer);
        ui->caret_timer = 0;
    }
    gboolean blink = TRUE;
    gint cycle = 1200;
    g_object_get(gtk_widget_get_settings(ui->widget), "gtk-cursor-blink", &blink, "gtk-cursor-blink-time", &cycle, NULL);
    if (ui->focused >= 0 && ui->has_focus && blink && cycle > 1) {
        ui->caret_timer = g_timeout_add((guint)cycle / 2, caret_blink, ui);
    }
    gtk_widget_queue_draw(ui->widget);
}

static void im_sync(Ui *ui) {
    bool active = ui->has_focus && ui->focused >= 0;
    if (active == ui->im_active) {
        return;
    }
    ui->im_active = active;
    if (active) {
        gtk_im_context_focus_in(ui->im);
    } else {
        gtk_im_context_focus_out(ui->im);
    }
}

static void set_focus(Ui *ui, ptrdiff_t idx) {
    if (idx < 0 && ui->focused < 0) {
        return;
    }
    if (idx != ui->focused) {
        gtk_im_context_reset(ui->im);
    }
    ui->focused = idx;
    im_sync(ui);
    caret_restart(ui);
}

static void input_changed(Ui *ui, Node *n) {
    input_relayout(ui, n);
    if (ui->change_handler && n->on_change) {
        ui->change_handler(n->on_change, n->value);
    }
    caret_restart(ui);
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

static void input_insert(Ui *ui, Node *n, const char *s, size_t len) {
    if (len == 0 || !input_reserve(n, len)) {
        return;
    }
    memmove(n->value + n->caret + len, n->value + n->caret, n->value_len - n->caret + 1);
    memcpy(n->value + n->caret, s, len);
    n->value_len += len;
    n->caret += len;
    input_changed(ui, n);
}

// Drops control characters; UTF-8 continuation bytes are all >= 0x80, so a byte filter is safe.
static void input_insert_text(Ui *ui, Node *n, const char *s) {
    size_t len = strlen(s);
    char *text = malloc(len + 1);
    if (!text) {
        return;
    }
    size_t out = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 0x20 && c != 0x7F) {
            text[out++] = (char)c;
        }
    }
    input_insert(ui, n, text, out);
    free(text);
}

static void input_erase(Ui *ui, Node *n, size_t from, size_t to) {
    if (from >= to) {
        return;
    }
    memmove(n->value + from, n->value + to, n->value_len - to + 1);
    n->value_len -= to - from;
    n->caret = from;
    input_changed(ui, n);
}

static void input_move(Ui *ui, Node *n, size_t caret) {
    n->caret = caret;
    caret_restart(ui);
}

static void input_paste(Ui *ui, Node *n) {
    gchar *text = gtk_clipboard_wait_for_text(gtk_widget_get_clipboard(ui->widget, GDK_SELECTION_CLIPBOARD));
    if (text && g_utf8_validate(text, -1, NULL)) {
        input_insert_text(ui, n, text);
    }
    g_free(text);
}

static void im_commit(GtkIMContext *im, const char *str, gpointer data) {
    (void)im;
    Ui *ui = data;
    if (ui->focused >= 0 && str) {
        input_insert_text(ui, &ui->nodes[ui->focused], str);
    }
}

// Layout

static float content_pref_width(const Ui *ui, const Node *n);

static float pref_width(const Ui *ui, const Node *n) {
    const Style *s = &n->style;
    float width = s->width > 0 ? s->width : content_pref_width(ui, n) + inset_x(s);
    return maxf(clamp_size(width, s->min_width, s->max_width), 0);
}

static float content_pref_width(const Ui *ui, const Node *n) {
    if (n->kind == ELEMENT_INPUT) {
        return INPUT_WIDTH;
    }
    if (n->kind == ELEMENT_VULKAN) {
        return VULKAN_WIDTH;
    }
    if (n->kind == ELEMENT_WEBVIEW) {
        return WEBVIEW_WIDTH;
    }
    if (n->kind == ELEMENT_TEXT) {
        return n->natural_width;
    }
    if (n->kind == ELEMENT_BUTTON) {
        return n->text_width;
    }
    if (n->kind == ELEMENT_IMAGE) {
        if (!n->image) {
            return 0;
        }
        // Its own width, or the one that keeps its proportions at the style's height.
        const Style *s = &n->style;
        float height = s->height > 0 ? s->height : (float)n->image->height + inset_y(s);
        height = clamp_size(height, s->min_height, s->max_height) - inset_y(s);
        return maxf(height, 0) * (float)n->image->width / (float)n->image->height;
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

static void shape_node(Node *n) {
    const Style *s = &n->style;
    float width = n->width;
    float height = n->height;
    float border = minf(maxf(s->border_size, 0), minf(width, height) / 2);

    n->content = rect(border + s->padding_left, border + s->padding_top,
                      width - border - s->padding_right, height - border - s->padding_bottom);
    float content_h = n->content.bottom - n->content.top;

    if (n->kind == ELEMENT_BUTTON || n->kind == ELEMENT_INPUT) {
        n->baseline = n->content.top + (content_h - n->text_height) / 2 + n->text_baseline;
    } else if (n->kind == ELEMENT_TEXT) {
        n->baseline = n->content.top + n->text_baseline;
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

// top is where the node's box starts in the window; only a node that fills the rest of the window's
// height (a WebView without a Height) needs it.
static void size_node(Ui *ui, Node *n, float available, float top) {
    const Style *s = &n->style;

    float width = resolve(s->width, available);
    if (n->kind == ELEMENT_TEXT) {
        float box = width > 0 ? width : available - s->margin_left - s->margin_right;
        float max = resolve(s->max_width, available);
        wrap_text(n, (max > 0 ? minf(box, max) : box) - inset_x(s));
    }
    if (width <= 0) {
        float fill = available - s->margin_left - s->margin_right;
        if (s->display == DISPLAY_BLOCK && n->kind != ELEMENT_IMAGE) {
            width = fill;
        } else if (is_container(n) || n->kind == ELEMENT_IMAGE) {
            width = minf(content_pref_width(ui, n) + inset_x(s), maxf(fill, 0));
        } else {
            width = (n->kind == ELEMENT_TEXT ? n->text_width : content_pref_width(ui, n)) + inset_x(s);
        }
    }
    n->width = maxf(clamp_size(width, resolve(s->min_width, available), resolve(s->max_width, available)), 0);

    float content_h = n->text_height;
    if (is_container(n)) {
        content_h = flow(ui, n->children, n->children_len, maxf(n->width - inset_x(s), 0),
                         top + maxf(s->border_size, 0) + s->padding_top);
    }
    if (n->image) {
        content_h = maxf(n->width - inset_x(s), 0) * (float)n->image->height / (float)n->image->width;
    }
    // Without a Width, a picture's came from its Height and may have been limited, so the height follows it.
    float height = s->height > 0 && (!n->image || s->width != 0) ? s->height : content_h + inset_y(s);
    if (n->kind == ELEMENT_WEBVIEW && s->height <= 0) {
        height = maxf(ui->layout_h - top - s->margin_bottom - ui->pad_bottom, height);
    }
    n->height = maxf(clamp_size(height, s->min_height, s->max_height), 0);
    n->clips = is_container(n) && content_h + inset_y(s) > n->height + 0.01f;

    shape_node(n);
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
    if (n->clips) { // shortcut: a straight cut inside the border, clip to a path if BorderRadius must round it
        float border = n->border_width;
        clip = overlap(clip, rect(left + border, top + border, n->rect.right - border, n->rect.bottom - border));
    }
    for (size_t i = 0; i < n->children_len; i++) {
        Node *c = &ui->nodes[n->children[i]];
        place_node(ui, c, n->rect.left + n->content.left + c->x, n->rect.top + n->content.top + c->y, clip, hidden);
    }
}

static int webview_px(float logical) {
    return (int)(logical < 0 ? logical - 0.5f : logical + 0.5f);
}

// A browser is a widget of its own, so it sits at the pixels of its content box. Both edges are
// rounded rather than the size, so neighbouring boxes still touch.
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
        Rect box = overlap(n->seen, rect(n->rect.left + n->content.left, n->rect.top + n->content.top,
                                         n->rect.left + n->content.right, n->rect.top + n->content.bottom));
        int left = webview_px(box.left);
        int top = webview_px(box.top);
        int right = webview_px(box.right);
        int bottom = webview_px(box.bottom);
        web_place(n->view_id, left, top, right - left, bottom - top);
    }
}

static void set_mobile(Ui *ui, bool mobile);

// Places the top-level nodes at the current scroll, which it first keeps inside the content.
static void place_roots(Ui *ui) {
    ui->scroll_y = minf(maxf(ui->scroll_y, 0), maxf(ui->content_h - ui->layout_h, 0));
    for (size_t i = 0; i < ui->roots_len; i++) {
        Node *n = &ui->nodes[ui->roots[i]];
        place_node(ui, n, ui->pad_left + n->x, ui->pad_top + n->y - ui->scroll_y,
                   rect(-FLT_MAX, -FLT_MAX, FLT_MAX, FLT_MAX), false);
    }
    place_webviews(ui);
}

static void layout(Ui *ui, float client_width, float client_height) {
    if ((client_width <= GUI_MOBILE_WIDTH) != ui->mobile) {
        set_mobile(ui, !ui->mobile);
    }
    ui->layout_h = client_height;
    float available = maxf(client_width - ui->pad_left - ui->pad_right, 0);
    ui->content_h = ui->pad_top + flow(ui, ui->roots, ui->roots_len, available, ui->pad_top) + ui->pad_bottom;
    place_roots(ui);
}

static float client_width(Ui *ui) {
    return (float)gtk_widget_get_allocated_width(ui->widget);
}

static float client_height(Ui *ui) {
    return (float)gtk_widget_get_allocated_height(ui->widget);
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
        if (n->hover_effect || n->style.cursor != CURSOR_AUTO || n->kind == ELEMENT_INPUT) {
            ui->track = true;
        }

        if (e->kind == ELEMENT_BUTTON) {
            init_button(ui, n, &e->button);
            continue;
        }
        if (e->kind == ELEMENT_INPUT) {
            init_input(ui, n, &e->input);
            continue;
        }
        if (e->kind == ELEMENT_TEXT) {
            init_text(ui, n, &e->text);
            continue;
        }
        if (e->kind == ELEMENT_VULKAN) {
            n->text_height = VULKAN_HEIGHT;
            n->vk = vkview_create(&e->scene);
            n->vk_start = g_get_monotonic_time();
            n->on_frame = e->scene.on_frame;
            continue;
        }
        if (e->kind == ELEMENT_WEBVIEW) {
            n->text_height = WEBVIEW_HEIGHT;
            n->view_id = e->webview.view_id;
            web_attach(&e->webview, ui->widget);
            continue;
        }
        if (e->kind == ELEMENT_IMAGE) {
            if ((n->image = e->image)) {
                n->image->shown++;
            }
            continue;
        }
        if (e->children_len > 0) {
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

static void draw_input(Ui *ui, cairo_t *cr, Node *n) {
    const Style *s = &n->style;
    float text_top = n->content.top + ((n->content.bottom - n->content.top) - n->text_height) / 2;
    bool focused = ui->focused >= 0 && &ui->nodes[ui->focused] == n;

    if (focused) {
        input_scroll(n);
    } else {
        n->scroll = 0;
    }
    cairo_save(cr);
    cairo_rectangle(cr, n->content.left, n->content.top,
                    n->content.right - n->content.left, n->content.bottom - n->content.top);
    cairo_clip(cr);

    if (n->value_len == 0 && n->placeholder && visible(s->color)) {
        set_color(cr, s->color, 0.5f);
        cairo_move_to(cr, n->content.left, text_top);
        pango_cairo_show_layout(cr, n->placeholder);
    } else if (n->text && visible(s->color)) {
        set_color(cr, s->color, 1);
        cairo_move_to(cr, n->content.left - n->scroll, text_top);
        pango_cairo_show_layout(cr, n->text);
    }

    if (focused) {
        float x = n->content.left - n->scroll + caret_x(n);
        GdkRectangle area = {
            (int)(n->rect.left + x), (int)(n->rect.top + text_top), (int)CARET_WIDTH, (int)n->text_height,
        };
        gtk_im_context_set_cursor_location(ui->im, &area);
        if (ui->has_focus && ui->caret_on) {
            set_color(cr, s->color, 1);
            cairo_rectangle(cr, x, text_top, CARET_WIDTH, n->text_height);
            cairo_fill(cr);
        }
    }

    cairo_restore(cr);
}

static void draw_vulkan(Ui *ui, cairo_t *cr, Node *n) {
    float cw = n->content.right - n->content.left;
    float ch = n->content.bottom - n->content.top;
    int scale = gtk_widget_get_scale_factor(ui->widget);
    int pw = (int)(cw * (float)scale + 0.5f);
    int ph = (int)(ch * (float)scale + 0.5f);
    if (!n->vk || pw <= 0 || ph <= 0) {
        return;
    }
    if (!n->frame || cairo_image_surface_get_width(n->frame) != pw || cairo_image_surface_get_height(n->frame) != ph) {
        if (n->frame) {
            cairo_surface_destroy(n->frame);
        }
        n->frame = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
        cairo_surface_set_device_scale(n->frame, scale, scale);
    }
    if (cairo_surface_status(n->frame) != CAIRO_STATUS_SUCCESS) {
        return;
    }
    cairo_surface_flush(n->frame);
    double seconds = (double)(g_get_monotonic_time() - n->vk_start) / G_USEC_PER_SEC;
    if (!vkview_render(n->vk, pw, ph, seconds, n->style.background_color, cairo_image_surface_get_data(n->frame),
                       cairo_image_surface_get_stride(n->frame))) {
        return;
    }
    cairo_surface_mark_dirty(n->frame);
    if (n->on_frame && ui->handler) {
        ui->handler(n->on_frame);
    }

    // Clip to the rounded shape too, so BorderRadius works on the 3D view.
    rounded_rect(cr, rect(0, 0, n->width, n->height), n->radii);
    cairo_clip(cr);
    cairo_rectangle(cr, n->content.left, n->content.top, cw, ch);
    cairo_clip(cr);
    cairo_set_source_surface(cr, n->frame, n->content.left, n->content.top);
    cairo_paint(cr);
}

void *image_create(void *target, const uint8_t *pixels, int width, int height) {
    (void)target;
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return NULL;
    }
    cairo_surface_flush(surface);
    memcpy(cairo_image_surface_get_data(surface), pixels, (size_t)width * height * 4); // its rows have no padding
    cairo_surface_mark_dirty(surface);
    return surface;
}

void image_release(void *bitmap) {
    cairo_surface_destroy(bitmap);
}

// Rounded to whole pixels, so a picture shown at its own size stays sharp.
static float snap(float v, float scale) {
    return floorf(v * scale + 0.5f) / scale;
}

static void draw_image(Ui *ui, cairo_t *cr, Node *n) {
    float dpi = (float)gtk_widget_get_scale_factor(ui->widget);
    float iw = (float)n->image->width, ih = (float)n->image->height;
    Rect box = {
        snap(n->rect.left + n->content.left, dpi) - n->rect.left, snap(n->rect.top + n->content.top, dpi) - n->rect.top,
        snap(n->rect.left + n->content.right, dpi) - n->rect.left, snap(n->rect.top + n->content.bottom, dpi) - n->rect.top,
    };
    float width = box.right - box.left, height = box.bottom - box.top;
    if (width <= 0 || height <= 0) {
        return;
    }
    // It covers the box; what a box of other proportions leaves out is cut evenly.
    float scale = maxf(width / iw, height / ih);
    int level = image_level(n->image, NULL, iw * scale * dpi, ih * scale * dpi);
    if (level < 0) {
        return;
    }
    float left = n->content.left, top = n->content.top;
    float right = n->width - n->content.right, bottom = n->height - n->content.bottom;
    rounded_rect(cr, box, fit_radii((Radii){
        n->radii.top_left - maxf(left, top), n->radii.top_right - maxf(right, top),
        n->radii.bottom_right - maxf(right, bottom), n->radii.bottom_left - maxf(left, bottom),
    }, width, height));
    cairo_save(cr);
    cairo_translate(cr, box.left + (width - iw * scale) / 2, box.top + (height - ih * scale) / 2);
    cairo_scale(cr, iw * scale / (float)(n->image->width >> level), ih * scale / (float)(n->image->height >> level));
    cairo_set_source_surface(cr, n->image->bitmaps[level], 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
    cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
    cairo_fill(cr);
    cairo_restore(cr);
}

static void draw_node(Ui *ui, cairo_t *cr, Node *n) {
    const Style *s = &n->style;

    cairo_save(cr);
    if (memcmp(&n->seen, &n->rect, sizeof(n->rect)) != 0) {
        cairo_rectangle(cr, n->seen.left, n->seen.top, n->seen.right - n->seen.left, n->seen.bottom - n->seen.top);
        cairo_clip(cr);
    }
    cairo_translate(cr, n->rect.left, n->rect.top);

    if (visible(s->background_color)) {
        rounded_rect(cr, rect(0, 0, n->width, n->height), n->radii);
        set_color(cr, s->background_color, 1);
        cairo_fill(cr);
    }
    if (n->image) {
        draw_image(ui, cr, n);
    }
    if (n->border_width > 0 && visible(s->border_color)) {
        float half = n->border_width / 2;
        rounded_rect(cr, rect(half, half, n->width - half, n->height - half), n->border_radii);
        set_color(cr, s->border_color, 1);
        cairo_set_line_width(cr, n->border_width);
        cairo_stroke(cr);
    }
    if ((n->kind == ELEMENT_BUTTON || n->kind == ELEMENT_TEXT) && n->text && visible(s->color)) {
        float cw = n->content.right - n->content.left;
        float ch = n->content.bottom - n->content.top;
        float x = n->content.left;
        float y = n->content.top;
        if (n->kind == ELEMENT_BUTTON) {
            x += (cw - n->text_width) / 2;
            y += (ch - n->text_height) / 2;
        }
        cairo_rectangle(cr, n->content.left, n->content.top, cw, ch);
        cairo_clip(cr);
        set_color(cr, s->color, 1);
        cairo_move_to(cr, x, y);
        pango_cairo_show_layout(cr, n->text);
    }
    if (n->kind == ELEMENT_INPUT) {
        draw_input(ui, cr, n);
    }
    if (n->kind == ELEMENT_VULKAN) {
        draw_vulkan(ui, cr, n);
    }
    cairo_restore(cr);
}

static ptrdiff_t hit_test(Ui *ui, float x, float y) {
    for (size_t i = ui->nodes_len; i-- > 0;) {
        size_t idx = ui->order[i];
        const Node *n = &ui->nodes[idx];
        if (n->hidden || x < n->seen.left || x >= n->seen.right || y < n->seen.top || y >= n->seen.bottom) {
            continue;
        }
        if (n->radii.top_left <= 0 && n->radii.top_right <= 0 && n->radii.bottom_left <= 0 && n->radii.bottom_right <= 0) {
            return (ptrdiff_t)idx;
        }
        rounded_rect(ui->probe, rect(0, 0, n->width, n->height), n->radii);
        if (cairo_in_fill(ui->probe, x - n->rect.left, y - n->rect.top)) {
            return (ptrdiff_t)idx;
        }
    }
    return -1;
}

// Whether a press here moves the window: the nearest element that answers to the mouse wins.
static bool drag_hit(const Ui *ui, ptrdiff_t hit) {
    for (ptrdiff_t i = hit; i >= 0; i = ui->nodes[i].parent) {
        const Node *n = &ui->nodes[i];
        if (n->on_click || n->kind == ELEMENT_INPUT || n->kind == ELEMENT_BUTTON) {
            return false;
        }
        if (n->style.drag) {
            return true;
        }
    }
    return ui->app_drag;
}

static Cursor cursor_at(const Ui *ui, ptrdiff_t idx) {
    for (ptrdiff_t i = idx; i >= 0; i = ui->nodes[i].parent) {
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

static const char *cursor_name(Cursor c) {
    switch (c) {
    case CURSOR_AUTO:
    case CURSOR_DEFAULT:     return NULL;
    case CURSOR_POINTER:     return "pointer";
    case CURSOR_TEXT:        return "text";
    case CURSOR_MOVE:        return "move";
    case CURSOR_NOT_ALLOWED: return "not-allowed";
    case CURSOR_WAIT:        return "wait";
    case CURSOR_PROGRESS:    return "progress";
    case CURSOR_CROSSHAIR:   return "crosshair";
    case CURSOR_HELP:        return "help";
    case CURSOR_EW_RESIZE:   return "ew-resize";
    case CURSOR_NS_RESIZE:   return "ns-resize";
    case CURSOR_NWSE_RESIZE: return "nwse-resize";
    case CURSOR_NESW_RESIZE: return "nesw-resize";
    case CURSOR_NONE:        return "none";
    }
    return NULL;
}

static void apply_cursor(Ui *ui) {
    GdkWindow *window = gtk_widget_get_window(ui->widget);
    if (!window) {
        return;
    }
    const char *name = cursor_name(ui->cursor_kind);
    GdkCursor *cursor = name ? gdk_cursor_new_from_name(gdk_window_get_display(window), name) : NULL;
    gdk_window_set_cursor(window, cursor);
    if (cursor) {
        g_object_unref(cursor);
    }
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
    if (!same_font(&n->style, &n->other)) {
        refont(ui, n);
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
        ui->dirty = true;
    }
    if (effect & (HOVER_PAINT | HOVER_LAYOUT | HOVER_Z)) {
        gtk_widget_queue_draw(ui->widget);
    }

    Cursor c = cursor_at(ui, hot);
    if (c != ui->cursor_kind) {
        ui->cursor_kind = c;
        apply_cursor(ui);
    }
}

static void apply_app_style(Ui *ui, const Style *s) {
    ui->background = s->background_color;
    ui->pad_left = s->padding_left;
    ui->pad_top = s->padding_top;
    ui->pad_right = s->padding_right;
    ui->pad_bottom = s->padding_bottom;
    ui->app_cursor = s->cursor;
    ui->app_drag = s->drag != 0;
}

// Swaps every node between its desktop and Mobile styles, keeping what is hovered.
static void set_mobile(Ui *ui, bool mobile) {
    ui->mobile = mobile;
    apply_app_style(ui, mobile && ui->app_has_mobile ? &ui->app_mobile : &ui->app_style);
    bool any = false;
    for (size_t i = 0; i < ui->nodes_len; i++) {
        Node *n = &ui->nodes[i];
        if (!n->alt) {
            continue;
        }
        any = true;
        Style shown = n->style;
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
        if (!same_font(&n->style, &shown)) {
            refont(ui, n);
        }
    }
    if (any) {
        sort_by_z(ui);
    }
    Cursor c = cursor_at(ui, ui->hot);
    if (c != ui->cursor_kind) {
        ui->cursor_kind = c;
        apply_cursor(ui);
    }
}

static void free_nodes(Ui *ui) {
    for (size_t i = 0; i < ui->nodes_len; i++) {
        Node *n = &ui->nodes[i];
        if (n->text) {
            g_object_unref(n->text);
        }
        if (n->placeholder) {
            g_object_unref(n->placeholder);
        }
        if (n->frame) {
            cairo_surface_destroy(n->frame);
        }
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

// Redraws on display frames, skipping some when the app caps its FPS.
static gboolean vulkan_tick(GtkWidget *widget, GdkFrameClock *clock, gpointer data) {
    Ui *ui = data;
    if (ui->fps > 0) {
        gint64 now = gdk_frame_clock_get_frame_time(clock);
        gint64 interval = G_USEC_PER_SEC / ui->fps;
        if (now < ui->next_frame - 1000) {
            return G_SOURCE_CONTINUE;
        }
        // Keep a steady cadence, but resync after a stall instead of bursting to catch up.
        ui->next_frame = ui->next_frame + interval < now - interval ? now + interval : ui->next_frame + interval;
    }
    gtk_widget_queue_draw(widget);
    return G_SOURCE_CONTINUE;
}

// Vulkan views animate, so redraw on every frame while one is on screen.
static void sync_vulkan_tick(Ui *ui) {
    bool any = false;
    for (size_t i = 0; i < ui->nodes_len && !any; i++) {
        any = ui->nodes[i].vk != NULL;
    }
    if (any && !ui->vk_tick) {
        ui->vk_tick = gtk_widget_add_tick_callback(ui->widget, vulkan_tick, ui, NULL);
    } else if (!any && ui->vk_tick) {
        gtk_widget_remove_tick_callback(ui->widget, ui->vk_tick);
        ui->vk_tick = 0;
    }
}

// Copies everything it needs out of elements, so the caller may free them afterwards.
static bool build_nodes(Ui *ui, const Element *elements, size_t len) {
    // New nodes hold their desktop styles; layout switches them if the window is narrow.
    ui->mobile = false;
    apply_app_style(ui, &ui->app_style);
    ui->scroll_y = 0;
    ui->track = ui->app_cursor != CURSOR_AUTO || (ui->app_has_mobile && ui->app_mobile.cursor != CURSOR_AUTO);
    size_t total = count_elements(elements, len);
    if (total > 0) {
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
        layout(ui, client_width(ui), client_height(ui));
    }
    ui->cursor_kind = cursor_at(ui, -1);
    sync_vulkan_tick(ui);
    return true;
}

Ui *ui_create(GtkWidget *widget, const App *app, AsyncHandler handler, ChangeHandler change_handler) {
    Ui *ui = calloc(1, sizeof(*ui));
    if (!ui) {
        return NULL;
    }
    ui->widget = widget;
    ui->handler = handler;
    ui->change_handler = change_handler;
    ui->pressed = -1;
    ui->hot = -1;
    ui->focused = -1;
    ui->nav = -1;
    ui->app_style = app->style;
    ui->app_mobile = app->mobile;
    ui->app_has_mobile = app->has_mobile;
    apply_app_style(ui, &ui->app_style);

    ui->im = gtk_im_multicontext_new();
    g_signal_connect(ui->im, "commit", G_CALLBACK(im_commit), ui);

    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_A8, 1, 1);
    ui->probe = cairo_create(surface);
    cairo_surface_destroy(surface);

    float baseline;
    measure_line(ui, &(Style){ 0 }, &ui->line_height, &baseline);

    ui->transparent = app->transparent;
    ui->fps = app->fps > 0 ? app->fps : 0;
    if (!build_nodes(ui, app->children, app->children_len)) {
        ui_destroy(ui);
        return NULL;
    }
    return ui;
}

static bool focusable(const Node *n);

void ui_set_root(Ui *ui, const Element *children, size_t len, bool keep) {
    float scroll = ui->scroll_y;
    ptrdiff_t input_rank = -1;
    ptrdiff_t nav_rank = -1;
    size_t caret = 0;
    if (keep) { // remember focus as the rank among inputs or clickables, which survives added elements
        for (ptrdiff_t i = 0, inputs = 0, clicks = 0; i < (ptrdiff_t)ui->nodes_len; i++) {
            const Node *n = &ui->nodes[i];
            if (!focusable(n)) {
                continue;
            }
            if (i == ui->focused) {
                input_rank = inputs;
                caret = n->caret;
            }
            if (i == ui->nav) {
                nav_rank = clicks;
            }
            if (n->kind == ELEMENT_INPUT) {
                inputs++;
            } else {
                clicks++;
            }
        }
    }
    set_focus(ui, -1);
    ui->nav = -1;
    ui->pressed = -1;
    ui->hot = -1;
    if (keep && ui->nodes_len > 0 && (ui->reuse = calloc(ui->nodes_len, sizeof(*ui->reuse)))) {
        for (size_t i = 0; i < ui->nodes_len; i++) {
            Node *n = &ui->nodes[i];
            if (n->text && (n->kind == ELEMENT_TEXT || n->kind == ELEMENT_BUTTON)) {
                ui->reuse[ui->reuse_len++] = (Reuse){ n->kind, n->style.font_size, n->style.font_weight, n->text,
                                                      n->text_width, n->text_height, n->text_baseline,
                                                      n->natural_width, n->wrap_width };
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
        if (ui->reuse[i].text) {
            g_object_unref(ui->reuse[i].text);
        }
    }
    free(ui->reuse);
    ui->reuse = NULL;
    ui->reuse_len = ui->reuse_at = 0;
    if (keep) {
        ui->scroll_y = scroll;
        place_roots(ui);
        for (ptrdiff_t i = 0, inputs = 0, clicks = 0; i < (ptrdiff_t)ui->nodes_len; i++) {
            Node *n = &ui->nodes[i];
            if (!focusable(n)) {
                continue;
            }
            if (n->kind == ELEMENT_INPUT) {
                if (inputs++ == input_rank) {
                    n->caret = caret < n->value_len ? caret : n->value_len;
                    set_focus(ui, i);
                }
            } else if (clicks++ == nav_rank) {
                ui->nav = i;
            }
        }
    }
    web_sweep();
    images_sweep(false);
    apply_cursor(ui);
    gtk_widget_queue_draw(ui->widget);
}

void ui_destroy(Ui *ui) {
    if (!ui) {
        return;
    }
    if (ui->caret_timer) {
        g_source_remove(ui->caret_timer);
    }
    free_nodes(ui);
    images_sweep(true);

    if (ui->im) {
        gtk_im_context_set_client_window(ui->im, NULL);
        g_object_unref(ui->im);
    }
    if (ui->probe) {
        cairo_destroy(ui->probe);
    }
    free(ui);
}

void ui_realize(Ui *ui) {
    gtk_im_context_set_client_window(ui->im, gtk_widget_get_window(ui->widget));
    apply_cursor(ui);
}

void ui_paint(Ui *ui, cairo_t *cr) {
    if (ui->dirty) {
        ui->dirty = false;
        layout(ui, client_width(ui), client_height(ui));
    }
    // The window's theme background is already painted below; blend the app color over it.
    // A transparent window has no theme background, so the app color replaces what was there.
    if (ui->transparent) {
        cairo_save(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
        set_color(cr, ui->background, 1);
        cairo_paint(cr);
        cairo_restore(cr);
    } else if (visible(ui->background)) {
        set_color(cr, ui->background, 1);
        cairo_paint(cr);
    }
    double cx1, cy1, cx2, cy2;
    cairo_clip_extents(cr, &cx1, &cy1, &cx2, &cy2);
    for (size_t i = 0; i < ui->nodes_len; i++) {
        Node *n = &ui->nodes[ui->order[i]];
        if (n->hidden) {
            continue;
        }
        if (n->kind != ELEMENT_VULKAN &&
            (n->rect.right < cx1 || n->rect.left > cx2 || n->rect.bottom < cy1 || n->rect.top > cy2)) {
            continue;
        }
        draw_node(ui, cr, n);
    }
    if (ui->nav >= 0 && !ui->nodes[ui->nav].hidden) {
        const Node *n = &ui->nodes[ui->nav];
        cairo_save(cr);
        rounded_rect(cr, rect(n->seen.left - 2.5f, n->seen.top - 2.5f, n->seen.right + 2.5f, n->seen.bottom + 2.5f), n->radii);
        set_color(cr, FOCUS_COLOR, 1);
        cairo_set_line_width(cr, 3);
        cairo_stroke(cr);
        cairo_restore(cr);
    }
}

void ui_resize(Ui *ui, int width, int height) {
    layout(ui, (float)width, (float)height);
}

bool ui_drag_at(Ui *ui, float x, float y) {
    return drag_hit(ui, hit_test(ui, x, y));
}

void ui_mouse_down(Ui *ui, float x, float y) {
    if (ui->nav >= 0) {
        ui->nav = -1;
        gtk_widget_queue_draw(ui->widget);
    }
    ptrdiff_t hit = hit_test(ui, x, y);
    if (hit >= 0 && ui->nodes[hit].kind == ELEMENT_INPUT) {
        Node *n = &ui->nodes[hit];
        n->caret = input_hit(n, x);
        set_focus(ui, hit);
    } else {
        set_focus(ui, -1);
    }

    if (hit < 0 || !ui->nodes[hit].on_click) {
        return;
    }
    ui->pressed = hit;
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

void ui_set_text(Ui *ui, uintptr_t id, const char *text, size_t len) {
    if (id >= ui->nodes_len || (ui->nodes[id].kind != ELEMENT_TEXT && ui->nodes[id].kind != ELEMENT_BUTTON)) {
        return;
    }
    Node *n = &ui->nodes[id];
    float width = n->text_width;
    float height = n->text_height;
    set_text(ui, n, text, len);
    if (n->text_width != width || n->text_height != height) {
        ui->dirty = true;
    } else {
        shape_node(n);
    }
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
    input_relayout(ui, n);
    ui->dirty = true;
}

// Keyboard focus: Tab and Shift+Tab walk the buttons and inputs in order, arrows move to the
// nearest one in that direction, Enter or Space clicks and Escape lets go. TV remotes and watch
// buttons arrive as these keys.

static bool focusable(const Node *n) {
    return !n->hidden && (n->on_click || n->kind == ELEMENT_BUTTON || n->kind == ELEMENT_INPUT);
}

static void nav_set(Ui *ui, ptrdiff_t idx) {
    if (idx >= 0 && ui->nodes[idx].kind == ELEMENT_INPUT) {
        Node *n = &ui->nodes[idx];
        n->caret = n->value_len;
        set_focus(ui, idx);
        ui->nav = -1;
    } else {
        set_focus(ui, -1);
        ui->nav = idx;
    }
    if (idx >= 0) { // scroll it into view
        const Node *n = &ui->nodes[idx];
        float dy = n->rect.top < 0 ? n->rect.top - 8 : n->rect.bottom > ui->layout_h ? n->rect.bottom - ui->layout_h + 8 : 0;
        if (dy != 0) {
            ui->scroll_y += dy;
            place_roots(ui);
        }
    }
    gtk_widget_queue_draw(ui->widget);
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
    }
}

static bool nav_key(Ui *ui, guint key, guint state) {
    if (key == GDK_KEY_Tab || key == GDK_KEY_ISO_Left_Tab || key == GDK_KEY_KP_Tab) {
        return nav_tab(ui, key == GDK_KEY_ISO_Left_Tab || (state & GDK_SHIFT_MASK));
    }
    if (ui->nav < 0) {
        return false;
    }
    switch (key) {
    case GDK_KEY_Up:    case GDK_KEY_KP_Up:    nav_move(ui, 0, -1); return true;
    case GDK_KEY_Down:  case GDK_KEY_KP_Down:  nav_move(ui, 0, 1);  return true;
    case GDK_KEY_Left:  case GDK_KEY_KP_Left:  nav_move(ui, -1, 0); return true;
    case GDK_KEY_Right: case GDK_KEY_KP_Right: nav_move(ui, 1, 0);  return true;
    case GDK_KEY_Return: case GDK_KEY_KP_Enter: case GDK_KEY_space: case GDK_KEY_KP_Space:
        if (ui->handler && ui->nodes[ui->nav].on_click) {
            ui->handler(ui->nodes[ui->nav].on_click);
        }
        return true;
    case GDK_KEY_Escape:
        nav_set(ui, -1);
        return true;
    }
    return false;
}

bool ui_key_press(Ui *ui, GdkEventKey *e) {
    if (nav_key(ui, e->keyval, e->state)) {
        return true;
    }
    if (ui->focused < 0) {
        return false;
    }
    Node *n = &ui->nodes[ui->focused];
    if ((e->state & GDK_CONTROL_MASK) && gdk_keyval_to_lower(e->keyval) == GDK_KEY_v) {
        input_paste(ui, n);
        return true;
    }
    if (gtk_im_context_filter_keypress(ui->im, e)) {
        return true;
    }
    switch (e->keyval) {
    case GDK_KEY_BackSpace:
        input_erase(ui, n, prev_pos(n, n->caret), n->caret);
        return true;
    case GDK_KEY_Left:
    case GDK_KEY_KP_Left:
        input_move(ui, n, prev_pos(n, n->caret));
        return true;
    case GDK_KEY_Right:
    case GDK_KEY_KP_Right:
        input_move(ui, n, next_pos(n, n->caret));
        return true;
    case GDK_KEY_Home:
    case GDK_KEY_KP_Home:
        input_move(ui, n, 0);
        return true;
    case GDK_KEY_End:
    case GDK_KEY_KP_End:
        input_move(ui, n, n->value_len);
        return true;
    case GDK_KEY_Delete:
    case GDK_KEY_KP_Delete:
        input_erase(ui, n, n->caret, next_pos(n, n->caret));
        return true;
    case GDK_KEY_Return:
    case GDK_KEY_KP_Enter:
        if (ui->handler && n->on_submit) {
            ui->handler(n->on_submit);
        }
        return true;
    }
    return false;
}

bool ui_key_release(Ui *ui, GdkEventKey *e) {
    return ui->focused >= 0 && gtk_im_context_filter_keypress(ui->im, e);
}

void ui_window_focus(Ui *ui, bool focused) {
    ui->has_focus = focused;
    im_sync(ui);
    caret_restart(ui);
}

void ui_mouse_move(Ui *ui, float x, float y) {
    ui->pointer_x = x;
    ui->pointer_y = y;
    ui->has_pointer = true;
    if (!ui->track) {
        return;
    }
    set_hot(ui, hit_test(ui, x, y));
}

void ui_mouse_leave(Ui *ui) {
    ui->has_pointer = false;
    set_hot(ui, -1);
}

bool ui_scroll(Ui *ui, double notches) {
    float before = ui->scroll_y;
    ui->scroll_y += (float)notches * ui->line_height * 3;
    place_roots(ui);
    if (ui->scroll_y == before) {
        return false;
    }
    if (ui->has_pointer && ui->track) {
        set_hot(ui, hit_test(ui, ui->pointer_x, ui->pointer_y));
    }
    gtk_widget_queue_draw(ui->widget);
    return true;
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

bool ui_input_focused(Ui *ui) {
    return ui->focused >= 0;
}

void ui_restore_cursor(Ui *ui) {
    apply_cursor(ui);
}
