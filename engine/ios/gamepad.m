#import <GameController/GameController.h>
#include <string.h>

// Controllers come from the GameController framework, which tells when one connects and calls
// back on the main queue when a value changes. Each one takes the first free slot.

static void *gamepad_slots[GUI_GAMEPADS]; // GCController, unretained
static GamepadState gamepad_last[GUI_GAMEPADS];
static void *gamepad_observers[2];

static bool gamepad_same(const GamepadState *a, const GamepadState *b) {
    return a->connected == b->connected && a->buttons == b->buttons && a->lx == b->lx &&
           a->ly == b->ly && a->rx == b->rx && a->ry == b->ry && a->lt == b->lt && a->rt == b->rt;
}

static void gamepad_report(int i, GamepadState *s) {
    if (gamepad_same(s, &gamepad_last[i])) {
        return;
    }
    gamepad_last[i] = *s;
    GamepadState copy = *s;
    engine_gamepad(i, &copy);
}

static int gamepad_slot(GCController *c) {
    for (int i = 0; i < GUI_GAMEPADS; i++) {
        if (gamepad_slots[i] == (__bridge void *)c) {
            return i;
        }
    }
    return -1;
}

static void gamepad_read(int i, GCController *c) {
    GamepadState s;
    memset(&s, 0, sizeof(s));
    s.connected = true;
    GCExtendedGamepad *pad = c.extendedGamepad;
    if (pad) {
        uint32_t b = 0;
        if (pad.buttonA.pressed) b |= GUI_PAD_A;
        if (pad.buttonB.pressed) b |= GUI_PAD_B;
        if (pad.buttonX.pressed) b |= GUI_PAD_X;
        if (pad.buttonY.pressed) b |= GUI_PAD_Y;
        if (pad.leftShoulder.pressed) b |= GUI_PAD_LB;
        if (pad.rightShoulder.pressed) b |= GUI_PAD_RB;
        if (pad.buttonOptions.pressed) b |= GUI_PAD_BACK;
        if (pad.buttonMenu.pressed) b |= GUI_PAD_START;
        if (pad.leftThumbstickButton.pressed) b |= GUI_PAD_LS;
        if (pad.rightThumbstickButton.pressed) b |= GUI_PAD_RS;
        if (pad.dpad.up.pressed) b |= GUI_PAD_UP;
        if (pad.dpad.down.pressed) b |= GUI_PAD_DOWN;
        if (pad.dpad.left.pressed) b |= GUI_PAD_LEFT;
        if (pad.dpad.right.pressed) b |= GUI_PAD_RIGHT;
        s.lt = pad.leftTrigger.value;
        s.rt = pad.rightTrigger.value;
        // Same threshold as XInput.
        if (s.lt > 30.0f / 255) b |= GUI_PAD_LT;
        if (s.rt > 30.0f / 255) b |= GUI_PAD_RT;
        s.buttons = b;
        // GameController puts up positive; the engine puts down positive.
        s.lx = pad.leftThumbstick.xAxis.value;
        s.ly = -pad.leftThumbstick.yAxis.value;
        s.rx = pad.rightThumbstick.xAxis.value;
        s.ry = -pad.rightThumbstick.yAxis.value;
    } else if (c.microGamepad) { // the Siri Remote and other small pads
        GCMicroGamepad *micro = c.microGamepad;
        uint32_t b = 0;
        if (micro.buttonA.pressed) b |= GUI_PAD_A;
        if (micro.buttonX.pressed) b |= GUI_PAD_X;
        if (micro.buttonMenu.pressed) b |= GUI_PAD_START;
        if (micro.dpad.up.pressed) b |= GUI_PAD_UP;
        if (micro.dpad.down.pressed) b |= GUI_PAD_DOWN;
        if (micro.dpad.left.pressed) b |= GUI_PAD_LEFT;
        if (micro.dpad.right.pressed) b |= GUI_PAD_RIGHT;
        s.buttons = b;
        s.lx = micro.dpad.xAxis.value;
        s.ly = -micro.dpad.yAxis.value;
    }
    gamepad_report(i, &s);
}

static void gamepad_attach(GCController *c) {
    if (gamepad_slot(c) >= 0) {
        return;
    }
    int i = -1;
    for (int j = 0; j < GUI_GAMEPADS && i < 0; j++) {
        if (!gamepad_slots[j]) {
            i = j;
        }
    }
    if (i < 0) {
        return;
    }
    gamepad_slots[i] = (__bridge void *)c;
    c.playerIndex = (GCControllerPlayerIndex)i;
    __weak GCController *weak = c;
    void (^changed)(id, id) = ^(id profile, id element) {
        (void)profile;
        (void)element;
        GCController *strong = weak;
        int slot = strong ? gamepad_slot(strong) : -1;
        if (slot >= 0) {
            gamepad_read(slot, strong);
        }
    };
    if (c.extendedGamepad) {
        c.extendedGamepad.valueChangedHandler = changed;
    } else if (c.microGamepad) {
        c.microGamepad.valueChangedHandler = changed;
    }
    gamepad_read(i, c);
}

static void gamepad_detach(GCController *c) {
    int i = gamepad_slot(c);
    if (i < 0) {
        return;
    }
    gamepad_slots[i] = NULL;
    if (c.extendedGamepad) {
        c.extendedGamepad.valueChangedHandler = nil;
    } else if (c.microGamepad) {
        c.microGamepad.valueChangedHandler = nil;
    }
    GamepadState s;
    memset(&s, 0, sizeof(s));
    gamepad_report(i, &s);
}

static void gamepad_start(void) {
    NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
    id on = [center addObserverForName:GCControllerDidConnectNotification object:nil
                                 queue:[NSOperationQueue mainQueue] usingBlock:^(NSNotification *note) {
        gamepad_attach(note.object);
    }];
    id off = [center addObserverForName:GCControllerDidDisconnectNotification object:nil
                                  queue:[NSOperationQueue mainQueue] usingBlock:^(NSNotification *note) {
        gamepad_detach(note.object);
    }];
    gamepad_observers[0] = (void *)CFBridgingRetain(on);
    gamepad_observers[1] = (void *)CFBridgingRetain(off);
    for (GCController *c in [GCController controllers]) {
        gamepad_attach(c);
    }
}
