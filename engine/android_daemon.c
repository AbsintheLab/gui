#include <stdio.h>
#include "engine/shared/engine.h"

void engine_start(App *app) {
    printf("android\n");
}

void engine_set_text(uintptr_t id, const char *text, size_t len) {
}

bool engine_set_root(Element *children, size_t len) {
    return false;
}

bool engine_view_apply(uint64_t view_id, const Scene *additions) {
    (void)view_id;
    (void)additions;
    return false;
}

void engine_instance(uint64_t id, int32_t op, const float *position, int32_t animation) {
    (void)id;
    (void)op;
    (void)position;
    (void)animation;
}

void engine_set_camera(uint64_t id, const SceneCamera *camera) {
    (void)id;
    (void)camera;
}

void engine_set_mouse_lock(bool lock) {
    (void)lock;
}
