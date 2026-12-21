#pragma once
#ifndef ENGINE_WINDOWS_UI_H
#define ENGINE_WINDOWS_UI_H

#include "engine/windows/platform.h"
#include "types/app.h"

typedef struct Ui Ui;

Ui  *ui_create(HWND hwnd, const App *app, AsyncHandler handler, ChangeHandler change_handler, UINT dpi);
void ui_destroy(Ui *ui);
// keep: the same page updated, so its scroll and focus stay.
void ui_set_root(Ui *ui, const Element *children, size_t len, bool keep);
void ui_paint(Ui *ui);
void ui_resize(Ui *ui, UINT width, UINT height);
void ui_set_dpi(Ui *ui, UINT dpi);
void ui_mouse_down(Ui *ui, int x, int y);
void ui_mouse_up(Ui *ui, int x, int y);
void ui_cancel_press(Ui *ui);
void ui_mouse_move(Ui *ui, int x, int y);
void ui_mouse_leave(Ui *ui);
// Scrolls the window's content by wheel notches (down positive); false if it did not move.
bool ui_scroll(Ui *ui, double notches);
void ui_char(Ui *ui, wchar_t c);
bool ui_key_down(Ui *ui, UINT key);
bool ui_input_focused(Ui *ui);
void ui_timer(Ui *ui, UINT_PTR id);
void ui_window_focus(Ui *ui, bool focused);
bool ui_set_cursor(Ui *ui);
bool ui_drag_at(Ui *ui, int x, int y);
void ui_set_text(Ui *ui, uintptr_t id, const wchar_t *text, size_t len);
void ui_set_input(Ui *ui, uintptr_t id, const wchar_t *text, size_t len);
void ui_instance(Ui *ui, uint64_t id, int32_t op, const float *position, int32_t animation);
bool ui_view_apply(Ui *ui, uint64_t view_id, const Scene *additions);
void ui_set_camera(Ui *ui, uint64_t id, const SceneCamera *camera);

#endif
