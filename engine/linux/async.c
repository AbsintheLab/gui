#include <errno.h>
#include <glib.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <time.h>
#include "engine/linux/async.h"

#define NS_PER_SEC    1000000000LL
#define NS_PER_MS     1000000LL
#define MIN_PERIOD_NS NS_PER_MS

typedef struct Task {
    struct AsyncScheduler *sched;
    uintptr_t fn_id;
    int64_t   period_ns;
    bool      await_end;
    bool      running;
    bool      pending;
} Task;

typedef struct {
    Task   *task;
    int64_t next_ns;
    bool    active;
} Trigger;

struct AsyncScheduler {
    AsyncHandler    handler;
    Task           *tasks;
    Trigger        *triggers;
    size_t          triggers_len;
    pthread_mutex_t lock;
    pthread_cond_t  wake;
    GThreadPool    *pool;
    pthread_t       thread;
    atomic_bool     stopping;
    atomic_int      refs;
};

static int64_t clock_ns(clockid_t clock) {
    struct timespec ts;
    clock_gettime(clock, &ts);
    return (int64_t)ts.tv_sec * NS_PER_SEC + ts.tv_nsec;
}

static int64_t mono_now_ns(void) {
    return clock_ns(CLOCK_MONOTONIC);
}

static int64_t wall_now_ns(void) {
    return clock_ns(CLOCK_REALTIME);
}

static int64_t sat_add(int64_t a, int64_t b) {
    if (b > 0 && a > INT64_MAX - b) {
        return INT64_MAX;
    }
    if (b < 0 && a < INT64_MIN - b) {
        return INT64_MIN;
    }
    return a + b;
}

static int64_t unix_to_mono(int64_t unix_ns, int64_t wall_now, int64_t mono_now) {
    int64_t delta = unix_ns < INT64_MIN + wall_now ? INT64_MIN : unix_ns - wall_now;
    return sat_add(mono_now, delta);
}

static int64_t next_on_grid(int64_t anchor, int64_t now, int64_t period, bool strict) {
    uint64_t behind = (uint64_t)now - (uint64_t)anchor;
    int64_t offset = (int64_t)(behind % (uint64_t)period);
    if (offset == 0 && !strict) {
        return now;
    }
    return sat_add(now, period - offset);
}

static void scheduler_release(AsyncScheduler *s) {
    if (atomic_fetch_sub(&s->refs, 1) != 1) {
        return;
    }
    pthread_cond_destroy(&s->wake);
    pthread_mutex_destroy(&s->lock);
    free(s->triggers);
    free(s->tasks);
    free(s);
}

static void run_task(gpointer data, gpointer user_data) {
    (void)user_data;
    Task *t = data;
    AsyncScheduler *s = t->sched;

    for (;;) {
        s->handler(t->fn_id);
        if (!t->await_end) {
            break;
        }

        pthread_mutex_lock(&s->lock);
        bool again = t->pending && !atomic_load(&s->stopping);
        t->pending = false;
        t->running = again;
        pthread_mutex_unlock(&s->lock);

        if (!again) {
            break;
        }
    }

    scheduler_release(s);
}

static void dispatch(AsyncScheduler *s, Task *t) {
    if (t->await_end) {
        pthread_mutex_lock(&s->lock);
        bool busy = t->running;
        if (busy) {
            t->pending = true;
        } else {
            t->running = true;
        }
        pthread_mutex_unlock(&s->lock);
        if (busy) {
            return;
        }
    }

    atomic_fetch_add(&s->refs, 1);
    if (!g_thread_pool_push(s->pool, t, NULL)) {
        if (t->await_end) {
            pthread_mutex_lock(&s->lock);
            t->running = false;
            t->pending = false;
            pthread_mutex_unlock(&s->lock);
        }
        scheduler_release(s);
    }
}

static bool wait_until(AsyncScheduler *s, int64_t deadline) {
    struct timespec ts = { deadline / NS_PER_SEC, deadline % NS_PER_SEC };
    pthread_mutex_lock(&s->lock);
    while (!atomic_load(&s->stopping) && pthread_cond_timedwait(&s->wake, &s->lock, &ts) != ETIMEDOUT) {
    }
    bool ok = !atomic_load(&s->stopping);
    pthread_mutex_unlock(&s->lock);
    return ok;
}

