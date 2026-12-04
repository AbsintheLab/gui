#pragma once
#ifndef ENGINE_WINDOWS_UI_H
#define ENGINE_WINDOWS_UI_H

#include "engine/windows/platform.h"
#include "types/app.h"

typedef struct Ui Ui;

Ui  *ui_create(HWND hwnd, const App *app, AsyncHandler handler, ChangeHandler change_handler, UINT dpi);
void ui_destroy(Ui *ui);
void ui_paint(Ui *ui);
void ui_resize(Ui *ui, UINT width, UINT height);
void ui_set_dpi(Ui *ui, UINT dpi);
void ui_mouse_down(Ui *ui, int x, int y);
void ui_mouse_up(Ui *ui, int x, int y);
void ui_cancel_press(Ui *ui);
void ui_mouse_move(Ui *ui, int x, int y);
void ui_mouse_leave(Ui *ui);
void ui_char(Ui *ui, wchar_t c);
bool ui_key_down(Ui *ui, UINT key);
void ui_timer(Ui *ui, UINT_PTR id);
void ui_window_focus(Ui *ui, bool focused);
bool ui_set_cursor(Ui *ui);
void ui_set_text(Ui *ui, uintptr_t id, const wchar_t *text, size_t len);

#endif
