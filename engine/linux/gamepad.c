#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#define GAMEPAD_DIR "/dev/input"

typedef struct {
    int          fd; // -1 when the slot is empty
    dev_t        device;
    bool         dropped;
    bool         has_right; // right stick on ABS_RX/RY, triggers on ABS_Z/RZ (xpad)
    int          hat_x, hat_y;
    uint32_t     buttons; // without the d-pad hat and the analog triggers
    GamepadState state;
    struct input_absinfo range[ABS_CNT];
    bool         range_ok[ABS_CNT];
} Pad;

static Pad       gamepads[GUI_GAMEPADS];
static pthread_t gamepad_thread;
static bool      gamepad_running;
static int       gamepad_quit = -1;

static bool gamepad_bit(const unsigned long *bits, int n) {
    return bits[n / (8 * sizeof(long))] >> (n % (8 * sizeof(long))) & 1;
}

// Xbox labels, as xpad reports them: BTN_X is the left button of the diamond and BTN_Y the top one.
static uint32_t gamepad_button(int code) {
    switch (code) {
    case BTN_A:          return GUI_PAD_A;
    case BTN_B:          return GUI_PAD_B;
    case BTN_X:          return GUI_PAD_X;
    case BTN_Y:          return GUI_PAD_Y;
    case BTN_TL:         return GUI_PAD_LB;
    case BTN_TR:         return GUI_PAD_RB;
    case BTN_TL2:        return GUI_PAD_LT;
    case BTN_TR2:        return GUI_PAD_RT;
    case BTN_SELECT:
    case KEY_BACK:       return GUI_PAD_BACK;
    case BTN_START:      return GUI_PAD_START;
    case BTN_THUMBL:     return GUI_PAD_LS;
    case BTN_THUMBR:     return GUI_PAD_RS;
    case BTN_DPAD_UP:    return GUI_PAD_UP;
    case BTN_DPAD_DOWN:  return GUI_PAD_DOWN;
    case BTN_DPAD_LEFT:  return GUI_PAD_LEFT;
    case BTN_DPAD_RIGHT: return GUI_PAD_RIGHT;
    }
    return 0;
}

// Scales a raw axis to 0..1 by the range the device declares.
static float gamepad_scale(Pad *p, int code, int value) {
    if (code < 0 || code >= ABS_CNT) {
        return 0;
    }
    if (!p->range_ok[code]) {
        if (ioctl(p->fd, EVIOCGABS(code), &p->range[code]) < 0) {
            return 0;
        }
        p->range_ok[code] = true;
    }
    const struct input_absinfo *info = &p->range[code];
    if (info->maximum <= info->minimum) {
        return 0;
    }
    return (float)(value - info->minimum) / (float)(info->maximum - info->minimum);
}

static void gamepad_abs(Pad *p, int code, int value) {
    GamepadState *s = &p->state;
    switch (code) {
    case ABS_HAT0X: p->hat_x = value; return;
    case ABS_HAT0Y: p->hat_y = value; return;
    case ABS_X:     s->lx = gamepad_scale(p, code, value) * 2 - 1; return;
    case ABS_Y:     s->ly = gamepad_scale(p, code, value) * 2 - 1; return;
    case ABS_RX:    s->rx = gamepad_scale(p, code, value) * 2 - 1; return;
    case ABS_RY:    s->ry = gamepad_scale(p, code, value) * 2 - 1; return;
    case ABS_Z:
        if (p->has_right) {
            s->lt = gamepad_scale(p, code, value);
        } else {
            s->rx = gamepad_scale(p, code, value) * 2 - 1;
        }
        return;
    case ABS_RZ:
        if (p->has_right) {
            s->rt = gamepad_scale(p, code, value);
        } else {
            s->ry = gamepad_scale(p, code, value) * 2 - 1;
        }
        return;
    // Xbox controllers over Bluetooth report the triggers as pedals.
    case ABS_BRAKE: s->lt = gamepad_scale(p, code, value); return;
    case ABS_GAS:   s->rt = gamepad_scale(p, code, value); return;
    }
}

static GamepadState gamepad_last[GUI_GAMEPADS];

static bool gamepad_same(const GamepadState *a, const GamepadState *b) {
    return a->connected == b->connected && a->buttons == b->buttons && a->lx == b->lx &&
           a->ly == b->ly && a->rx == b->rx && a->ry == b->ry && a->lt == b->lt && a->rt == b->rt;
}

