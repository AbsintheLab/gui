#ifdef _WIN32

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdlib.h>
#include "engine_internal.h"

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

#define NS_PER_SEC    1000000000LL
#define NS_PER_MS     1000000LL
#define MIN_PERIOD_NS NS_PER_MS
#define FILETIME_TO_UNIX 116444736000000000LL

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
    AsyncHandler handler;
    Task    *tasks;
    Trigger *triggers;
    size_t   triggers_len;
    SRWLOCK  lock;
    HANDLE   stop_event;
    HANDLE   timer;       
    HANDLE   thread;
    volatile LONG stopping;
    volatile LONG refs;
};

static int64_t mono_now_ns(void) {
    static LARGE_INTEGER freq;  
    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
    }
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (c.QuadPart / freq.QuadPart) * NS_PER_SEC +
           (c.QuadPart % freq.QuadPart) * NS_PER_SEC / freq.QuadPart;
}

static int64_t wall_now_ns(void) {
    FILETIME ft;
    GetSystemTimePreciseAsFileTime(&ft);
    int64_t t = (int64_t)(((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime);
    return (t - FILETIME_TO_UNIX) * 100;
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
    uint64_t behind = (uint64_t)now - (uint64_t)anchor;  // exato, pois anchor <= now
    int64_t offset = (int64_t)(behind % (uint64_t)period);
    if (offset == 0 && !strict) {
        return now;
    }
    return sat_add(now, period - offset);
}

static void scheduler_release(AsyncScheduler *s) {
    if (InterlockedDecrement(&s->refs) != 0) {
        return;
    }
    if (s->timer) {
        CloseHandle(s->timer);
    }
    if (s->stop_event) {
        CloseHandle(s->stop_event);
    }
    free(s->triggers);
    free(s->tasks);
    free(s);
}

static void CALLBACK run_task(PTP_CALLBACK_INSTANCE instance, void *ctx) {
    Task *t = ctx;
    AsyncScheduler *s = t->sched;

    CallbackMayRunLong(instance);

    for (;;) {
        s->handler(t->fn_id);
        if (!t->await_end) {
            break;
        }

        AcquireSRWLockExclusive(&s->lock);
        bool again = t->pending && !s->stopping;
        t->pending = false;
        t->running = again;
        ReleaseSRWLockExclusive(&s->lock);

        if (!again) {
            break;
        }
    }

    scheduler_release(s);
}

static void dispatch(AsyncScheduler *s, Task *t) {
    if (t->await_end) {
        AcquireSRWLockExclusive(&s->lock);
        bool busy = t->running;
        if (busy) {
            t->pending = true;
        } else {
            t->running = true;
        }
        ReleaseSRWLockExclusive(&s->lock);
        if (busy) {
            return;
        }
    }

    InterlockedIncrement(&s->refs);
    if (!TrySubmitThreadpoolCallback(run_task, t, NULL)) {
        if (t->await_end) {
            AcquireSRWLockExclusive(&s->lock);
            t->running = false;
            t->pending = false;
            ReleaseSRWLockExclusive(&s->lock);
        }
        scheduler_release(s);
    }
}

static bool wait_until(AsyncScheduler *s, int64_t deadline) {
    int64_t delay = deadline - mono_now_ns();
    if (delay <= 0) {
        return !s->stopping;
    }

    if (s->timer) {
        LARGE_INTEGER due;
        due.QuadPart = -(delay / 100 + (delay % 100 != 0));  
        if (SetWaitableTimer(s->timer, &due, 0, NULL, NULL, FALSE)) {
            HANDLE handles[2] = { s->stop_event, s->timer };
            return WaitForMultipleObjects(2, handles, FALSE, INFINITE) == WAIT_OBJECT_0 + 1;
        }
    }

    int64_t ms = delay / NS_PER_MS + (delay % NS_PER_MS != 0);
    DWORD timeout = ms >= INFINITE ? INFINITE - 1 : (DWORD)ms;
    return WaitForSingleObject(s->stop_event, timeout) == WAIT_TIMEOUT;
}

static DWORD WINAPI scheduler_main(void *arg) {
    AsyncScheduler *s = arg;

    while (!s->stopping) {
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
    return 0;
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
    s->refs = 1;
    s->handler = handler;
    InitializeSRWLock(&s->lock);
    s->tasks = calloc(len, sizeof(*s->tasks));
    s->triggers = calloc(triggers_len, sizeof(*s->triggers));
    s->stop_event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!s->tasks || !s->triggers || !s->stop_event) {
        scheduler_release(s);
        return NULL;
    }

    s->timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!s->timer) {
        s->timer = CreateWaitableTimerExW(NULL, NULL, 0, TIMER_ALL_ACCESS);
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

    s->thread = CreateThread(NULL, 0, scheduler_main, s, 0, NULL);
    if (!s->thread) {
        scheduler_release(s);
        return NULL;
    }
    return s;
}

void async_scheduler_stop(AsyncScheduler *s) {
    if (!s) {
        return;
    }
    InterlockedExchange(&s->stopping, 1);
    SetEvent(s->stop_event);
    WaitForSingleObject(s->thread, INFINITE);
    CloseHandle(s->thread);
    scheduler_release(s);
}

#endif