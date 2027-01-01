#include "engine/windows/platform.h"
#include <initguid.h>
#include <d2d1.h>
#include <dwrite.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "engine/windows/ui.h"
#include "engine/windows/utf8.h"
#include "engine/shared/image.h"
#include "engine/shared/vulkan/vk.h"
#include "engine/shared/webview/webview.h"

#ifndef D2DERR_RECREATE_TARGET
#define D2DERR_RECREATE_TARGET ((HRESULT)0x8899000CL)
#endif

#define UNBOUNDED 100000.0f
#define INPUT_WIDTH 150.0f
#define CARET_WIDTH 1.0f
#define FOCUS_COLOR 0x2563ebffu
#define CARET_TIMER 1
#define VULKAN_TIMER 2
#define VULKAN_WIDTH 300.0f
#define VULKAN_HEIGHT 150.0f
#define WEBVIEW_WIDTH 300.0f
#define WEBVIEW_HEIGHT 150.0f

typedef HRESULT (WINAPI *D2D1CreateFactoryFn)(D2D1_FACTORY_TYPE, REFIID, const D2D1_FACTORY_OPTIONS *, void **);
typedef HRESULT (WINAPI *DWriteCreateFactoryFn)(DWRITE_FACTORY_TYPE, REFIID, IUnknown **);
typedef BOOL (WINAPI *SystemParametersInfoForDpiFn)(UINT, UINT, void *, UINT, UINT);

typedef struct {
    float top_left;
    float top_right;
    float bottom_right;
    float bottom_left;
} Radii;

enum {
    HOVER_PAINT  = 1,
    HOVER_LAYOUT = 2,
    HOVER_Z      = 4,
    HOVER_CURSOR = 8,
};

typedef struct {
    ElementKind        kind;
    Style              style;
    Style              other;
    uint8_t            hover_effect;
    bool               hovered;
    bool               has_hover;
    bool               hidden; // Display none, itself or an ancestor, or cut whole by one
    bool               clips;  // a Div whose content does not fit its height, so it cuts it
    Style             *alt; // the other width class's style and hover (Mobile), or NULL
    ptrdiff_t          parent;
    size_t             end;
    uintptr_t          on_click;
    uintptr_t          on_change;
    uintptr_t          on_submit;
    size_t            *children;
    size_t             children_len;
    IDWriteTextLayout *text;
    IDWriteTextLayout *placeholder;
    float              text_width;
    float              text_height;
    float              text_baseline;
    float              natural_width; // a Text's width on one line
    float              wrap_width;    // the width a Text wraps at, or 0
    wchar_t           *value;
    size_t             value_len;
    size_t             value_cap;
    size_t             caret;
    float              scroll;
    float              width;
    float              height;
    float              x;
    float              y;
    D2D1_RECT_F        rect;
    D2D1_RECT_F        seen; // the part of rect that no ancestor cuts
    D2D1_RECT_F        content;
    float              baseline;
    ID2D1PathGeometry *shape;
    ID2D1PathGeometry *border;
    ID2D1PathGeometry *mask; // an Image's content box, if it has round corners
    float              border_width;
    float              shape_width;
    float              shape_height;
    VkView            *vk;
    ID2D1Bitmap       *frame;
    uint8_t           *pixels;
    UINT32             frame_width;
    UINT32             frame_height;
    float              frame_dpi;
    double             vk_start;
    uintptr_t          on_frame;
    uint64_t           view_id;
    Image             *image;
} Node;

// Drives the redraws of Vulkan views. SetTimer is only as precise as the system clock (about
// 16 ms), so a thread waits on a high resolution timer and posts the ticks.
typedef struct {
    HWND          hwnd;
    HANDLE        stop;
    HANDLE        thread;
    int32_t       fps;     // 0 = the monitor's refresh rate
    volatile LONG pending; // a tick not painted yet, so slow frames do not pile up
} FrameClock;

struct Ui {
    HWND                   hwnd;
    AsyncHandler           handler;
    ChangeHandler          change_handler;
    float                  dpi;
    HMODULE                d2d1_dll;
    HMODULE                dwrite_dll;
    ID2D1Factory          *d2d;
    IDWriteFactory        *dwrite;
    IDWriteTextFormat     *font;
    ID2D1HwndRenderTarget *target;
    ID2D1SolidColorBrush  *brush;
    uint32_t               background;
    float                  pad_left;
    float                  pad_top;
    float                  pad_right;
    float                  pad_bottom;
    Style                  app_style;
    Style                  app_mobile;
    bool                   app_has_mobile;
    bool                   mobile; // the nodes hold their Mobile styles
    float                  layout_h;
    float                  content_h;
    float                  scroll_y;
    int                    pointer_x;
    int                    pointer_y;
    bool                   has_pointer;
    float                  line_height;
    float                  line_baseline;
    Node                  *nodes;
    size_t                *order;
    size_t                 nodes_len;
    size_t                *roots;
    size_t                 roots_len;
    ptrdiff_t              pressed;
    ptrdiff_t              hot;
    bool                   track;
    bool                   tracking;
    bool                   app_drag;
    bool                   transparent;
    Cursor                 app_cursor;
    Cursor                 cursor_kind;
    HCURSOR                cursor;
    ptrdiff_t              focused;
    ptrdiff_t              nav; // the clickable node keyboard focus is on (Tab, arrows), or -1
    bool                   has_focus;
    bool                   caret_on;
    bool                   dirty;
    FrameClock             clock;
    wchar_t                pending_high;
};

static float maxf(float a, float b) { return a > b ? a : b; }

static double seconds_now(void) {
    static LARGE_INTEGER freq;
    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
    }
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)freq.QuadPart;
}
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

static D2D1_COLOR_F rgba(uint32_t c) {
    D2D1_COLOR_F color = {
        (float)((c >> 24) & 0xFF) / 255.0f,
        (float)((c >> 16) & 0xFF) / 255.0f,
        (float)((c >> 8) & 0xFF) / 255.0f,
        (float)(c & 0xFF) / 255.0f,
    };
    return color;
}

static bool visible(uint32_t c) {
    return (c & 0xFF) != 0;
}

static D2D1_POINT_2F point(float x, float y) {
    D2D1_POINT_2F p = { x, y };
    return p;
}