static void gamepad_send(int i) {
    Pad *p = &gamepads[i];
    GamepadState s = p->state;
    s.buttons = p->buttons;
    s.buttons |= p->hat_x < 0 ? GUI_PAD_LEFT : p->hat_x > 0 ? GUI_PAD_RIGHT : 0;
    s.buttons |= p->hat_y < 0 ? GUI_PAD_UP : p->hat_y > 0 ? GUI_PAD_DOWN : 0;
    // Same threshold as XInput; a pad with only digital triggers reports them fully pulled.
    if (s.lt > 30.0f / 255) {
        s.buttons |= GUI_PAD_LT;
    } else if (s.buttons & GUI_PAD_LT) {
        s.lt = 1;
    }
    if (s.rt > 30.0f / 255) {
        s.buttons |= GUI_PAD_RT;
    } else if (s.buttons & GUI_PAD_RT) {
        s.rt = 1;
    }
    if (gamepad_same(&s, &gamepad_last[i])) {
        return;
    }
    gamepad_last[i] = s;
    engine_gamepad(i, &s);
}

// Reads the whole state from the device, on connect and after the kernel drops events.
static void gamepad_sync(Pad *p) {
    static const int axes[] = { ABS_X, ABS_Y, ABS_Z, ABS_RX, ABS_RY, ABS_RZ,
                                ABS_GAS, ABS_BRAKE, ABS_HAT0X, ABS_HAT0Y };
    unsigned long abs[ABS_CNT / (8 * sizeof(long)) + 1] = { 0 };
    unsigned long keys[KEY_CNT / (8 * sizeof(long)) + 1] = { 0 };
    ioctl(p->fd, EVIOCGBIT(EV_ABS, sizeof(abs)), abs);
    for (size_t i = 0; i < sizeof(axes) / sizeof(axes[0]); i++) {
        struct input_absinfo info;
        if (gamepad_bit(abs, axes[i]) && ioctl(p->fd, EVIOCGABS(axes[i]), &info) == 0) {
            gamepad_abs(p, axes[i], info.value);
        }
    }
    p->buttons = 0;
    if (ioctl(p->fd, EVIOCGKEY(sizeof(keys)), keys) >= 0) {
        for (int code = 0; code < KEY_CNT; code++) {
            if (gamepad_bit(keys, code)) {
                p->buttons |= gamepad_button(code);
            }
        }
    }
}

static void gamepad_open(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) {
        return;
    }
    int slot = -1;
    for (int i = 0; i < GUI_GAMEPADS; i++) {
        if (gamepads[i].fd >= 0 && gamepads[i].device == st.st_rdev) {
            return;
        }
        if (gamepads[i].fd < 0 && slot < 0) {
            slot = i;
        }
    }
    if (slot < 0) {
        return;
    }
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        return;
    }
    unsigned long abs[ABS_CNT / (8 * sizeof(long)) + 1] = { 0 };
    unsigned long keys[KEY_CNT / (8 * sizeof(long)) + 1] = { 0 };
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs)), abs);
    ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys);
    if (!gamepad_bit(keys, BTN_GAMEPAD) || !gamepad_bit(abs, ABS_X)) {
        close(fd);
        return;
    }
    Pad *p = &gamepads[slot];
    memset(p, 0, sizeof(*p));
    p->fd = fd;
    p->device = st.st_rdev;
    p->has_right = gamepad_bit(abs, ABS_RX) && gamepad_bit(abs, ABS_RY);
    p->state.connected = true;
    gamepad_sync(p);
    gamepad_send(slot);
}

static int gamepad_is_event(const struct dirent *e) {
    return strncmp(e->d_name, "event", 5) == 0;
}

static int gamepad_order(const struct dirent **a, const struct dirent **b) {
    return atoi((*a)->d_name + 5) - atoi((*b)->d_name + 5);
}

// In the order of the event numbers, so the slots do not depend on the directory's order.
static void gamepad_scan(void) {
    struct dirent **list;
    int n = scandir(GAMEPAD_DIR, &list, gamepad_is_event, gamepad_order);
    for (int i = 0; i < n; i++) {
        char path[280];
        snprintf(path, sizeof(path), GAMEPAD_DIR "/%s", list[i]->d_name);
        gamepad_open(path);
        free(list[i]);
    }
    if (n >= 0) {
        free(list);
    }
}

