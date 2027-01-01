#pragma once
#ifndef ENGINE_SHARED_UI_UI_H
#define ENGINE_SHARED_UI_UI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "types/app.h"
#include "engine/shared/image.h"
#include "engine/shared/vulkan/vk.h"

// The UI of the touch platforms, Android and iOS: elements, layout, hover, focus and inputs. The
// system's own scroller moves the page, so every coordinate here is in the page: logical pixels
// from its top-left corner, wherever it is scrolled to. UI thread only.
//
// engine/<os>/ui.h defines FontFace, TextShape and Frame, what the system keeps for a font, for a
// shaped text and for a Vulkan view's pixels, and includes this file.

typedef struct Ui Ui;

typedef struct {
    float left, top, right, bottom;
} Rect;

typedef struct {
    float top_left, top_right, bottom_right, bottom_left;
} Radii;

// The system's font at a style's size and weight.
typedef struct Font {
    float        size;   // 0 = the system's
    int32_t      weight; // 0 = the system's
    float        ascent;
    float        line_height;
    FontFace     face;
    struct Font *next;
} Font;

typedef struct {
    char       *utf8;
    size_t      len;
    const Font *font;
    TextShape   shape;
    bool        shaped;
    float       natural; // width on one line
    float       wrap;    // the width it wraps at, or 0
    float       width;
    float       height;
} TextLayout;

typedef struct {
    ElementKind  kind;
    Style        style;
    Style        other; // the hover style, or the normal one while hovered
    uint8_t      hover_effect;
    bool         hovered;
    bool         has_hover;
    bool         hidden; // Display none, itself or an ancestor, or cut whole by one
    bool         clips;  // a Div whose content does not fit its height, so it cuts it
    Style       *alt;    // the other width class's style and hover (Mobile), or NULL
    ptrdiff_t    parent;
    size_t       end;
    uintptr_t    on_click;
    uintptr_t    on_change;
    uintptr_t    on_submit;
    size_t      *children;
    size_t       children_len;
    const Font  *font; // of a Text, Button or Input
    TextLayout  *text;
    TextLayout  *placeholder;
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
    Rect         seen;    // the part of rect that no ancestor cuts
    Rect         content; // from rect's corner
    float        baseline;
    Radii        radii;
    Radii        border_radii;
    float        border_width;
    VkView      *vk;
    Frame        frame;
    double       vk_start;
    uintptr_t    on_frame;
    uint64_t     view_id;
    Image       *image;
} Node;

struct Ui {
    AsyncHandler  handler;
    ChangeHandler change_handler;
    void         *web_parent;
    float         scale; // device pixels per logical pixel
    Font          font;  // the system's, and after it those that styles asked for
    uint32_t      background;
    float         pad_left, pad_top, pad_right, pad_bottom;         // the app's padding plus the insets
    float         inset_left, inset_top, inset_right, inset_bottom; // the safe area
    float         keyboard; // how much of the window's bottom the on-screen keyboard covers
    float         width;    // of the window
    float         height;
    float         content_h;
    float         scroll_y; // where the scroller is
    Style         app_style;
    Style         app_mobile;
    bool          app_has_mobile;
    bool          mobile; // the nodes hold their Mobile styles
    float         pointer_x, pointer_y;
    bool          has_pointer;
    Node         *nodes;
    size_t       *order; // by z-index
    size_t        nodes_len;
    size_t       *roots;
    size_t        roots_len;
    ptrdiff_t     pressed;
    ptrdiff_t     hot;
    bool          track; // some style depends on hover
    Cursor        app_cursor;
    ptrdiff_t     focused; // the input being edited, or -1
    ptrdiff_t     nav;     // the clickable node keyboard focus is on (Tab, arrows), or -1
    TextLayout  **reuse;   // texts a rebuild of the same page can take instead of shaping again
    size_t        reuse_len;
    size_t        reuse_at;
    bool          window_active;
    bool          caret_on;
    bool          animating;
    bool          dirty; // ui_flush has work to do
};

// Keys the UI acts on itself: focus moves and caret editing.
enum {
    UI_KEY_TAB,
    UI_KEY_UP,
    UI_KEY_DOWN,
    UI_KEY_LEFT,
    UI_KEY_RIGHT,
    UI_KEY_HOME,
    UI_KEY_END,
    UI_KEY_ENTER,
    UI_KEY_SPACE,
    UI_KEY_ESCAPE,
    UI_KEY_DELETE,
};

// The platform's side: its view...

static void host_layout(void); // calls ui_flush before the next frame, then draws it
static void host_redraw(Rect r);
static void host_scroll_to(float y, bool animated);
static void host_input_focus(bool focused); // the system keyboard follows the focused input
static void host_input_sync(void);          // its text or caret was changed by something else
static void host_blink(bool on);            // calls ui_blink twice a second while on
static void host_animate(bool on);          // draws every frame while on
static void host_background(uint32_t color);

