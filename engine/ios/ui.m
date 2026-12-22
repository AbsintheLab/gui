#import <CoreText/CoreText.h>
#import <UIKit/UIKit.h>
#include "engine/shared/ui/utf.c"

// Text, shaped by CoreText in the system font at the size people chose for reading (Dynamic Type).

static CTFontRef       text_face;
static CFDictionaryRef text_attributes;

static void text_font(Ui *ui) {
    if (text_face) {
        CFRelease(text_attributes);
        CFRelease(text_face);
    }
    text_face = (CTFontRef)CFBridgingRetain([UIFont preferredFontForTextStyle:UIFontTextStyleBody]);
    const void *keys[] = { kCTFontAttributeName, kCTForegroundColorFromContextAttributeName };
    const void *values[] = { text_face, kCFBooleanTrue };
    text_attributes = CFDictionaryCreate(NULL, keys, values, 2, &kCFTypeDictionaryKeyCallBacks,
                                         &kCFTypeDictionaryValueCallBacks);
    float height = (float)(CTFontGetAscent(text_face) + CTFontGetDescent(text_face) + CTFontGetLeading(text_face));
    ui->ascent = (float)CTFontGetAscent(text_face);
    ui->line_height = ceilf(height * ui->scale) / ui->scale; // whole pixels, so every line is as sharp
}

static CFStringRef text_string(const char *utf8, size_t len) {
    CFStringRef s = CFStringCreateWithBytes(NULL, (const UInt8 *)utf8, (CFIndex)len, kCFStringEncodingUTF8, false);
    if (s) {
        return s;
    }
    UniChar *units = malloc((len + 1) * sizeof(*units)); // some of it is not UTF-8
    if (!units) {
        return NULL;
    }
    s = CFStringCreateWithCharacters(NULL, units, (CFIndex)utf16_from(utf8, len, units));
    free(units);
    return s;
}

static void lines_free(TextShape *s) {
    for (size_t i = 0; i < s->lines_len; i++) {
        CFRelease(s->lines[i]);
    }
    free(s->lines);
    s->lines = NULL;
    s->lines_len = 0;
}

// Breaks the text at t->wrap, if it is set, and at its own line breaks; sets the size it takes.
static void text_lines(Ui *ui, TextLayout *t) {
    TextShape *s = &t->shape;
    lines_free(s);
    t->width = 0;
    t->height = ui->line_height;
    CFIndex total = s->str ? CFAttributedStringGetLength(s->str) : 0;
    if (total == 0) {
        return;
    }
    bool single = t->wrap <= 0 && !memchr(t->utf8, '\n', t->len) && !memchr(t->utf8, '\r', t->len);
    if (!single && !s->setter) {
        s->setter = CTTypesetterCreateWithAttributedString(s->str);
        if (!s->setter) {
            return;
        }
    }
    double limit = t->wrap > 0 ? ceilf(t->wrap * ui->scale) / ui->scale : 1e7;
    size_t cap = 0;
    for (CFIndex start = 0, count; start < total; start += count) {
        CTLineRef line;
        if (single) {
            count = total;
            line = CTLineCreateWithAttributedString(s->str);
        } else {
            count = CTTypesetterSuggestLineBreak(s->setter, start, limit);
            if (count <= 0) {
                count = total - start;
            }
            line = CTTypesetterCreateLine(s->setter, CFRangeMake(start, count));
        }
        if (!line) {
            break;
        }
        if (s->lines_len == cap) {
            cap = single ? 1 : cap ? cap * 2 : 4;
            CTLineRef *grown = realloc(s->lines, cap * sizeof(*grown));
            if (!grown) {
                CFRelease(line);
                break;
            }
            s->lines = grown;
        }
        s->lines[s->lines_len++] = line;
        double width = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
        if (t->wrap > 0) {
            width -= CTLineGetTrailingWhitespaceWidth(line);
        }
        t->width = maxf(t->width, (float)width);
    }
    char last = t->utf8[t->len - 1];
    size_t lines = s->lines_len + (last == '\n' || last == '\r'); // ends in an empty line
    t->height = (float)(lines > 0 ? lines : 1) * ui->line_height;
}