static D2D1_RECT_F rect(float left, float top, float right, float bottom) {
    D2D1_RECT_F r = { left, top, maxf(left, right), maxf(top, bottom) };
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

static void add_corner(ID2D1GeometrySink *sink, float x, float y, float radius) {
    if (radius <= 0) {
        return;
    }
    D2D1_ARC_SEGMENT arc = {
        .point = { x, y },
        .size = { radius, radius },
        .rotationAngle = 0,
        .sweepDirection = D2D1_SWEEP_DIRECTION_CLOCKWISE,
        .arcSize = D2D1_ARC_SIZE_SMALL,
    };
    ID2D1GeometrySink_AddArc(sink, &arc);
}

static ID2D1PathGeometry *rounded_rect(ID2D1Factory *factory, D2D1_RECT_F r, Radii rad) {
    ID2D1PathGeometry *geometry = NULL;
    ID2D1GeometrySink *sink = NULL;

    if (FAILED(ID2D1Factory_CreatePathGeometry(factory, &geometry))) {
        return NULL;
    }
    if (FAILED(ID2D1PathGeometry_Open(geometry, &sink))) {
        ID2D1PathGeometry_Release(geometry);
        return NULL;
    }

    ID2D1GeometrySink_BeginFigure(sink, point(r.left + rad.top_left, r.top), D2D1_FIGURE_BEGIN_FILLED);
    ID2D1GeometrySink_AddLine(sink, point(r.right - rad.top_right, r.top));
    add_corner(sink, r.right, r.top + rad.top_right, rad.top_right);
    ID2D1GeometrySink_AddLine(sink, point(r.right, r.bottom - rad.bottom_right));
    add_corner(sink, r.right - rad.bottom_right, r.bottom, rad.bottom_right);
    ID2D1GeometrySink_AddLine(sink, point(r.left + rad.bottom_left, r.bottom));
    add_corner(sink, r.left, r.bottom - rad.bottom_left, rad.bottom_left);
    ID2D1GeometrySink_AddLine(sink, point(r.left, r.top + rad.top_left));
    add_corner(sink, r.left + rad.top_left, r.top, rad.top_left);
    ID2D1GeometrySink_EndFigure(sink, D2D1_FIGURE_END_CLOSED);

    HRESULT hr = ID2D1GeometrySink_Close(sink);
    ID2D1GeometrySink_Release(sink);
    if (FAILED(hr)) {
        ID2D1PathGeometry_Release(geometry);
        return NULL;
    }
    return geometry;
}

static IDWriteTextFormat *system_font(IDWriteFactory *dwrite) {
    NONCLIENTMETRICSW ncm = { .cbSize = sizeof(ncm) };
    SystemParametersInfoForDpiFn spi_for_dpi =
        (SystemParametersInfoForDpiFn)load_proc(GetModuleHandleW(L"user32.dll"), "SystemParametersInfoForDpi");
    BOOL ok = spi_for_dpi
        ? spi_for_dpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, (UINT)BASE_DPI)
        : SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);

    const wchar_t *family = L"Segoe UI";
    float size = 12;
    DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL;
    DWRITE_FONT_STYLE font_style = DWRITE_FONT_STYLE_NORMAL;
    if (ok && ncm.lfMessageFont.lfFaceName[0]) {
        const LOGFONTW *lf = &ncm.lfMessageFont;
        family = lf->lfFaceName;
        if (lf->lfHeight != 0) {
            size = (float)abs(lf->lfHeight);
        }
        if (lf->lfWeight > 0) {
            weight = (DWRITE_FONT_WEIGHT)lf->lfWeight;
        }
        if (lf->lfItalic) {
            font_style = DWRITE_FONT_STYLE_ITALIC;
        }
    }

    wchar_t locale[LOCALE_NAME_MAX_LENGTH];
    if (!GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH)) {
        wcscpy(locale, L"en-us");
    }

    IDWriteTextFormat *format = NULL;
    if (FAILED(IDWriteFactory_CreateTextFormat(dwrite, family, NULL, weight, font_style,
                                               DWRITE_FONT_STRETCH_NORMAL, size, locale, &format))) {
        return NULL;
    }
    IDWriteTextFormat_SetWordWrapping(format, DWRITE_WORD_WRAPPING_NO_WRAP);
    return format;
}

static bool same_font(const Style *a, const Style *b) {
    return a->font_size == b->font_size && a->font_weight == b->font_weight;
}

// A FontSize is for the default text size, 12, so it grows with the one the user picked in Settings.
static void set_font(Ui *ui, IDWriteTextLayout *layout, const Style *s) {
    DWRITE_TEXT_RANGE all = { 0, UINT32_MAX };
    float size = IDWriteTextFormat_GetFontSize(ui->font);
    IDWriteTextLayout_SetFontSize(layout, s->font_size > 0 ? s->font_size * size / 12 : size, all);
    IDWriteTextLayout_SetFontWeight(layout, s->font_weight > 0 ? (DWRITE_FONT_WEIGHT)s->font_weight
                                                               : IDWriteTextFormat_GetFontWeight(ui->font), all);
}

static IDWriteTextLayout *text_layout(Ui *ui, const Style *s, const wchar_t *text, size_t len) {
    IDWriteTextLayout *layout = NULL;
    if (!ui->font || FAILED(IDWriteFactory_CreateTextLayout(ui->dwrite, text ? text : L"", (UINT32)len,
                                                            ui->font, UNBOUNDED, UNBOUNDED, &layout))) {
        return NULL;
    }
    if (s->font_size > 0 || s->font_weight > 0) {
        set_font(ui, layout, s);
    }
    return layout;
}

static void measure_text(IDWriteTextLayout *layout, float *width, float *height, float *baseline) {
    DWRITE_TEXT_METRICS m;
    DWRITE_LINE_METRICS line;
    UINT32 lines = 0;
    if (SUCCEEDED(IDWriteTextLayout_GetMetrics(layout, &m))) {
        *width = m.widthIncludingTrailingWhitespace;
        *height = m.height;
    }
    IDWriteTextLayout_GetLineMetrics(layout, &line, 1, &lines);
    *baseline = lines > 0 ? line.baseline : *height;
}

static void measure_line(Ui *ui, const Style *s, float *height, float *baseline) {
    IDWriteTextLayout *probe = text_layout(ui, s, L"Ag", 2);
    if (probe) {
        float width;
        measure_text(probe, &width, height, baseline);
        IDWriteTextLayout_Release(probe);
    }
}

