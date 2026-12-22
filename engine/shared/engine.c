#include "engine/shared/engine.h"

static AsyncHandler  async_handler;
static ChangeHandler change_handler;
static KeyHandler    key_handler;
static MouseHandler  mouse_handler;
static MotionHandler motion_handler;
static WebHandler    web_handler;
static _Atomic(BackHandler) back_handler;

static GamepadHandler      gamepad_handler;
static GamepadFocusHandler gamepad_focus_handler;

void engine_set_async_handler(AsyncHandler handler) {
    async_handler = handler;
}

AsyncHandler engine_async_handler(void) {
    return async_handler;
}

void engine_set_change_handler(ChangeHandler handler) {
    change_handler = handler;
}

ChangeHandler engine_change_handler(void) {
    return change_handler;
}

void engine_set_key_handler(KeyHandler handler) {
    key_handler = handler;
}

KeyHandler engine_key_handler(void) {
    return key_handler;
}

void engine_key(const char *key, bool down) {
    if (key_handler && key) {
        key_handler(key, down);
    }
}

void engine_release_keys(void) {
    if (key_handler) {
        key_handler(NULL, false);
    }
}

void engine_set_mouse_handler(MouseHandler handler) {
    mouse_handler = handler;
}

void engine_set_motion_handler(MotionHandler handler) {
    motion_handler = handler;
}

void engine_mouse_motion(double dx, double dy, double x, double y) {
    if (motion_handler) {
        motion_handler(dx, dy, x, y);
    }
}

void engine_mouse(int32_t kind, double x, double y) {
    if (mouse_handler) {
        mouse_handler(kind, x, y);
    }
}

void engine_set_gamepad_handlers(GamepadHandler changed, GamepadFocusHandler focus) {
    gamepad_handler = changed;
    gamepad_focus_handler = focus;
}

void engine_gamepad(int32_t index, GamepadState *state) {
    if (gamepad_handler) {
        gamepad_handler(index, state);
    }
}

void engine_gamepad_focus(bool focused) {
    if (gamepad_focus_handler) {
        gamepad_focus_handler(focused);
    }
}

void engine_set_web_handler(WebHandler handler) {
    web_handler = handler;
}

void engine_web_event(uint64_t view_id, int32_t kind, const char *data) {
    if (web_handler) {
        web_handler(view_id, kind, data ? data : "");
    }
}

void engine_set_back_handler(BackHandler handler) {
    back_handler = handler;
}

bool engine_can_back(void) {
    return back_handler != NULL;
}

void engine_back(void) {
    BackHandler handler = back_handler;
    if (handler) {
        handler();
    }
}