static void text_shape(Ui *ui, TextLayout *const *texts, size_t len) {
    for (size_t i = 0; i < len; i++) {
        TextLayout *t = texts[i];
        CFStringRef s = text_string(t->utf8, t->len);
        t->shape = (TextShape){ .str = s ? CFAttributedStringCreate(NULL, s, text_attributes) : NULL };
        if (s) {
            CFRelease(s);
        }
        t->wrap = 0;
        text_lines(ui, t);
    }
}

static void text_wrap(Ui *ui, TextLayout *t) {
    text_lines(ui, t);
}

static void text_free(TextLayout *t) {
    lines_free(&t->shape);
    if (t->shape.setter) {
        CFRelease(t->shape.setter);
    }
    if (t->shape.str) {
        CFRelease(t->shape.str);
    }
    t->shape = (TextShape){ 0 };
}

// Only inputs have a caret, and they are a single line.
static float text_caret(const Ui *ui, const TextLayout *t, size_t at) {
    (void)ui;
    if (t->shape.lines_len == 0) {
        return 0;
    }
    return (float)CTLineGetOffsetForStringIndex(t->shape.lines[0], utf16_count(t->utf8, at), NULL);
}

static size_t text_hit(const Ui *ui, const TextLayout *t, float x) {
    (void)ui;
    if (t->shape.lines_len == 0) {
        return 0;
    }
    CFIndex at = CTLineGetStringIndexForPosition(t->shape.lines[0], CGPointMake(x, 0));
    return at == kCFNotFound || at < 0 ? 0 : utf8_offset(t->utf8, t->len, (int32_t)at);
}

// The whole character at a UTF-16 unit, as people see it.
static CFRange text_character(const TextLayout *t, CFIndex at) {
    CFStringRef s = t->shape.str ? CFAttributedStringGetString(t->shape.str) : NULL;
    if (!s || at < 0 || at >= CFStringGetLength(s)) {
        return CFRangeMake(at < 0 ? 0 : at, 0);
    }
    return CFStringGetRangeOfComposedCharactersAtIndex(s, at);
}

static size_t text_prev(const TextLayout *t, size_t at) {
    return utf8_offset(t->utf8, t->len, (int32_t)text_character(t, utf16_count(t->utf8, at) - 1).location);
}

static size_t text_next(const TextLayout *t, size_t at) {
    CFRange r = text_character(t, utf16_count(t->utf8, at));
    return utf8_offset(t->utf8, t->len, (int32_t)(r.location + r.length));
}

// Drawing: CoreGraphics on the tile being drawn (page.m), in the page's coordinates.

static CGContextRef canvas;

static void set_fill(uint32_t c) {
    CGContextSetRGBFillColor(canvas, (c >> 24 & 0xFF) / 255.0, (c >> 16 & 0xFF) / 255.0, (c >> 8 & 0xFF) / 255.0,
                             (c & 0xFF) / 255.0);
}

static float snapped(const Ui *ui, float v) {
    return roundf(v * ui->scale) / ui->scale;
}

// Edges sit on whole pixels, so they are sharp and neighbouring boxes touch. A line thinner than a
// pixel still shows.
static CGRect snap(const Ui *ui, Rect r) {
    float left = snapped(ui, r.left), top = snapped(ui, r.top);
    float width = snapped(ui, r.right) - left, height = snapped(ui, r.bottom) - top;
    if (width <= 0 && r.right > r.left) {
        width = 1 / ui->scale;
    }
    if (height <= 0 && r.bottom > r.top) {
        height = 1 / ui->scale;
    }
    return CGRectMake(left, top, width, height);
}

static bool uniform(Radii r) {
    return r.top_left == r.top_right && r.top_left == r.bottom_right && r.top_left == r.bottom_left;
}

static void add_shape(CGMutablePathRef p, CGRect r, Radii radii) {
    CGFloat left = CGRectGetMinX(r), top = CGRectGetMinY(r), right = CGRectGetMaxX(r), bottom = CGRectGetMaxY(r);
    if (square(radii)) {
        CGPathAddRect(p, NULL, r);
        return;
    }
    CGPathMoveToPoint(p, NULL, left + radii.top_left, top);
    CGPathAddArcToPoint(p, NULL, right, top, right, bottom, radii.top_right);
    CGPathAddArcToPoint(p, NULL, right, bottom, left, bottom, radii.bottom_right);
    CGPathAddArcToPoint(p, NULL, left, bottom, left, top, radii.bottom_left);
    CGPathAddArcToPoint(p, NULL, left, top, right, top, radii.top_left);
    CGPathCloseSubpath(p);
}

