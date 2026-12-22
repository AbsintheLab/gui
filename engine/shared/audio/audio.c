#define MA_NO_ENCODING
#define MINIAUDIO_IMPLEMENTATION
#include "engine/shared/audio/miniaudio.h"
#include <stdlib.h>
#include <string.h>
#include "engine/shared/audio/audio.h"

static ma_engine audio_engine;
static bool      audio_started;
static ma_spinlock audio_lock;
static ma_sound  **audio_sounds;
static size_t      audio_sounds_len;

static ma_spinlock audio_start_lock;
static const char *audio_start_err;
static float audio_master = 1.0f;
static bool  audio_running; // something was played, so the device is needed
static bool  audio_held;
static bool  audio_on;
static ma_spinlock audio_device_lock;

static void audio_device(void);

#ifdef MA_APPLE_MOBILE
static ma_context audio_context;

// An interruption leaves the session inactive. One still active when iOS suspends the app would be
// interrupted as the app comes back, with nothing to say that the interruption ended.
static void audio_session(bool on) {
    @autoreleasepool {
        [[AVAudioSession sharedInstance] setActive:on error:nil];
    }
}

// A call, an alarm or Siri stops the device; it starts again when they end or the app comes back.
static void audio_notified(const ma_device_notification *n) {
    if (n->type == ma_device_notification_type_interruption_began) {
        ma_spinlock_lock(&audio_device_lock);
        audio_on = false;
        ma_spinlock_unlock(&audio_device_lock);
    } else if (n->type == ma_device_notification_type_interruption_ended) {
        audio_device();
    }
}
#else
#define audio_session(on)
#endif

static const char *audio_start(void) {
    ma_spinlock_lock(&audio_start_lock);
    if (!audio_started && !audio_start_err) {
        ma_engine_config cfg = ma_engine_config_init();
        cfg.noAutoStart = MA_TRUE;
        ma_result r = MA_SUCCESS;
#ifdef MA_APPLE_MOBILE
        // Plays along with other apps and obeys the silent switch, as games do. The default asks for
        // the microphone too, which keeps the sound out of Bluetooth headphones.
        ma_context_config session = ma_context_config_init();
        session.coreaudio.sessionCategory = ma_ios_session_category_ambient;
        r = ma_context_init(NULL, 0, &session, &audio_context);
        cfg.pContext = &audio_context;
        cfg.notificationCallback = audio_notified;
#endif
        if (r == MA_SUCCESS) {
            r = ma_engine_init(&cfg, &audio_engine);
        }
        if (r == MA_SUCCESS) {
            audio_started = true;
            ma_engine_set_volume(&audio_engine, audio_master);
        } else {
            audio_start_err = ma_result_description(r);
        }
    }
    const char *err = audio_start_err;
    ma_spinlock_unlock(&audio_start_lock);
    return err;
}

// Starts or stops the device to match what is wanted.
static void audio_device(void) {
    ma_spinlock_lock(&audio_device_lock);
    ma_spinlock_lock(&audio_lock);
    bool want = audio_running && !audio_held;
    ma_spinlock_unlock(&audio_lock);
    if (want != audio_on) {
        audio_on = want;
        if (want) {
            audio_session(true);
            ma_engine_start(&audio_engine);
        } else {
            ma_engine_stop(&audio_engine);
            audio_session(false);
        }
    }
    ma_spinlock_unlock(&audio_device_lock);
}

void audio_suspend(bool on) {
    ma_spinlock_lock(&audio_lock);
    audio_held = on;
    ma_spinlock_unlock(&audio_lock);
    audio_device();
}

static bool audio_store(uint64_t id, ma_sound *s) {
    bool ok = true;
    ma_spinlock_lock(&audio_lock);
    if (id >= audio_sounds_len) {
        size_t len = audio_sounds_len ? audio_sounds_len : 16;
        while (len <= id) {
            len *= 2;
        }
        ma_sound **grown = realloc(audio_sounds, len * sizeof(*grown));
        if (grown) {
            memset(grown + audio_sounds_len, 0, (len - audio_sounds_len) * sizeof(*grown));
            audio_sounds = grown;
            audio_sounds_len = len;
        } else {
            ok = false;
        }
    }
    if (ok) {
        audio_sounds[id] = s;
    }
    ma_spinlock_unlock(&audio_lock);
    return ok;
}