// ...its text, in the system font at the size people chose...

static void   text_font(Ui *ui, Font *f); // sets face, ascent and line_height, also when they changed
static void   text_shape(Ui *ui, TextLayout *const *texts, size_t len); // sets shape, width and height
static void   text_wrap(Ui *ui, TextLayout *t);                         // at t->wrap; sets width and height
static void   text_free(TextLayout *t);
static float  text_caret(const Ui *ui, const TextLayout *t, size_t at);
static size_t text_hit(const Ui *ui, const TextLayout *t, float x);
// The caret moves by whole characters as people see them, so an emoji with a skin tone or a flag
// is one step.
static size_t text_prev(const TextLayout *t, size_t at);
static size_t text_next(const TextLayout *t, size_t at);

// ...and its drawing, called by ui_paint.

static void draw_box(Ui *ui, Rect r, Radii radii, uint32_t color);
static void draw_border(Ui *ui, Rect r, Radii radii, float width, uint32_t color);
static void draw_text(Ui *ui, const TextLayout *t, float x, float y, uint32_t color, const Rect *clip);
static void draw_image(Ui *ui, void *bitmap, Rect box, Radii radii, Rect whole); // cut to box
static void push_clip(Ui *ui, Rect r);
static void pop_clip(void);
static void draw_vulkan(Ui *ui, Node *n);
static void frame_free(Frame *f);

// web_parent is what browsers are put in, for browser_create.
Ui  *ui_create(const App *app, void *web_parent, float width, float height, float scale, AsyncHandler handler,
               ChangeHandler change);
void ui_destroy(Ui *ui);
// keep: the same page updated, so its scroll and focus stay.
void ui_set_root(Ui *ui, const Element *children, size_t len, bool keep);
// Shapes and lays out what changed.
void ui_flush(Ui *ui);
// How tall the scroller's content is, at least the window's height.
float ui_page_height(const Ui *ui);
void ui_scrolled(Ui *ui, float y);
// Draws what is inside dirty.
void ui_paint(Ui *ui, Rect dirty);
// Draws only what is above the node, inside dirty.
void ui_paint_above(Ui *ui, const Node *n, Rect dirty);
// Whether anything is above the node.
bool ui_covered(const Ui *ui, const Node *n);

void ui_resize(Ui *ui, float width, float height);
void ui_set_insets(Ui *ui, float left, float top, float right, float bottom);
void ui_set_keyboard(Ui *ui, float covered);
// The system's text size or the display's scale changed.
void ui_set_font(Ui *ui, float scale);

void ui_mouse_down(Ui *ui, float x, float y);
void ui_mouse_up(Ui *ui, float x, float y);
void ui_cancel_press(Ui *ui);
void ui_mouse_move(Ui *ui, float x, float y);
void ui_mouse_leave(Ui *ui);
Cursor ui_cursor_at(Ui *ui, float x, float y);
bool ui_key(Ui *ui, int key, bool shift);
// Puts keyboard focus on the first thing on screen that takes it, for a remote's arrows.
bool ui_nav_start(Ui *ui);
void ui_blink(Ui *ui);
void ui_window_focus(Ui *ui, bool focused);

bool ui_input_focused(const Ui *ui);
bool ui_input_at(Ui *ui, float x, float y);
void ui_blur(Ui *ui);
// The focused input's text: its bytes, and the caret as a byte offset.
const char *ui_input_value(const Ui *ui, size_t *len, size_t *caret);
// Replaces bytes from..to of the focused input with text (control characters dropped) and puts
// the caret after it.
void ui_input_replace(Ui *ui, size_t from, size_t to, const char *text, size_t len);
void ui_input_set_caret(Ui *ui, size_t caret);
// The byte offset of the focused input nearest to x.
size_t ui_input_offset_at(const Ui *ui, float x);
// Where the caret would be at a byte offset of the focused input.
Rect ui_input_caret(Ui *ui, size_t at);
// Whether another input follows the focused one, unless this one has an OnSubmit.
bool ui_input_has_next(const Ui *ui);
// Enter, or the on-screen keyboard's Next or Done: submits, and goes to the next input or lets go.
void ui_input_done(Ui *ui);

void ui_set_text(Ui *ui, uintptr_t id, const char *text, size_t len);
void ui_set_input(Ui *ui, uintptr_t id, const char *text, size_t len);
void ui_instance(Ui *ui, uint64_t id, int32_t op, const float *position, int32_t animation);
bool ui_view_apply(Ui *ui, uint64_t view_id, const Scene *additions);
void ui_set_camera(Ui *ui, uint64_t id, const SceneCamera *camera);

#endif