static CGPathRef shape_create(CGRect r, Radii radii) {
    CGMutablePathRef p = CGPathCreateMutable();
    add_shape(p, r, radii);
    return p;
}

static void put_shape(CGRect r, Radii radii) {
    CGPathRef p = shape_create(r, radii);
    CGContextBeginPath(canvas);
    CGContextAddPath(canvas, p);
    CGPathRelease(p);
}

static void draw_box(Ui *ui, Rect r, Radii radii, uint32_t color) {
    set_fill(color);
    if (square(radii)) {
        CGContextFillRect(canvas, snap(ui, r));
        return;
    }
    put_shape(snap(ui, r), radii);
    CGContextFillPath(canvas);
}

static void draw_border(Ui *ui, Rect r, Radii radii, float width, uint32_t color) {
    float w = maxf(snapped(ui, width), 1 / ui->scale);
    CGRect box = CGRectInset(snap(ui, r), w / 2, w / 2);
    if (CGRectIsNull(box)) {
        draw_box(ui, r, radii, color); // all border
        return;
    }
    CGContextSetRGBStrokeColor(canvas, (color >> 24 & 0xFF) / 255.0, (color >> 16 & 0xFF) / 255.0,
                               (color >> 8 & 0xFF) / 255.0, (color & 0xFF) / 255.0);
    CGContextSetLineWidth(canvas, w);
    put_shape(box, radii);
    CGContextStrokePath(canvas);
}

static void draw_text(Ui *ui, const TextLayout *t, float x, float y, uint32_t color, const Rect *clip) {
    const TextShape *s = &t->shape;
    if (!t->shaped || s->lines_len == 0) {
        return;
    }
    if (clip) {
        CGContextSaveGState(canvas);
        CGContextClipToRect(canvas, snap(ui, *clip));
    }
    set_fill(color);
    CGContextSetTextMatrix(canvas, CGAffineTransformMakeScale(1, -1));
    // Only the lines that show, with one to spare for what sticks out of its line.
    CGRect shown = CGContextGetClipBoundingBox(canvas);
    if (!CGRectIsEmpty(shown)) {
        float first = floorf(((float)CGRectGetMinY(shown) - y) / ui->line_height) - 1;
        float last = floorf(((float)CGRectGetMaxY(shown) - y) / ui->line_height) + 1;
        for (size_t i = first > 0 ? (size_t)first : 0; i < s->lines_len && (float)i <= last; i++) {
            float baseline = y + (float)i * ui->line_height + ui->ascent;
            CGContextSetTextPosition(canvas, snapped(ui, x), snapped(ui, baseline));
            CTLineDraw(s->lines[i], canvas);
        }
    }
    if (clip) {
        CGContextRestoreGState(canvas);
    }
}

// Where a Vulkan view's pixels go: its content box, with corners that follow the box's own.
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

// The view's pixels lie over the tiles, and what is above it lies over them (GuiFrame). So nothing
// that comes after it is drawn on the tile where they are.
static void draw_vulkan(Ui *ui, Node *n) {
    CGRect box = snap(ui, frame_box(n));
    if (!n->frame.view || box.size.width <= 0 || box.size.height <= 0) {
        return;
    }
    CGMutablePathRef p = CGPathCreateMutable();
    CGPathAddRect(p, NULL, CGRectUnion(CGContextGetClipBoundingBox(canvas), CGRectInset(box, -1, -1)));
    add_shape(p, box, frame_radii(n));
    CGContextBeginPath(canvas);
    CGContextAddPath(canvas, p);
    CGContextEOClip(canvas);
    CGPathRelease(p);
}

static void frame_free(Frame *f) {
    if (f->view) {
        UIView *view = CFBridgingRelease(f->view);
        [view removeFromSuperview];
        f->view = NULL;
    }
}
