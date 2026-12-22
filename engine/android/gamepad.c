#include <android/keycodes.h>
#include <string.h>

// Controllers. Their buttons and sticks arrive as events of the page's view; each device takes the
// first free slot.

typedef struct {
    bool         used;
    int          device;
    uint32_t     keys;    // buttons held, as GUI_PAD_*
    float        axes[8]; // lx ly rx ry lt rt hat_x hat_y
    GamepadState last;
} Pad;

static Pad pads[GUI_GAMEPADS];

static uint32_t pad_button(int code) {
    switch (code) {
    case AKEYCODE_BUTTON_A:      return GUI_PAD_A;
    case AKEYCODE_BUTTON_B:      return GUI_PAD_B;
    case AKEYCODE_BUTTON_X:      return GUI_PAD_X;
    case AKEYCODE_BUTTON_Y:      return GUI_PAD_Y;
    case AKEYCODE_BUTTON_L1:     return GUI_PAD_LB;
    case AKEYCODE_BUTTON_R1:     return GUI_PAD_RB;
    case AKEYCODE_BUTTON_L2:     return GUI_PAD_LT;
    case AKEYCODE_BUTTON_R2:     return GUI_PAD_RT;
    case AKEYCODE_BACK:
    case AKEYCODE_BUTTON_SELECT: return GUI_PAD_BACK;
    case AKEYCODE_BUTTON_START:  return GUI_PAD_START;
    case AKEYCODE_BUTTON_THUMBL: return GUI_PAD_LS;
    case AKEYCODE_BUTTON_THUMBR: return GUI_PAD_RS;
    case AKEYCODE_DPAD_UP:       return GUI_PAD_UP;
    case AKEYCODE_DPAD_DOWN:     return GUI_PAD_DOWN;
    case AKEYCODE_DPAD_LEFT:     return GUI_PAD_LEFT;
    case AKEYCODE_DPAD_RIGHT:    return GUI_PAD_RIGHT;
    case AKEYCODE_DPAD_CENTER:   return GUI_PAD_A;
    default:                     return 0;
    }
}

static int pad_slot(int device, bool take) {
    int empty = -1;
    for (int i = 0; i < GUI_GAMEPADS; i++) {
        if (pads[i].used && pads[i].device == device) {
            return i;
        }
        if (!pads[i].used && empty < 0) {
            empty = i;
        }
    }
    if (take && empty >= 0) {
        memset(&pads[empty], 0, sizeof(pads[empty]));
        pads[empty].used = true;
        pads[empty].device = device;
        return empty;
    }
    return -1;
}

static void pad_report(int slot) {
    const float *a = pads[slot].axes;
    uint32_t b = pads[slot].keys;
    GamepadState s;
    memset(&s, 0, sizeof(s));
    s.connected = pads[slot].used;
    if (s.connected) {
        s.lx = a[0];
        s.ly = a[1];
        s.rx = a[2];
        s.ry = a[3];
        s.lt = b & GUI_PAD_LT && a[4] <= 0 ? 1 : a[4]; // some pads only have a button there
        s.rt = b & GUI_PAD_RT && a[5] <= 0 ? 1 : a[5];
        b |= s.lt > 30.0f / 255 ? GUI_PAD_LT : 0; // same threshold as XInput
        b |= s.rt > 30.0f / 255 ? GUI_PAD_RT : 0;
        b |= a[6] < -0.5f ? GUI_PAD_LEFT : a[6] > 0.5f ? GUI_PAD_RIGHT : 0;
        b |= a[7] < -0.5f ? GUI_PAD_UP : a[7] > 0.5f ? GUI_PAD_DOWN : 0;
        s.buttons = b;
    }
    if (memcmp(&s, &pads[slot].last, sizeof(s)) != 0) {
        pads[slot].last = s;
        engine_gamepad(slot, &s);
    }
}

static void pad_key(int device, int code, bool down) {
    int slot = pad_slot(device, true);
    if (slot < 0) {
        return;
    }
    uint32_t b = pad_button(code);
    pads[slot].keys = down ? pads[slot].keys | b : pads[slot].keys & ~b;
    pad_report(slot);
}

static void pad_axes(int device, const float axes[8]) {
    int slot = pad_slot(device, true);
    if (slot >= 0) {
        memcpy(pads[slot].axes, axes, sizeof(pads[slot].axes));
        pad_report(slot);
    }
}

static void pad_gone(int device) {
    int slot = pad_slot(device, false);
    if (slot >= 0) {
        pads[slot].used = false;
        pad_report(slot);
    }
}

// The app starts listening after the pads were found: tells it about the ones already there.
static void pads_again(void) {
    for (int i = 0; i < GUI_GAMEPADS; i++) {
        if (pads[i].used) {
            memset(&pads[i].last, 0, sizeof(pads[i].last));
            pad_report(i);
        }
    }
}
