#include "engine/shared/engine.h"

static AsyncHandler  async_handler;
static ChangeHandler change_handler;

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