static void init_button(Ui *ui, Node *n, const Button *b) {
    n->on_click = b->on_click;
    wchar_t *wtext = utf8_to_wide(b->text);
    if (wtext) {
        n->text = text_layout(ui, &n->style, wtext, wcslen(wtext));
    }
    free(wtext);
    if (n->text) {
        measure_text(n->text, &n->text_width, &n->text_height, &n->text_baseline);
        IDWriteTextLayout_SetTextAlignment(n->text, DWRITE_TEXT_ALIGNMENT_CENTER);
        IDWriteTextLayout_SetParagraphAlignment(n->text, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

static void set_text(Ui *ui, Node *n, const wchar_t *text, size_t len) {
    if (n->text) {
        IDWriteTextLayout_Release(n->text);
    }
    n->text = text_layout(ui, &n->style, text, len);
    n->text_width = 0;
    n->text_height = ui->line_height;
    n->text_baseline = ui->line_baseline;
    n->wrap_width = 0; // layout wraps it again to the new width
    if (n->text) {
        measure_text(n->text, &n->text_width, &n->text_height, &n->text_baseline);
        if (n->kind == ELEMENT_TEXT) {
            IDWriteTextLayout_SetWordWrapping(n->text, DWRITE_WORD_WRAPPING_WRAP);
        } else {
            IDWriteTextLayout_SetTextAlignment(n->text, DWRITE_TEXT_ALIGNMENT_CENTER);
            IDWriteTextLayout_SetParagraphAlignment(n->text, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }
    n->natural_width = n->text_width;
}

// Wraps a Text at limit, or keeps it on one line if it fits.
static void wrap_text(Node *n, float limit) {
    float want = limit > 0 && n->natural_width > limit ? limit : 0;
    if (!n->text || want == n->wrap_width) {
        return;
    }
    n->wrap_width = want;
    IDWriteTextLayout_SetMaxWidth(n->text, want > 0 ? want : UNBOUNDED);
    measure_text(n->text, &n->text_width, &n->text_height, &n->text_baseline);
}

static void init_text(Ui *ui, Node *n, const Text *t) {
    wchar_t *wtext = utf8_to_wide(t->text);
    set_text(ui, n, wtext, wtext ? wcslen(wtext) : 0);
    free(wtext);
}

// Input

static void input_relayout(Ui *ui, Node *n) {
    if (n->text) {
        IDWriteTextLayout_Release(n->text);
        n->text = NULL;
    }
    n->text_width = 0;
    if (n->value_len > 0) {
        n->text = text_layout(ui, &n->style, n->value, n->value_len);
    }
    if (n->text) {
        float height, baseline;
        measure_text(n->text, &n->text_width, &height, &baseline);
    }
}

// Measures a node again when a hover or Mobile style with another font took over.
static void refont(Ui *ui, Node *n) {
    if (n->kind == ELEMENT_INPUT) {
        measure_line(ui, &n->style, &n->text_height, &n->text_baseline);
        input_relayout(ui, n);
        if (n->placeholder) {
            set_font(ui, n->placeholder, &n->style);
        }
        return;
    }
    if (n->text) {
        set_font(ui, n->text, &n->style);
        IDWriteTextLayout_SetMaxWidth(n->text, UNBOUNDED);
        measure_text(n->text, &n->text_width, &n->text_height, &n->text_baseline);
        n->natural_width = n->text_width;
        n->wrap_width = 0;
    }
}

static void init_input(Ui *ui, Node *n, const Input *in) {
    n->on_change = in->on_change;
    n->on_submit = in->on_submit;
    n->text_height = ui->line_height;
    n->text_baseline = ui->line_baseline;
    measure_line(ui, &n->style, &n->text_height, &n->text_baseline);

    n->value = utf8_to_wide(in->value);
    if (n->value) {
        n->value_len = wcslen(n->value);
        n->value_cap = n->value_len + 1;
    }
    n->caret = n->value_len;
    input_relayout(ui, n);

    wchar_t *placeholder = utf8_to_wide(in->placeholder);
    if (placeholder && placeholder[0]) {
        n->placeholder = text_layout(ui, &n->style, placeholder, wcslen(placeholder));
    }
    free(placeholder);
}

static size_t prev_pos(const Node *n, size_t pos) {
    if (pos == 0) {
        return 0;
    }
    pos--;
    if (pos > 0 && IS_LOW_SURROGATE(n->value[pos]) && IS_HIGH_SURROGATE(n->value[pos - 1])) {
        pos--;
    }
    return pos;
}

static size_t next_pos(const Node *n, size_t pos) {
    if (pos >= n->value_len) {
        return n->value_len;
    }
    pos++;
    if (pos < n->value_len && IS_LOW_SURROGATE(n->value[pos]) && IS_HIGH_SURROGATE(n->value[pos - 1])) {
        pos++;
    }
    return pos;
}

static float caret_x(const Node *n) {
    if (!n->text || n->caret == 0) {
        return 0;
    }
    FLOAT x = 0, y = 0;
    DWRITE_HIT_TEST_METRICS m;
    if (FAILED(IDWriteTextLayout_HitTestTextPosition(n->text, (UINT32)(n->caret - 1), TRUE, &x, &y, &m))) {
        return n->text_width;
    }
    return x;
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
    BOOL trailing = FALSE, inside = FALSE;
    DWRITE_HIT_TEST_METRICS m;
    float local = x - n->rect.left - n->content.left + n->scroll;
    if (FAILED(IDWriteTextLayout_HitTestPoint(n->text, local, n->text_height / 2, &trailing, &inside, &m))) {
        return n->value_len;
    }
    size_t pos = m.textPosition + (trailing ? m.length : 0);
    return pos > n->value_len ? n->value_len : pos;
}

static void caret_restart(Ui *ui) {
    ui->caret_on = true;
    UINT blink = GetCaretBlinkTime();
    if (ui->focused >= 0 && ui->has_focus && blink != 0 && blink != INFINITE) {
        SetTimer(ui->hwnd, CARET_TIMER, blink, NULL);
    } else {
        KillTimer(ui->hwnd, CARET_TIMER);
    }
    InvalidateRect(ui->hwnd, NULL, FALSE);
}

static void set_focus(Ui *ui, ptrdiff_t idx) {
    if (idx < 0 && ui->focused < 0) {
        return;
    }
    ui->focused = idx;
    ui->pending_high = 0;
    caret_restart(ui);
}

static void input_changed(Ui *ui, Node *n) {
    input_relayout(ui, n);
    if (ui->change_handler && n->on_change) {
        char *value = wide_to_utf8(n->value, n->value_len);
        if (value) {
            ui->change_handler(n->on_change, value);
            free(value);
        }
    }
    caret_restart(ui);
}

static bool input_reserve(Node *n, size_t extra) {
    size_t need = n->value_len + extra;
    if (need <= n->value_cap) {
        return true;
    }
    size_t cap = n->value_cap > 16 ? n->value_cap : 16;
    while (cap < need) {
        cap *= 2;
    }
    wchar_t *value = realloc(n->value, cap * sizeof(wchar_t));
    if (!value) {
        return false;
    }
    n->value = value;
    n->value_cap = cap;
    return true;
}

static void input_insert(Ui *ui, Node *n, const wchar_t *s, size_t len) {
    if (len == 0 || !input_reserve(n, len)) {
        return;
    }
    memmove(n->value + n->caret + len, n->value + n->caret, (n->value_len - n->caret) * sizeof(wchar_t));
    memcpy(n->value + n->caret, s, len * sizeof(wchar_t));
    n->value_len += len;
    n->caret += len;
    input_changed(ui, n);
}

static void input_erase(Ui *ui, Node *n, size_t from, size_t to) {
    if (from >= to) {
        return;
    }
    memmove(n->value + from, n->value + to, (n->value_len - to) * sizeof(wchar_t));
    n->value_len -= to - from;
    n->caret = from;
    input_changed(ui, n);
}

static void input_move(Ui *ui, Node *n, size_t caret) {
    n->caret = caret;
    caret_restart(ui);
}

static void input_paste(Ui *ui, Node *n) {
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(ui->hwnd)) {
        return;
    }
    wchar_t *text = NULL;
    size_t len = 0;
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    const wchar_t *src = data ? GlobalLock(data) : NULL;
    if (src) {
        size_t src_len = wcslen(src);
        text = malloc((src_len + 1) * sizeof(wchar_t));
        for (size_t i = 0; text && i < src_len; i++) {
            if (src[i] >= 0x20 && src[i] != 0x7F) {
                text[len++] = src[i];
            }
        }
        GlobalUnlock(data);
    }
    CloseClipboard();
    if (text) {
        input_insert(ui, n, text, len);
    }
    free(text);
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

static void shape_node(Ui *ui, Node *n) {
    const Style *s = &n->style;
    float width = n->width;
    float height = n->height;
    float border = minf(maxf(s->border_size, 0), minf(width, height) / 2);

    n->content = rect(border + s->padding_left, border + s->padding_top,
                      width - border - s->padding_right, height - border - s->padding_bottom);
    float content_h = n->content.bottom - n->content.top;

    if (n->kind == ELEMENT_BUTTON && n->text) {
        IDWriteTextLayout_SetMaxWidth(n->text, n->content.right - n->content.left);
        IDWriteTextLayout_SetMaxHeight(n->text, content_h);
        n->baseline = n->content.top + (content_h - n->text_height) / 2 + n->text_baseline;
    } else if (n->kind == ELEMENT_TEXT) {
        if (n->text) {
            // Never narrower than where it wraps, so rounding cannot break one more line.
            IDWriteTextLayout_SetMaxWidth(n->text, n->wrap_width > 0 ? n->wrap_width
                                                   : maxf(n->content.right - n->content.left, n->natural_width));
            IDWriteTextLayout_SetMaxHeight(n->text, content_h);
        }
        n->baseline = n->content.top + n->text_baseline;
    } else if (n->kind == ELEMENT_INPUT) {
        n->baseline = n->content.top + (content_h - n->text_height) / 2 + n->text_baseline;
    } else {
        n->baseline = height + s->margin_bottom;
    }

    if (n->shape && n->shape_width == width && n->shape_height == height) {
        return;
    }
    if (n->shape) {
        ID2D1PathGeometry_Release(n->shape);
        n->shape = NULL;
    }
    if (n->border) {
        ID2D1PathGeometry_Release(n->border);
        n->border = NULL;
    }
    if (n->mask) {
        ID2D1PathGeometry_Release(n->mask);
        n->mask = NULL;
    }

    Radii radii = fit_radii((Radii){
        s->border_radius_top_left, s->border_radius_top_right,
        s->border_radius_bottom_right, s->border_radius_bottom_left,
    }, width, height);
    n->shape = rounded_rect(ui->d2d, rect(0, 0, width, height), radii);

    if (border > 0) {
        float half = border / 2;
        Radii inner = fit_radii((Radii){
            radii.top_left - half, radii.top_right - half,
            radii.bottom_right - half, radii.bottom_left - half,
        }, width - border, height - border);
        n->border = rounded_rect(ui->d2d, rect(half, half, width - half, height - half), inner);
    }
    if (n->kind == ELEMENT_IMAGE && radii.top_left + radii.top_right + radii.bottom_right + radii.bottom_left > 0) {
        float left = n->content.left, top = n->content.top;
        float right = width - n->content.right, bottom = height - n->content.bottom;
        n->mask = rounded_rect(ui->d2d, n->content, fit_radii((Radii){
            radii.top_left - maxf(left, top), radii.top_right - maxf(right, top),
            radii.bottom_right - maxf(right, bottom), radii.bottom_left - maxf(left, bottom),
        }, n->content.right - left, n->content.bottom - top));
    }
    n->border_width = border;
    n->shape_width = width;
    n->shape_height = height;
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

static D2D1_RECT_F overlap(D2D1_RECT_F a, D2D1_RECT_F b) {
    return rect(maxf(a.left, b.left), maxf(a.top, b.top), minf(a.right, b.right), minf(a.bottom, b.bottom));
}

// clip is what the node's ancestors leave to be seen.
static void place_node(Ui *ui, Node *n, float left, float top, D2D1_RECT_F clip, bool hidden) {
    n->rect = rect(left, top, left + n->width, top + n->height);
    n->seen = overlap(n->rect, clip);
    hidden = hidden || n->style.display == DISPLAY_NONE;
    n->hidden = hidden || n->rect.left >= clip.right || n->rect.right <= clip.left ||
                n->rect.top >= clip.bottom || n->rect.bottom <= clip.top;
    if (n->clips) { // shortcut: a straight cut inside the border, use a layer if BorderRadius must round it
        float border = n->border_width;
        clip = overlap(clip, rect(left + border, top + border, n->rect.right - border, n->rect.bottom - border));
    }
    for (size_t i = 0; i < n->children_len; i++) {
        Node *c = &ui->nodes[n->children[i]];
        place_node(ui, c, n->rect.left + n->content.left + c->x, n->rect.top + n->content.top + c->y, clip, hidden);
    }
}

static int to_pixels(float logical, float dpi) {
    float px = logical * dpi / BASE_DPI;
    return (int)(px < 0 ? px - 0.5f : px + 0.5f);
}

// A browser is a window of its own, so it sits at the pixels of its content box. Both edges are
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
        D2D1_RECT_F box = overlap(n->seen, rect(n->rect.left + n->content.left, n->rect.top + n->content.top,
                                                n->rect.left + n->content.right, n->rect.top + n->content.bottom));
        int left = to_pixels(box.left, ui->dpi);
        int top = to_pixels(box.top, ui->dpi);
        int right = to_pixels(box.right, ui->dpi);
        int bottom = to_pixels(box.bottom, ui->dpi);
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
    RECT client;
    GetClientRect(ui->hwnd, &client);
    return (float)client.right * BASE_DPI / ui->dpi;
}

static float client_height(Ui *ui) {
    RECT client;
    GetClientRect(ui->hwnd, &client);
    return (float)client.bottom * BASE_DPI / ui->dpi;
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
            n->vk_start = seconds_now();
            n->on_frame = e->scene.on_frame;
            continue;
        }
        if (e->kind == ELEMENT_WEBVIEW) {
            n->text_height = WEBVIEW_HEIGHT;
            n->view_id = e->webview.view_id;
            web_attach(&e->webview, ui->hwnd);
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

static bool load_factories(Ui *ui) {
    ui->d2d1_dll = LoadLibraryExW(L"d2d1.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    ui->dwrite_dll = LoadLibraryExW(L"dwrite.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!ui->d2d1_dll || !ui->dwrite_dll) {
        return false;
    }

    D2D1CreateFactoryFn create_d2d =
        (D2D1CreateFactoryFn)load_proc(ui->d2d1_dll, "D2D1CreateFactory");
    DWriteCreateFactoryFn create_dwrite =
        (DWriteCreateFactoryFn)load_proc(ui->dwrite_dll, "DWriteCreateFactory");
    if (!create_d2d || !create_dwrite) {
        return false;
    }

    return SUCCEEDED(create_d2d(D2D1_FACTORY_TYPE_SINGLE_THREADED, &IID_ID2D1Factory, NULL, (void **)&ui->d2d)) &&
           SUCCEEDED(create_dwrite(DWRITE_FACTORY_TYPE_SHARED, &IID_IDWriteFactory, (IUnknown **)&ui->dwrite));
}

static bool create_target(Ui *ui) {
    RECT client;
    GetClientRect(ui->hwnd, &client);

    D2D1_RENDER_TARGET_PROPERTIES props = {
        .type = D2D1_RENDER_TARGET_TYPE_DEFAULT,
        .pixelFormat = { DXGI_FORMAT_UNKNOWN,
                         ui->transparent ? D2D1_ALPHA_MODE_PREMULTIPLIED : D2D1_ALPHA_MODE_UNKNOWN },
        .dpiX = ui->dpi,
        .dpiY = ui->dpi,
        .usage = D2D1_RENDER_TARGET_USAGE_NONE,
        .minLevel = D2D1_FEATURE_LEVEL_DEFAULT,
    };
    D2D1_HWND_RENDER_TARGET_PROPERTIES hwnd_props = {
        .hwnd = ui->hwnd,
        .pixelSize = { (UINT32)client.right, (UINT32)client.bottom },
        .presentOptions = D2D1_PRESENT_OPTIONS_IMMEDIATELY, // no vsync wait; the compositor prevents tearing
    };
    if (FAILED(ID2D1Factory_CreateHwndRenderTarget(ui->d2d, &props, &hwnd_props, &ui->target))) {
        ui->target = NULL;
        return false;
    }

    if (ui->transparent) {
        // ClearType needs an opaque surface.
        ID2D1HwndRenderTarget_SetTextAntialiasMode(ui->target, D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    }

    D2D1_COLOR_F black = { 0, 0, 0, 1 };
    if (FAILED(ID2D1HwndRenderTarget_CreateSolidColorBrush(ui->target, &black, NULL, &ui->brush))) {
        ID2D1HwndRenderTarget_Release(ui->target);
        ui->target = NULL;
        ui->brush = NULL;
        return false;
    }
    return true;
}

static void release_frame(Node *n) {
    if (n->frame) {
        ID2D1Bitmap_Release(n->frame);
        n->frame = NULL;
    }
}

static void release_target(Ui *ui) {
    // Bitmaps belong to the render target, so they go with it.
    for (size_t i = 0; i < ui->nodes_len; i++) {
        release_frame(&ui->nodes[i]);
    }
    images_sweep(true);
    if (ui->brush) {
        ID2D1SolidColorBrush_Release(ui->brush);
        ui->brush = NULL;
    }
    if (ui->target) {
        ID2D1HwndRenderTarget_Release(ui->target);
        ui->target = NULL;
    }
}

static void draw_input(Ui *ui, Node *n) {
    ID2D1Brush *brush = (ID2D1Brush *)ui->brush;
    const Style *s = &n->style;
    float text_top = n->content.top + ((n->content.bottom - n->content.top) - n->text_height) / 2;
    D2D1_COLOR_F color = rgba(s->color);
    bool focused = ui->focused >= 0 && &ui->nodes[ui->focused] == n;

    if (focused) {
        input_scroll(n);
    } else {
        n->scroll = 0;
    }
    ID2D1HwndRenderTarget_PushAxisAlignedClip(ui->target, &n->content, D2D1_ANTIALIAS_MODE_ALIASED);

    if (n->value_len == 0 && n->placeholder && visible(s->color)) {
        D2D1_COLOR_F faded = color;
        faded.a *= 0.5f;
        ID2D1SolidColorBrush_SetColor(ui->brush, &faded);
        ID2D1HwndRenderTarget_DrawTextLayout(ui->target, point(n->content.left, text_top), n->placeholder,
                                             brush, D2D1_DRAW_TEXT_OPTIONS_NONE);
    } else if (n->text && visible(s->color)) {
        ID2D1SolidColorBrush_SetColor(ui->brush, &color);
        ID2D1HwndRenderTarget_DrawTextLayout(ui->target, point(n->content.left - n->scroll, text_top), n->text,
                                             brush, D2D1_DRAW_TEXT_OPTIONS_NONE);
    }

    if (focused && ui->has_focus && ui->caret_on) {
        float x = n->content.left - n->scroll + caret_x(n);
        D2D1_RECT_F caret = rect(x, text_top, x + CARET_WIDTH, text_top + n->text_height);
        ID2D1SolidColorBrush_SetColor(ui->brush, &color);
        ID2D1HwndRenderTarget_FillRectangle(ui->target, &caret, brush);
    }

    ID2D1HwndRenderTarget_PopAxisAlignedClip(ui->target);
}

static void draw_vulkan(Ui *ui, Node *n) {
    float cw = n->content.right - n->content.left;
    float ch = n->content.bottom - n->content.top;
    UINT32 pw = (UINT32)(cw * ui->dpi / BASE_DPI + 0.5f);
    UINT32 ph = (UINT32)(ch * ui->dpi / BASE_DPI + 0.5f);
    if (!n->vk || pw == 0 || ph == 0) {
        return;
    }
    if (!n->frame || n->frame_width != pw || n->frame_height != ph || n->frame_dpi != ui->dpi) {
        release_frame(n);
        free(n->pixels);
        n->pixels = malloc((size_t)pw * ph * 4);
        if (!n->pixels) {
            return;
        }
        D2D1_BITMAP_PROPERTIES props = {
            { DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED }, ui->dpi, ui->dpi,
        };
        D2D1_SIZE_U size = { pw, ph };
        if (FAILED(ID2D1HwndRenderTarget_CreateBitmap(ui->target, size, NULL, 0, &props, &n->frame))) {
            n->frame = NULL;
            return;
        }
        n->frame_width = pw;
        n->frame_height = ph;
        n->frame_dpi = ui->dpi;
    }
    if (!vkview_render(n->vk, (int)pw, (int)ph, seconds_now() - n->vk_start, n->style.background_color,
                       n->pixels, (int)(pw * 4)) ||
        FAILED(ID2D1Bitmap_CopyFromMemory(n->frame, NULL, n->pixels, pw * 4))) {
        return;
    }
    if (n->on_frame && ui->handler) {
        ui->handler(n->on_frame);
    }

    // Mask with the rounded shape, so BorderRadius works on the 3D view.
    ID2D1Layer *layer = NULL;
    if (n->shape && SUCCEEDED(ID2D1HwndRenderTarget_CreateLayer(ui->target, NULL, &layer))) {
        D2D1_LAYER_PARAMETERS params = {
            .contentBounds = { -FLT_MAX, -FLT_MAX, FLT_MAX, FLT_MAX },
            .geometricMask = (ID2D1Geometry *)n->shape,
            .maskAntialiasMode = D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
            .maskTransform = { .m11 = 1, .m22 = 1 },
            .opacity = 1.0f,
            .opacityBrush = NULL,
            .layerOptions = D2D1_LAYER_OPTIONS_NONE,
        };
        ID2D1HwndRenderTarget_PushLayer(ui->target, &params, layer);
    }
    ID2D1HwndRenderTarget_DrawBitmap(ui->target, n->frame, &n->content, 1.0f,
                                     D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, NULL);
    if (layer) {
        ID2D1HwndRenderTarget_PopLayer(ui->target);
        ID2D1Layer_Release(layer);
    }
}

void *image_create(void *target, const uint8_t *pixels, int width, int height) {
    ID2D1Bitmap *bitmap = NULL;
    D2D1_BITMAP_PROPERTIES props = {
        { DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED }, BASE_DPI, BASE_DPI,
    };
    D2D1_SIZE_U size = { (UINT32)width, (UINT32)height };
    if (FAILED(ID2D1HwndRenderTarget_CreateBitmap((ID2D1HwndRenderTarget *)target, size, pixels, (UINT32)width * 4,
                                                  &props, &bitmap))) {
        return NULL;
    }
    return bitmap;
}

void image_release(void *bitmap) {
    ID2D1Bitmap_Release((ID2D1Bitmap *)bitmap);
}

// Rounded to whole pixels, so a picture shown at its own size stays sharp.
static float snap(float v, float scale) {
    return floorf(v * scale + 0.5f) / scale;
}

static void draw_image(Ui *ui, Node *n) {
    float dpi = ui->dpi / BASE_DPI;
    float iw = (float)n->image->width, ih = (float)n->image->height;
    D2D1_RECT_F box = {
        snap(n->rect.left + n->content.left, dpi) - n->rect.left, snap(n->rect.top + n->content.top, dpi) - n->rect.top,
        snap(n->rect.left + n->content.right, dpi) - n->rect.left, snap(n->rect.top + n->content.bottom, dpi) - n->rect.top,
    };
    float width = box.right - box.left, height = box.bottom - box.top;
    if (width <= 0 || height <= 0) {
        return;
    }
    // It covers the box; what a box of other proportions leaves out is cut evenly.
    float scale = maxf(width / iw, height / ih);
    int level = image_level(n->image, ui->target, iw * scale * dpi, ih * scale * dpi);
    if (level < 0) {
        return;
    }
    D2D1_BITMAP_BRUSH_PROPERTIES how = {
        D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
    };
    D2D1_BRUSH_PROPERTIES where = { 1, {
        .m11 = iw * scale / (float)(n->image->width >> level), .m22 = ih * scale / (float)(n->image->height >> level),
        .dx = box.left + (width - iw * scale) / 2, .dy = box.top + (height - ih * scale) / 2,
    } };
    ID2D1BitmapBrush *brush = NULL;
    // d2d1.h's C macro for this call lacks two arguments.
    if (FAILED(ui->target->lpVtbl->Base.CreateBitmapBrush((ID2D1RenderTarget *)ui->target, n->image->bitmaps[level],
                                                          &how, &where, &brush))) {
        return;
    }
    if (n->mask) {
        ID2D1HwndRenderTarget_FillGeometry(ui->target, (ID2D1Geometry *)n->mask, (ID2D1Brush *)brush, NULL);
    } else {
        ID2D1HwndRenderTarget_FillRectangle(ui->target, &box, (ID2D1Brush *)brush);
    }
    ID2D1BitmapBrush_Release(brush);
}

static void draw_node(Ui *ui, Node *n) {
    ID2D1Brush *brush = (ID2D1Brush *)ui->brush;
    const Style *s = &n->style;

    bool cut = memcmp(&n->seen, &n->rect, sizeof(n->rect)) != 0;
    if (cut) {
        D2D1_MATRIX_3X2_F identity = { .m11 = 1, .m22 = 1 };
        ID2D1HwndRenderTarget_SetTransform(ui->target, &identity);
        ID2D1HwndRenderTarget_PushAxisAlignedClip(ui->target, &n->seen, D2D1_ANTIALIAS_MODE_ALIASED);
    }
    D2D1_MATRIX_3X2_F at_node = { .m11 = 1, .m22 = 1, .dx = n->rect.left, .dy = n->rect.top };
    ID2D1HwndRenderTarget_SetTransform(ui->target, &at_node);

    if (n->shape && visible(s->background_color)) {
        D2D1_COLOR_F c = rgba(s->background_color);
        ID2D1SolidColorBrush_SetColor(ui->brush, &c);
        ID2D1HwndRenderTarget_FillGeometry(ui->target, (ID2D1Geometry *)n->shape, brush, NULL);
    }
    if (n->image) {
        draw_image(ui, n);
    }
    if (n->border && visible(s->border_color)) {
        D2D1_COLOR_F c = rgba(s->border_color);
        ID2D1SolidColorBrush_SetColor(ui->brush, &c);
        ID2D1HwndRenderTarget_DrawGeometry(ui->target, (ID2D1Geometry *)n->border, brush, n->border_width, NULL);
    }
    if ((n->kind == ELEMENT_BUTTON || n->kind == ELEMENT_TEXT) && n->text && visible(s->color)) {
        D2D1_COLOR_F c = rgba(s->color);
        ID2D1SolidColorBrush_SetColor(ui->brush, &c);
        ID2D1HwndRenderTarget_DrawTextLayout(ui->target, point(n->content.left, n->content.top), n->text,
                                             brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    if (n->kind == ELEMENT_INPUT) {
        draw_input(ui, n);
    }
    if (n->kind == ELEMENT_VULKAN) {
        draw_vulkan(ui, n);
    }
    if (cut) {
        ID2D1HwndRenderTarget_PopAxisAlignedClip(ui->target);
    }
}

static ptrdiff_t hit_test(Ui *ui, int px, int py) {
    float x = (float)px * BASE_DPI / ui->dpi;
    float y = (float)py * BASE_DPI / ui->dpi;

    for (size_t i = ui->nodes_len; i-- > 0;) {
        size_t idx = ui->order[i];
        const Node *n = &ui->nodes[idx];
        if (n->hidden || x < n->seen.left || x >= n->seen.right || y < n->seen.top || y >= n->seen.bottom) {
            continue;
        }
        BOOL inside = TRUE;
        if (n->shape) {
            n->shape->lpVtbl->Base.FillContainsPoint((ID2D1Geometry *)n->shape, point(x - n->rect.left, y - n->rect.top),
                                                     NULL, D2D1_DEFAULT_FLATTENING_TOLERANCE, &inside);
        }
        if (inside) {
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

static HCURSOR system_cursor(Cursor c) {
    LPCWSTR id = IDC_ARROW;
    switch (c) {
    case CURSOR_AUTO:
    case CURSOR_DEFAULT:     id = IDC_ARROW; break;
    case CURSOR_POINTER:     id = IDC_HAND; break;
    case CURSOR_TEXT:        id = IDC_IBEAM; break;
    case CURSOR_MOVE:        id = IDC_SIZEALL; break;
    case CURSOR_NOT_ALLOWED: id = IDC_NO; break;
    case CURSOR_WAIT:        id = IDC_WAIT; break;
    case CURSOR_PROGRESS:    id = IDC_APPSTARTING; break;
    case CURSOR_CROSSHAIR:   id = IDC_CROSS; break;
    case CURSOR_HELP:        id = IDC_HELP; break;
    case CURSOR_EW_RESIZE:   id = IDC_SIZEWE; break;
    case CURSOR_NS_RESIZE:   id = IDC_SIZENS; break;
    case CURSOR_NWSE_RESIZE: id = IDC_SIZENWSE; break;
    case CURSOR_NESW_RESIZE: id = IDC_SIZENESW; break;
    case CURSOR_NONE:        return NULL;
    }
    return LoadCursorW(NULL, id);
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
    if (n->hover_effect & HOVER_LAYOUT) {
        n->shape_width = -1;
        if (!same_font(&n->style, &n->other)) {
            refont(ui, n);
        }
    }
    return n->hover_effect;
}

static bool in_subtree(const Ui *ui, ptrdiff_t root, ptrdiff_t idx) {
    return idx >= root && (size_t)idx < ui->nodes[root].end;
}

static void set_hot(Ui *ui, ptrdiff_t hot, bool inside) {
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
        InvalidateRect(ui->hwnd, NULL, FALSE);
    }

    Cursor c = cursor_at(ui, hot);
    if (c != ui->cursor_kind) {
        ui->cursor_kind = c;
        ui->cursor = system_cursor(c);
        if (inside) {
            SetCursor(ui->cursor);
        }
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
        n->shape_width = -1;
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
        ui->cursor = system_cursor(c);
        if (ui->has_pointer) {
            SetCursor(ui->cursor);
        }
    }
}

static void free_nodes(Ui *ui) {
    for (size_t i = 0; i < ui->nodes_len; i++) {
        Node *n = &ui->nodes[i];
        if (n->text) {
            IDWriteTextLayout_Release(n->text);
        }
        if (n->placeholder) {
            IDWriteTextLayout_Release(n->placeholder);
        }
        if (n->shape) {
            ID2D1PathGeometry_Release(n->shape);
        }
        if (n->border) {
            ID2D1PathGeometry_Release(n->border);
        }
        if (n->mask) {
            ID2D1PathGeometry_Release(n->mask);
        }
        if (n->image) {
            n->image->shown--;
        }
        if (n->kind == ELEMENT_WEBVIEW) {
            web_detach(n->view_id);
        }
        release_frame(n);
        free(n->pixels);
        vkview_destroy(n->vk);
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

static int monitor_hz(HWND hwnd) {
    MONITORINFOEXW mi = { .cbSize = sizeof(mi) };
    DEVMODEW mode = { .dmSize = sizeof(mode) };
    if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), (MONITORINFO *)&mi) &&
        EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1) {
        return (int)mode.dmDisplayFrequency;
    }
    return 60;
}

static LONGLONG now_100ns(void) {
    return (LONGLONG)(seconds_now() * 1e7);
}

static DWORD WINAPI frame_clock_main(void *arg) {
    FrameClock *c = arg;
    HANDLE timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!timer) {
        timer = CreateWaitableTimerExW(NULL, NULL, 0, TIMER_ALL_ACCESS);
    }
    if (!timer) {
        return 0;
    }
    HANDLE handles[2] = { c->stop, timer };
    LONGLONG next = now_100ns();
    LONGLONG checked = 0;
    int hz = c->fps;
    for (;;) {
        LONGLONG now = now_100ns();
        // The window may move to a monitor with another rate.
        if (c->fps <= 0 && now - checked >= 10000000) {
            hz = monitor_hz(c->hwnd);
            checked = now;
        }
        LONGLONG period = 10000000 / (IsIconic(c->hwnd) && hz > 30 ? 30 : hz); // nobody sees it minimized
        next += period;
        if (next <= now) {
            next = now + period;
        }
        LARGE_INTEGER due = { .QuadPart = now - next };
        if (!SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE) ||
            WaitForMultipleObjects(2, handles, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) {
            break;
        }
        if (!InterlockedExchange(&c->pending, 1) && !PostMessageW(c->hwnd, WM_TIMER, VULKAN_TIMER, 0)) {
            InterlockedExchange(&c->pending, 0);
        }
    }
    CloseHandle(timer);
    return 0;
}

static void frame_clock_stop(FrameClock *c) {
    if (c->thread) {
        SetEvent(c->stop);
        WaitForSingleObject(c->thread, INFINITE);
        CloseHandle(c->thread);
        c->thread = NULL;
    }
    if (c->stop) {
        CloseHandle(c->stop);
        c->stop = NULL;
    }
    c->pending = 0;
}

static void frame_clock_start(FrameClock *c) {
    c->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    c->thread = c->stop ? CreateThread(NULL, 0, frame_clock_main, c, 0, NULL) : NULL;
    if (!c->thread) {
        frame_clock_stop(c);
    }
}

// Vulkan views animate, so repaint at the app's FPS (the monitor's rate by default) while one is on screen.
static void sync_frame_clock(Ui *ui) {
    bool any = false;
    for (size_t i = 0; i < ui->nodes_len && !any; i++) {
        any = ui->nodes[i].vk != NULL;
    }
    if (any && !ui->clock.thread) {
        frame_clock_start(&ui->clock);
    } else if (!any) {
        frame_clock_stop(&ui->clock);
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
    ui->cursor = system_cursor(ui->cursor_kind);
    sync_frame_clock(ui);
    return true;
}

Ui *ui_create(HWND hwnd, const App *app, AsyncHandler handler, ChangeHandler change_handler, UINT dpi) {
    Ui *ui = calloc(1, sizeof(*ui));
    if (!ui) {
        return NULL;
    }
    ui->hwnd = hwnd;
    ui->handler = handler;
    ui->change_handler = change_handler;
    ui->dpi = (float)dpi;
    ui->pressed = -1;
    ui->hot = -1;
    ui->focused = -1;
    ui->nav = -1;
    ui->has_focus = GetFocus() == hwnd;
    ui->app_style = app->style;
    ui->app_mobile = app->mobile;
    ui->app_has_mobile = app->has_mobile;
    apply_app_style(ui, &ui->app_style);

    if (!load_factories(ui)) {
        ui_destroy(ui);
        return NULL;
    }
    ui->font = system_font(ui->dwrite);

    measure_line(ui, &(Style){ 0 }, &ui->line_height, &ui->line_baseline);

    ui->transparent = app->transparent;
    ui->clock.hwnd = hwnd;
    ui->clock.fps = app->fps > 0 ? app->fps : 0;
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
    if (ui->pressed >= 0) {
        ui->pressed = -1;
        ReleaseCapture();
    }
    ui->hot = -1;
    free_nodes(ui);
    if (!build_nodes(ui, children, len)) {
        free_nodes(ui);
        fprintf(stderr, "gui: out of memory while switching pages\n");
    }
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
    InvalidateRect(ui->hwnd, NULL, FALSE);
}

void ui_destroy(Ui *ui) {
    if (!ui) {
        return;
    }
    frame_clock_stop(&ui->clock);
    free_nodes(ui);

    release_target(ui);
    if (ui->font) {
        IDWriteTextFormat_Release(ui->font);
    }
    if (ui->dwrite) {
        IDWriteFactory_Release(ui->dwrite);
    }
    if (ui->d2d) {
        ID2D1Factory_Release(ui->d2d);
    }
    if (ui->dwrite_dll) {
        FreeLibrary(ui->dwrite_dll);
    }
    if (ui->d2d1_dll) {
        FreeLibrary(ui->d2d1_dll);
    }
    free(ui);
}

static D2D1_COLOR_F window_background(uint32_t color) {
    COLORREF sys = GetSysColor(COLOR_WINDOW);
    D2D1_COLOR_F base = {
        (float)GetRValue(sys) / 255.0f, (float)GetGValue(sys) / 255.0f, (float)GetBValue(sys) / 255.0f, 1,
    };
    D2D1_COLOR_F c = rgba(color);
    D2D1_COLOR_F out = {
        c.r * c.a + base.r * (1 - c.a),
        c.g * c.a + base.g * (1 - c.a),
        c.b * c.a + base.b * (1 - c.a),
        1,
    };
    return out;
}

void ui_paint(Ui *ui) {
    InterlockedExchange(&ui->clock.pending, 0);
    if (ui->dirty) {
        ui->dirty = false;
        layout(ui, client_width(ui), client_height(ui));
    }
    if (!ui->target && !create_target(ui)) {
        return;
    }

    ID2D1HwndRenderTarget_BeginDraw(ui->target);
    D2D1_COLOR_F clear = ui->transparent ? rgba(ui->background) : window_background(ui->background);
    ID2D1HwndRenderTarget_Clear(ui->target, &clear);
    float width = client_width(ui);
    for (size_t i = 0; i < ui->nodes_len; i++) {
        Node *n = &ui->nodes[ui->order[i]];
        if (n->hidden) {
            continue;
        }
        // Skip what is scrolled or laid out off screen; Vulkan views still draw to keep their frames going.
        if (n->kind != ELEMENT_VULKAN &&
            (n->rect.right < 0 || n->rect.left > width || n->rect.bottom < 0 || n->rect.top > ui->layout_h)) {
            continue;
        }
        draw_node(ui, n);
    }
    D2D1_MATRIX_3X2_F identity = { .m11 = 1, .m22 = 1 };
    ID2D1HwndRenderTarget_SetTransform(ui->target, &identity);
    if (ui->nav >= 0 && !ui->nodes[ui->nav].hidden) {
        const Node *n = &ui->nodes[ui->nav];
        float r = n->style.border_radius_top_left;
        D2D1_ROUNDED_RECT ring = { { n->seen.left - 2.5f, n->seen.top - 2.5f, n->seen.right + 2.5f, n->seen.bottom + 2.5f }, r, r };
        D2D1_COLOR_F c = rgba(FOCUS_COLOR);
        ID2D1SolidColorBrush_SetColor(ui->brush, &c);
        ID2D1HwndRenderTarget_DrawRoundedRectangle(ui->target, &ring, (ID2D1Brush *)ui->brush, 3, NULL);
    }

    if (ID2D1HwndRenderTarget_EndDraw(ui->target, NULL, NULL) == D2DERR_RECREATE_TARGET) {
        release_target(ui);
        InvalidateRect(ui->hwnd, NULL, FALSE);
    }
}

void ui_resize(Ui *ui, UINT width, UINT height) {
    if (ui->target) {
        D2D1_SIZE_U size = { width, height };
        ID2D1HwndRenderTarget_Resize(ui->target, &size);
    }
    layout(ui, (float)width * BASE_DPI / ui->dpi, (float)height * BASE_DPI / ui->dpi);
}

void ui_set_dpi(Ui *ui, UINT dpi) {
    ui->dpi = (float)dpi;
    if (ui->target) {
        ID2D1HwndRenderTarget_SetDpi(ui->target, ui->dpi, ui->dpi);
    }
}

bool ui_drag_at(Ui *ui, int x, int y) {
    return drag_hit(ui, hit_test(ui, x, y));
}

void ui_mouse_down(Ui *ui, int x, int y) {
    if (ui->nav >= 0) {
        ui->nav = -1;
        InvalidateRect(ui->hwnd, NULL, FALSE);
    }
    ptrdiff_t hit = hit_test(ui, x, y);
    if (hit >= 0 && ui->nodes[hit].kind == ELEMENT_INPUT) {
        Node *n = &ui->nodes[hit];
        n->caret = input_hit(n, (float)x * BASE_DPI / ui->dpi);
        set_focus(ui, hit);
    } else {
        set_focus(ui, -1);
    }

    if (hit < 0 || !ui->nodes[hit].on_click) {
        return;
    }
    ui->pressed = hit;
    SetCapture(ui->hwnd);
}

void ui_mouse_up(Ui *ui, int x, int y) {
    ptrdiff_t pressed = ui->pressed;
    if (pressed < 0) {
        return;
    }
    ui->pressed = -1;
    ReleaseCapture();
    if (hit_test(ui, x, y) == pressed && ui->handler) {
        ui->handler(ui->nodes[pressed].on_click);
    }
}

void ui_cancel_press(Ui *ui) {
    ui->pressed = -1;
}

void ui_set_text(Ui *ui, uintptr_t id, const wchar_t *text, size_t len) {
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
        shape_node(ui, n);
    }
    InvalidateRect(ui->hwnd, NULL, FALSE);
}

void ui_set_input(Ui *ui, uintptr_t id, const wchar_t *text, size_t len) {
    if (id >= ui->nodes_len || ui->nodes[id].kind != ELEMENT_INPUT) {
        return;
    }
    Node *n = &ui->nodes[id];
    n->value_len = 0;
    if (input_reserve(n, len)) {
        memcpy(n->value, text, len * sizeof(wchar_t));
        n->value_len = len;
    }
    n->caret = n->value_len;
    input_relayout(ui, n);
    ui->dirty = true;
    InvalidateRect(ui->hwnd, NULL, FALSE);
}

void ui_char(Ui *ui, wchar_t c) {
    if (ui->focused < 0) {
        return;
    }
    Node *n = &ui->nodes[ui->focused];

    if (IS_HIGH_SURROGATE(c)) {
        ui->pending_high = c;
        return;
    }
    if (IS_LOW_SURROGATE(c)) {
        if (ui->pending_high) {
            wchar_t pair[2] = { ui->pending_high, c };
            ui->pending_high = 0;
            input_insert(ui, n, pair, 2);
        }
        return;
    }
    ui->pending_high = 0;

    switch (c) {
    case 0x08:
        input_erase(ui, n, prev_pos(n, n->caret), n->caret);
        return;
    case 0x16:
        input_paste(ui, n);
        return;
    }
    if (c < 0x20 || c == 0x7F) {
        return;
    }
    input_insert(ui, n, &c, 1);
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
    InvalidateRect(ui->hwnd, NULL, FALSE);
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

static bool nav_key(Ui *ui, UINT key) {
    if (key == VK_TAB) {
        return nav_tab(ui, GetKeyState(VK_SHIFT) < 0);
    }
    if (ui->nav < 0) {
        return false;
    }
    switch (key) {
    case VK_UP:    nav_move(ui, 0, -1); return true;
    case VK_DOWN:  nav_move(ui, 0, 1);  return true;
    case VK_LEFT:  nav_move(ui, -1, 0); return true;
    case VK_RIGHT: nav_move(ui, 1, 0);  return true;
    case VK_RETURN:
    case VK_SPACE:
        if (ui->handler && ui->nodes[ui->nav].on_click) {
            ui->handler(ui->nodes[ui->nav].on_click);
        }
        return true;
    case VK_ESCAPE:
        nav_set(ui, -1);
        return true;
    }
    return false;
}

bool ui_key_down(Ui *ui, UINT key) {
    if (nav_key(ui, key)) {
        return true;
    }
    if (ui->focused < 0) {
        return false;
    }
    Node *n = &ui->nodes[ui->focused];
    switch (key) {
    case VK_LEFT:
        input_move(ui, n, prev_pos(n, n->caret));
        return true;
    case VK_RIGHT:
        input_move(ui, n, next_pos(n, n->caret));
        return true;
    case VK_HOME:
        input_move(ui, n, 0);
        return true;
    case VK_END:
        input_move(ui, n, n->value_len);
        return true;
    case VK_DELETE:
        input_erase(ui, n, n->caret, next_pos(n, n->caret));
        return true;
    case VK_RETURN:
        if (ui->handler && n->on_submit) {
            ui->handler(n->on_submit);
        }
        return true;
    }
    return false;
}

void ui_timer(Ui *ui, UINT_PTR id) {
    if (id == VULKAN_TIMER) {
        InvalidateRect(ui->hwnd, NULL, FALSE);
        return;
    }
    if (id == CARET_TIMER) {
        ui->caret_on = !ui->caret_on;
        InvalidateRect(ui->hwnd, NULL, FALSE);
    }
}

void ui_window_focus(Ui *ui, bool focused) {
    ui->has_focus = focused;
    caret_restart(ui);
}

void ui_mouse_move(Ui *ui, int x, int y) {
    ui->pointer_x = x;
    ui->pointer_y = y;
    ui->has_pointer = true;
    if (!ui->track) {
        return;
    }
    if (!ui->tracking) {
        TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, ui->hwnd, 0 };
        ui->tracking = TrackMouseEvent(&t);
    }
    set_hot(ui, hit_test(ui, x, y), true);
}

void ui_mouse_leave(Ui *ui) {
    ui->tracking = false;
    ui->has_pointer = false;
    set_hot(ui, -1, false);
}

bool ui_scroll(Ui *ui, double notches) {
    float before = ui->scroll_y;
    ui->scroll_y += (float)notches * ui->line_height * 3;
    place_roots(ui);
    if (ui->scroll_y == before) {
        return false;
    }
    if (ui->has_pointer && ui->track) {
        set_hot(ui, hit_test(ui, ui->pointer_x, ui->pointer_y), true);
    }
    InvalidateRect(ui->hwnd, NULL, FALSE);
    return true;
}

bool ui_set_cursor(Ui *ui) {
    SetCursor(ui->cursor);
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
