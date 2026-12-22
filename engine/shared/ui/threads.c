#include <pthread.h>
#include <stdlib.h>
#include <string.h>

// What Go calls on the touch platforms, from any goroutine: each hands its work to the UI thread.
// The daemon includes this after its async.c and ui.c, and defines the three functions below.

static void main_async(void *data, void (*fn)(void *)); // runs fn on the UI thread, in order
static void host_window_command(int32_t command);       // a GUI_WINDOW_*
static void host_mouse_lock(bool lock);

typedef struct {
    size_t size;
    char   records[];
} TextBatch;

typedef struct {
    Element         *children;
    size_t           len;
    const AsyncFunc *tasks;
    size_t           tasks_len;
    bool             keep; // same page: keep its tasks, scroll and focus
    bool             done;
    bool             applied;
} RootUpdate;

typedef struct {
    uint64_t     view_id;
    const Scene *scene;
    bool         done;
    bool         applied;
} ViewApply;

typedef struct {
    uint64_t id;
    int32_t  op;
    float    position[3];
    int32_t  animation;
} InstanceUpdate;

typedef struct {
    uint64_t    id;
    SceneCamera camera;
} CameraUpdate;

typedef struct {
    uint64_t id;
    int32_t  op;
    char     arg[];
} WebCommand;

// engine_running is read by other threads; everything else here is UI-thread only.
static pthread_mutex_t engine_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  engine_done = PTHREAD_COND_INITIALIZER;
static bool            engine_running;
static Ui             *engine_ui;
static AsyncScheduler *app_async;
static AsyncScheduler *page_async; // the shown page's tasks

// Hands fn to the UI thread while the window is open; false if it is not, and data is the caller's.
static bool engine_post(void *data, void (*fn)(void *)) {
    pthread_mutex_lock(&engine_lock);
    bool running = engine_running;
    if (running) {
        main_async(data, fn);
    }
    pthread_mutex_unlock(&engine_lock);
    return running;
}

// As engine_post, and waits until fn sets *done with engine_finish.
static bool engine_call(void *data, void (*fn)(void *), const bool *done) {
    pthread_mutex_lock(&engine_lock);
    bool running = engine_running;
    if (running) {
        main_async(data, fn);
        while (!*done) {
            pthread_cond_wait(&engine_done, &engine_lock);
        }
    }
    pthread_mutex_unlock(&engine_lock);
    return running;
}

static void engine_finish(bool *done) {
    pthread_mutex_lock(&engine_lock);
    *done = true;
    pthread_cond_broadcast(&engine_done);
    pthread_mutex_unlock(&engine_lock);
}

static void on_set_texts(void *data) {
    TextBatch *b = data;
    size_t at = 0;
    while (engine_ui && at + 16 <= b->size) {
        uint64_t id, len;
        memcpy(&id, b->records + at, 8);
        memcpy(&len, b->records + at + 8, 8);
        at += 16;
        if (len > b->size - at) {
            break;
        }
        if (id >> 63) {
            ui_set_input(engine_ui, (uintptr_t)(id & INT64_MAX), b->records + at, (size_t)len);
        } else {
            ui_set_text(engine_ui, (uintptr_t)id, b->records + at, (size_t)len);
        }
        at += (size_t)len;
    }
    free(b);
}

void engine_set_texts(const char *records, size_t size) {
    TextBatch *b = malloc(sizeof(*b) + size);
    if (!b) {
        return;
    }
    b->size = size;
    memcpy(b->records, records, size);
    if (!engine_post(b, on_set_texts)) {
        free(b);
    }
}

static void on_set_root(void *data) {
    RootUpdate *u = data;
    if (engine_ui) {
        ui_set_root(engine_ui, u->children, u->len, u->keep);
        if (!u->keep) {
            async_scheduler_stop(page_async);
            page_async = async_scheduler_start(u->tasks, u->tasks_len, engine_async_handler());
        }
        u->applied = true;
    }
    engine_finish(&u->done);
}

bool engine_set_root(Element *children, size_t len, const AsyncFunc *tasks, size_t tasks_len) {
    RootUpdate u = { .children = children, .len = len, .tasks = tasks, .tasks_len = tasks_len };
    return engine_call(&u, on_set_root, &u.done) && u.applied;
}

bool engine_update_root(Element *children, size_t len) {
    RootUpdate u = { .children = children, .len = len, .keep = true };
    return engine_call(&u, on_set_root, &u.done) && u.applied;
}

static void on_view_apply(void *data) {
    ViewApply *u = data;
    u->applied = engine_ui && ui_view_apply(engine_ui, u->view_id, u->scene);
    engine_finish(&u->done);
}

bool engine_view_apply(uint64_t view_id, const Scene *additions) {
    ViewApply u = { .view_id = view_id, .scene = additions };
    return engine_call(&u, on_view_apply, &u.done) && u.applied;
}

static void on_instance(void *data) {
    InstanceUpdate *u = data;
    if (engine_ui) {
        ui_instance(engine_ui, u->id, u->op, u->position, u->animation);
    }
    free(u);
}

void engine_instance(uint64_t id, int32_t op, const float *position, int32_t animation) {
    InstanceUpdate *u = calloc(1, sizeof(*u));
    if (!u) {
        return;
    }
    u->id = id;
    u->op = op;
    u->animation = animation;
    if (position) {
        memcpy(u->position, position, sizeof(u->position));
    }
    if (!engine_post(u, on_instance)) {
        free(u);
    }
}

static void on_camera(void *data) {
    CameraUpdate *u = data;
    if (engine_ui) {
        ui_set_camera(engine_ui, u->id, &u->camera);
    }
    free(u);
}

void engine_set_camera(uint64_t id, const SceneCamera *camera) {
    CameraUpdate *u = malloc(sizeof(*u));
    if (!u) {
        return;
    }
    u->id = id;
    u->camera = *camera;
    if (!engine_post(u, on_camera)) {
        free(u);
    }
}

static void on_web(void *data) {
    WebCommand *c = data;
    if (engine_ui) {
        web_command(c->id, c->op, c->arg);
    }
    free(c);
}

// Never waited on: the UI thread may be waiting on Go.
void engine_web(uint64_t view_id, int32_t op, const char *arg, size_t arg_len) {
    WebCommand *c = malloc(sizeof(*c) + arg_len + 1);
    if (!c) {
        return;
    }
    c->id = view_id;
    c->op = op;
    if (arg_len > 0) {
        memcpy(c->arg, arg, arg_len);
    }
    c->arg[arg_len] = '\0';
    if (!engine_post(c, on_web)) {
        free(c);
    }
}

static void on_window_command(void *data) {
    host_window_command((int32_t)(intptr_t)data);
}

void engine_window_command(int32_t command) {
    engine_post((void *)(intptr_t)command, on_window_command);
}

static void on_mouse_lock(void *data) {
    host_mouse_lock(data != NULL);
}

void engine_set_mouse_lock(bool lock) {
    engine_post((void *)(intptr_t)lock, on_mouse_lock);
}

bool engine_audio_load(uint64_t sound_id, const char *path, size_t path_len, bool stream, const char **error) {
    return audio_load(sound_id, path, path_len, stream, error);
}

void engine_audio(uint64_t sound_id, int32_t op, float value) {
    audio_command(sound_id, op, value);
}

bool engine_audio_playing(uint64_t sound_id) {
    return audio_is_playing(sound_id);
}