static void gamepad_close(int i) {
    close(gamepads[i].fd);
    memset(&gamepads[i], 0, sizeof(gamepads[i]));
    gamepads[i].fd = -1;
}

// Returns false once the device is gone.
static bool gamepad_read(int i) {
    Pad *p = &gamepads[i];
    struct input_event events[32];
    ssize_t n;
    while ((n = read(p->fd, events, sizeof(events))) > 0) {
        for (size_t e = 0; e < (size_t)n / sizeof(events[0]); e++) {
            const struct input_event *ev = &events[e];
            if (ev->type == EV_SYN && ev->code == SYN_DROPPED) {
                p->dropped = true;
            } else if (ev->type == EV_SYN && ev->code == SYN_REPORT) {
                if (p->dropped) {
                    p->dropped = false;
                    gamepad_sync(p);
                }
                gamepad_send(i);
            } else if (p->dropped) {
                continue;
            } else if (ev->type == EV_KEY) {
                if (ev->value) {
                    p->buttons |= gamepad_button(ev->code);
                } else {
                    p->buttons &= ~gamepad_button(ev->code);
                }
            } else if (ev->type == EV_ABS) {
                gamepad_abs(p, ev->code, ev->value);
            }
        }
    }
    return n < 0 && (errno == EAGAIN || errno == EINTR);
}

static void *gamepad_main(void *arg) {
    (void)arg;
    for (int i = 0; i < GUI_GAMEPADS; i++) {
        gamepads[i].fd = -1;
    }
    // IN_ATTRIB too: udev grants access to a new device only after creating it.
    int notify = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (notify >= 0 && inotify_add_watch(notify, GAMEPAD_DIR, IN_CREATE | IN_ATTRIB) < 0) {
        close(notify);
        notify = -1;
    }
    bool scan = true;
    for (;;) {
        if (scan) {
            gamepad_scan();
        }
        struct pollfd fds[2 + GUI_GAMEPADS] = {
            { .fd = gamepad_quit, .events = POLLIN },
            { .fd = notify, .events = POLLIN },
        };
        for (int i = 0; i < GUI_GAMEPADS; i++) {
            fds[2 + i] = (struct pollfd){ .fd = gamepads[i].fd, .events = POLLIN };
        }
        // Without inotify (or without /dev/input yet), look for devices once a second.
        int ready = poll(fds, 2 + GUI_GAMEPADS, notify >= 0 ? -1 : 1000);
        if (ready < 0 && errno != EINTR) {
            break;
        }
        if (fds[0].revents) {
            break;
        }
        scan = notify < 0 && ready == 0;
        if (fds[1].revents) {
            char buf[4096];
            while (read(notify, buf, sizeof(buf)) > 0) {
            }
            scan = true;
        }
        for (int i = 0; i < GUI_GAMEPADS; i++) {
            if (fds[2 + i].revents && !gamepad_read(i)) {
                gamepad_close(i);
                GamepadState gone;
                memset(&gone, 0, sizeof(gone));
                memset(&gamepad_last[i], 0, sizeof gamepad_last[i]);
                engine_gamepad(i, &gone);
                scan = true; // another controller may be waiting for a slot
            }
        }
    }
    for (int i = 0; i < GUI_GAMEPADS; i++) {
        if (gamepads[i].fd >= 0) {
            gamepad_close(i);
        }
    }
    if (notify >= 0) {
        close(notify);
    }
    return NULL;
}

static void gamepad_start(void) {
    memset(gamepad_last, 0, sizeof gamepad_last);
    gamepad_quit = eventfd(0, EFD_CLOEXEC);
    if (gamepad_quit >= 0) {
        gamepad_running = pthread_create(&gamepad_thread, NULL, gamepad_main, NULL) == 0;
    }
}

static void gamepad_stop(void) {
    if (gamepad_running) {
        uint64_t one = 1;
        if (write(gamepad_quit, &one, sizeof(one)) == sizeof(one)) {
            pthread_join(gamepad_thread, NULL);
        }
        gamepad_running = false;
    }
    if (gamepad_quit >= 0) {
        close(gamepad_quit);
        gamepad_quit = -1;
    }
}