static ma_result audio_probe(const char *name) {
    ma_decoder d;
    ma_result r;
#ifdef _WIN32
    int n = MultiByteToWideChar(CP_UTF8, 0, name, -1, NULL, 0);
    wchar_t *wide = n > 0 ? malloc((size_t)n * sizeof(wchar_t)) : NULL;
    if (!wide) {
        return MA_INVALID_ARGS;
    }
    MultiByteToWideChar(CP_UTF8, 0, name, -1, wide, n);
    r = ma_decoder_init_file_w(wide, NULL, &d);
    free(wide);
#else
    r = ma_decoder_init_file(name, NULL, &d);
#endif
    if (r == MA_SUCCESS) {
        ma_decoder_uninit(&d);
    }
    return r;
}

bool audio_load(uint64_t id, const char *path, size_t path_len, bool stream, const char **error) {
    char *name = malloc(path_len + 1);
    ma_sound *s = malloc(sizeof(*s));
    if (!name || !s) {
        free(name);
        free(s);
        *error = "out of memory";
        return false;
    }
    memcpy(name, path, path_len);
    name[path_len] = '\0';

    ma_result r = audio_probe(name);
    if (r == MA_SUCCESS) {
        *error = audio_start();
        if (*error) {
            free(name);
            free(s);
            return false;
        }
    } else {
        free(name);
        free(s);
        *error = ma_result_description(r);
        return false;
    }

    ma_uint32 flags = MA_SOUND_FLAG_NO_SPATIALIZATION | (stream ? MA_SOUND_FLAG_STREAM : MA_SOUND_FLAG_DECODE);
#ifdef _WIN32
    int n = MultiByteToWideChar(CP_UTF8, 0, name, -1, NULL, 0);
    wchar_t *wide = n > 0 ? malloc((size_t)n * sizeof(wchar_t)) : NULL;
    if (wide) {
        MultiByteToWideChar(CP_UTF8, 0, name, -1, wide, n);
        r = ma_sound_init_from_file_w(&audio_engine, wide, flags, NULL, NULL, s);
        free(wide);
    } else {
        r = MA_INVALID_ARGS;
    }
#else
    r = ma_sound_init_from_file(&audio_engine, name, flags, NULL, NULL, s);
#endif
    free(name);
    if (r != MA_SUCCESS) {
        free(s);
        *error = ma_result_description(r);
        return false;
    }
    if (!audio_store(id, s)) {
        ma_sound_uninit(s);
        free(s);
        *error = "out of memory";
        return false;
    }
    return true;
}

void audio_command(uint64_t id, int32_t op, float value) {
    if (id == 0) {
        if (op == AUDIO_VOLUME) {
            ma_spinlock_lock(&audio_start_lock);
            audio_master = value;
            if (audio_started) {
                ma_engine_set_volume(&audio_engine, value);
            }
            ma_spinlock_unlock(&audio_start_lock);
        }
        return;
    }
    ma_sound *closed = NULL;
    bool start = false;
    ma_spinlock_lock(&audio_lock);
    ma_sound *s = id < audio_sounds_len ? audio_sounds[id] : NULL;
    if (s) {
        switch (op) {
        case AUDIO_PLAY:
            ma_sound_seek_to_pcm_frame(s, 0);
            ma_sound_start(s);
            start = !audio_running;
            break;
        case AUDIO_RESUME:
            ma_sound_start(s);
            start = !audio_running;
            break;
        case AUDIO_PAUSE:
            ma_sound_stop(s);
            break;
        case AUDIO_STOP:
            ma_sound_stop(s);
            ma_sound_seek_to_pcm_frame(s, 0);
            break;
        case AUDIO_LOOP:
            ma_sound_set_looping(s, value != 0 ? MA_TRUE : MA_FALSE);
            break;
        case AUDIO_VOLUME:
            ma_sound_set_volume(s, value);
            break;
        case AUDIO_CLOSE:
            audio_sounds[id] = NULL;
            closed = s;
            break;
        }
    }
    if (start) {
        audio_running = true;
    }
    ma_spinlock_unlock(&audio_lock);
    if (start) {
        audio_device();
    }
    if (closed) {
        ma_sound_uninit(closed);
        free(closed);
    }
}

bool audio_is_playing(uint64_t id) {
    bool playing = false;
    ma_spinlock_lock(&audio_lock);
    if (id < audio_sounds_len && audio_sounds[id]) {
        playing = ma_sound_is_playing(audio_sounds[id]) == MA_TRUE;
    }
    ma_spinlock_unlock(&audio_lock);
    return playing;
}
