#include <stdio.h>
#include "engine/shared/engine.h"

void engine_start(App *app) {
    printf("android\n");
}

void engine_set_text(uintptr_t id, const char *text, size_t len) {
}

void engine_set_texts(const char *records, size_t size) {
    (void)records;
    (void)size;
}

bool engine_set_root(Element *children, size_t len, const AsyncFunc *tasks, size_t tasks_len) {
    return false;
}

bool engine_update_root(Element *children, size_t len) {
    (void)children;
    (void)len;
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

void engine_window_command(int32_t command) {
    (void)command;
}

void engine_set_mouse_lock(bool lock) {
    (void)lock;
}

void engine_web(uint64_t view_id, int32_t op, const char *arg, size_t arg_len) {
    (void)view_id;
    (void)op;
    (void)arg;
    (void)arg_len;
}

bool engine_audio_load(uint64_t sound_id, const char *path, size_t path_len, bool stream, const char **error) {
    (void)sound_id;
    (void)path;
    (void)path_len;
    (void)stream;
    *error = "audio is not supported on this platform";
    return false;
}

void engine_audio(uint64_t sound_id, int32_t op, float value) {
    (void)sound_id;
    (void)op;
    (void)value;
}

bool engine_audio_playing(uint64_t sound_id) {
    (void)sound_id;
    return false;
}
