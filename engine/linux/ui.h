#pragma once
#ifndef ENGINE_LINUX_UI_H
#define ENGINE_LINUX_UI_H

#include <gtk/gtk.h>
#include "types/app.h"

typedef struct Ui Ui;

Ui  *ui_create(GtkWidget *widget, const App *app, AsyncHandler handler, ChangeHandler change_handler);
void ui_destroy(Ui *ui);
// keep: the same page updated, so its scroll and focus stay.
void ui_set_root(Ui *ui, const Element *children, size_t len, bool keep);
void ui_realize(Ui *ui);
void ui_paint(Ui *ui, cairo_t *cr);
void ui_resize(Ui *ui, int width, int height);
void ui_mouse_down(Ui *ui, float x, float y);
void ui_mouse_up(Ui *ui, float x, float y);
void ui_cancel_press(Ui *ui);
void ui_mouse_move(Ui *ui, float x, float y);
void ui_mouse_leave(Ui *ui);
// Scrolls the window's content by wheel notches (down positive); false if it did not move.
bool ui_scroll(Ui *ui, double notches);
bool ui_drag_at(Ui *ui, float x, float y);
bool ui_key_press(Ui *ui, GdkEventKey *e);
bool ui_key_release(Ui *ui, GdkEventKey *e);
bool ui_input_focused(Ui *ui);
void ui_restore_cursor(Ui *ui);
void ui_window_focus(Ui *ui, bool focused);
void ui_set_text(Ui *ui, uintptr_t id, const char *text, size_t len);
void ui_set_input(Ui *ui, uintptr_t id, const char *text, size_t len);
void ui_instance(Ui *ui, uint64_t id, int32_t op, const float *position, int32_t animation);
bool ui_view_apply(Ui *ui, uint64_t view_id, const Scene *additions);
void ui_set_camera(Ui *ui, uint64_t id, const SceneCamera *camera);

#endif