static void *scheduler_main(void *arg) {
    AsyncScheduler *s = arg;

    while (!atomic_load(&s->stopping)) {
        int64_t now = mono_now_ns();
        int64_t earliest = INT64_MAX;
        bool any = false;

        for (size_t i = 0; i < s->triggers_len; i++) {
            Trigger *tr = &s->triggers[i];
            if (!tr->active) {
                continue;
            }
            if (tr->next_ns <= now) {
                dispatch(s, tr->task);
                if (tr->task->period_ns == 0) {
                    tr->active = false;
                    continue;
                }
                tr->next_ns = next_on_grid(tr->next_ns, now, tr->task->period_ns, true);
            }
            any = true;
            if (tr->next_ns < earliest) {
                earliest = tr->next_ns;
            }
        }

        if (!any || !wait_until(s, earliest)) {
            break;
        }
    }
    return NULL;
}

AsyncScheduler *async_scheduler_start(const AsyncFunc *funcs, size_t len, AsyncHandler handler) {
    if (!handler || !funcs || len == 0) {
        return NULL;
    }

    size_t triggers_len = 0;
    for (size_t i = 0; i < len; i++) {
        triggers_len += (funcs[i].exec_in_ns && funcs[i].exec_in_len > 0) ? funcs[i].exec_in_len : 1;
    }

    AsyncScheduler *s = calloc(1, sizeof(*s));
    if (!s) {
        return NULL;
    }
    atomic_init(&s->refs, 1);
    atomic_init(&s->stopping, false);
    s->handler = handler;
    pthread_mutex_init(&s->lock, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&s->wake, &attr);
    pthread_condattr_destroy(&attr);

    s->tasks = calloc(len, sizeof(*s->tasks));
    s->triggers = calloc(triggers_len, sizeof(*s->triggers));
    if (!s->tasks || !s->triggers) {
        scheduler_release(s);
        return NULL;
    }

    int64_t mono_now = mono_now_ns();
    int64_t wall_now = wall_now_ns();

    for (size_t i = 0; i < len; i++) {
        const AsyncFunc *f = &funcs[i];
        Task *t = &s->tasks[i];
        t->sched = s;
        t->fn_id = f->fn_id;
        t->await_end = f->await_end;
        if (f->ticks_ns > 0) {
            t->period_ns = f->ticks_ns < MIN_PERIOD_NS ? MIN_PERIOD_NS : f->ticks_ns;
        }

        bool has_times = f->exec_in_ns && f->exec_in_len > 0;
        size_t anchors = has_times ? f->exec_in_len : 1;
        for (size_t j = 0; j < anchors; j++) {
            Trigger *tr = &s->triggers[s->triggers_len++];
            tr->task = t;
            tr->active = true;
            tr->next_ns = has_times ? unix_to_mono(f->exec_in_ns[j], wall_now, mono_now) : mono_now;
            if (tr->next_ns < mono_now) {
                tr->next_ns = t->period_ns > 0
                    ? next_on_grid(tr->next_ns, mono_now, t->period_ns, false)
                    : mono_now;
            }
        }
    }

    s->pool = g_thread_pool_new(run_task, NULL, -1, FALSE, NULL);
    if (!s->pool) {
        scheduler_release(s);
        return NULL;
    }
    if (pthread_create(&s->thread, NULL, scheduler_main, s) != 0) {
        g_thread_pool_free(s->pool, TRUE, FALSE);
        scheduler_release(s);
        return NULL;
    }
    return s;
}

void async_scheduler_stop(AsyncScheduler *s) {
    if (!s) {
        return;
    }
    pthread_mutex_lock(&s->lock);
    atomic_store(&s->stopping, true);
    pthread_cond_signal(&s->wake);
    pthread_mutex_unlock(&s->lock);
    pthread_join(s->thread, NULL);
    // Queued tasks still run and drop their refs; the pool frees itself when they finish.
    g_thread_pool_free(s->pool, FALSE, FALSE);
    scheduler_release(s);
}
