#include "engine/shared/engine.h"

static AsyncHandler  async_handler;
static ChangeHandler change_handler;
static KeyHandler    key_handler;
static MouseHandler  mouse_handler;
static WebHandler    web_handler;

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
    if (key_handler && (key || !down)) {
        key_handler(key, down);
    }
}

void engine_set_mouse_handler(MouseHandler handler) {
    mouse_handler = handler;
}

void engine_mouse(double dx, double dy, bool locked) {
    if (mouse_handler) {
        mouse_handler(dx, dy, locked);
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
