#include <xinput.h>

#define GAMEPAD_POLL_MS 4
#define GAMEPAD_SCAN_MS 1000 // XInputGetState is slow on an empty slot

typedef DWORD (WINAPI *XInputGetStateFn)(DWORD, XINPUT_STATE *);

static XInputGetStateFn xinput_get_state;
static HANDLE           gamepad_thread;
static HANDLE           gamepad_quit;

static float gamepad_axis(SHORT v) {
    return v < 0 ? v / 32768.0f : v / 32767.0f;
}

static void gamepad_convert(const XINPUT_GAMEPAD *in, GamepadState *out) {
    static const struct { WORD xinput; uint32_t gui; } buttons[] = {
        { XINPUT_GAMEPAD_A, GUI_PAD_A },                     { XINPUT_GAMEPAD_B, GUI_PAD_B },
        { XINPUT_GAMEPAD_X, GUI_PAD_X },                     { XINPUT_GAMEPAD_Y, GUI_PAD_Y },
        { XINPUT_GAMEPAD_LEFT_SHOULDER, GUI_PAD_LB },        { XINPUT_GAMEPAD_RIGHT_SHOULDER, GUI_PAD_RB },
        { XINPUT_GAMEPAD_BACK, GUI_PAD_BACK },               { XINPUT_GAMEPAD_START, GUI_PAD_START },
        { XINPUT_GAMEPAD_LEFT_THUMB, GUI_PAD_LS },           { XINPUT_GAMEPAD_RIGHT_THUMB, GUI_PAD_RS },
        { XINPUT_GAMEPAD_DPAD_UP, GUI_PAD_UP },              { XINPUT_GAMEPAD_DPAD_DOWN, GUI_PAD_DOWN },
        { XINPUT_GAMEPAD_DPAD_LEFT, GUI_PAD_LEFT },          { XINPUT_GAMEPAD_DPAD_RIGHT, GUI_PAD_RIGHT },
    };
    for (size_t i = 0; i < sizeof(buttons) / sizeof(buttons[0]); i++) {
        if (in->wButtons & buttons[i].xinput) {
            out->buttons |= buttons[i].gui;
        }
    }
    if (in->bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) {
        out->buttons |= GUI_PAD_LT;
    }
    if (in->bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) {
        out->buttons |= GUI_PAD_RT;
    }
    out->connected = true;
    out->lx = gamepad_axis(in->sThumbLX);
    out->ly = -gamepad_axis(in->sThumbLY); // XInput's up is positive
    out->rx = gamepad_axis(in->sThumbRX);
    out->ry = -gamepad_axis(in->sThumbRY);
    out->lt = in->bLeftTrigger / 255.0f;
    out->rt = in->bRightTrigger / 255.0f;
}

static DWORD WINAPI gamepad_main(void *arg) {
    (void)arg;
    bool      connected[GUI_GAMEPADS] = { false };
    DWORD     packet[GUI_GAMEPADS] = { 0 };
    ULONGLONG next_scan = 0;
    DWORD     wait = 0;
    while (WaitForSingleObject(gamepad_quit, wait) == WAIT_TIMEOUT) {
        ULONGLONG now = GetTickCount64();
        bool scan = now >= next_scan;
        if (scan) {
            next_scan = now + GAMEPAD_SCAN_MS;
        }
        wait = GAMEPAD_SCAN_MS;
        for (int i = 0; i < GUI_GAMEPADS; i++) {
            if (!connected[i] && !scan) {
                continue;
            }
            XINPUT_STATE state;
            GamepadState pad;
            memset(&pad, 0, sizeof(pad));
            if (xinput_get_state((DWORD)i, &state) == ERROR_SUCCESS) {
                wait = GAMEPAD_POLL_MS;
                if (connected[i] && state.dwPacketNumber == packet[i]) {
                    continue;
                }
                connected[i] = true;
                packet[i] = state.dwPacketNumber;
                gamepad_convert(&state.Gamepad, &pad);
            } else if (connected[i]) {
                connected[i] = false;
            } else {
                continue;
            }
            engine_gamepad(i, &pad);
        }
    }
    return 0;
}

// Loaded at run time, so building needs no XInput import library.
static void gamepad_load(void) {
    static const wchar_t *const names[] = { L"xinput1_4.dll", L"xinput9_1_0.dll" };
    for (int i = 0; i < 2 && !xinput_get_state; i++) {
        HMODULE dll = LoadLibraryExW(names[i], NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (dll) {
            xinput_get_state = (XInputGetStateFn)load_proc(dll, "XInputGetState");
        }
    }
}

static void gamepad_start(void) {
    if (!xinput_get_state) {
        gamepad_load();
    }
    if (!xinput_get_state) {
        return;
    }
    gamepad_quit = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (gamepad_quit) {
        gamepad_thread = CreateThread(NULL, 0, gamepad_main, NULL, 0, NULL);
    }
}

static void gamepad_stop(void) {
    if (gamepad_thread) {
        SetEvent(gamepad_quit);
        WaitForSingleObject(gamepad_thread, INFINITE);
        CloseHandle(gamepad_thread);
        gamepad_thread = NULL;
    }
    if (gamepad_quit) {
        CloseHandle(gamepad_quit);
        gamepad_quit = NULL;
    }
}
