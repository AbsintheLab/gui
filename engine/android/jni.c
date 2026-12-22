#include <android/log.h>
#include <jni.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "engine/shared/ui/utf.c"

// The UI thread's environment and the Java classes C calls. Only the UI thread uses them.
static JNIEnv *env;
static jclass  gui_class;  // Gui
static jclass  text_class; // GuiText
static jclass  web_class;  // GuiWeb
static jclass  string_class;

static struct {
    jmethodID ready, layout, redraw, scroll_to, background, blinking, animate, keyboard, input, lock, backable,
              window, frame, over;
    jfieldID  ops;
    jmethodID metrics, shape, wrap, caret, hit, step;
    jmethodID web_create, web_destroy, web_place, web_command;
} java;

// Whether the last call into Java went well; an exception is logged and dropped.
static bool java_ok(void) {
    if (!(*env)->ExceptionCheck(env)) {
        return true;
    }
    (*env)->ExceptionDescribe(env);
    (*env)->ExceptionClear(env);
    return false;
}

static jstring java_string(const char *s, size_t len) {
    jchar *units = malloc((len + 1) * sizeof(*units));
    if (!units) {
        return NULL;
    }
    jstring out = (*env)->NewString(env, units, (jsize)utf16_from(s, len, units));
    free(units);
    return out;
}

static jstring java_text(const char *s) {
    return java_string(s ? s : "", s ? strlen(s) : 0);
}

// The string as UTF-8, to be freed. When at is given, it goes in as UTF-16 units and comes out as
// bytes.
static char *utf8_from(JNIEnv *e, jstring s, size_t *len, size_t *at) {
    jsize units = s ? (*e)->GetStringLength(e, s) : 0;
    jchar *in = malloc(((size_t)units + 1) * sizeof(*in));
    char *out = malloc((size_t)units * 3 + 1);
    if (!in || !out) {
        free(in);
        free(out);
        return NULL;
    }
    if (units > 0) {
        (*e)->GetStringRegion(e, s, 0, units, in);
    }
    size_t n = 0, want = at ? *at : 0;
    bool found = false;
    for (jsize i = 0; i < units; i++) {
        if (at && !found && (size_t)i >= want) {
            *at = n;
            found = true;
        }
        uint32_t c = in[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < units && in[i + 1] >= 0xDC00 && in[i + 1] < 0xE000) {
            c = 0x10000 + ((c - 0xD800) << 10) + (in[++i] - 0xDC00);
        } else if (c >= 0xD800 && c < 0xE000) {
            c = 0xFFFD;
        }
        if (c < 0x80) {
            out[n++] = (char)c;
        } else if (c < 0x800) {
            out[n++] = (char)(0xC0 | c >> 6);
            out[n++] = (char)(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out[n++] = (char)(0xE0 | c >> 12);
            out[n++] = (char)(0x80 | (c >> 6 & 0x3F));
            out[n++] = (char)(0x80 | (c & 0x3F));
        } else {
            out[n++] = (char)(0xF0 | c >> 18);
            out[n++] = (char)(0x80 | (c >> 12 & 0x3F));
            out[n++] = (char)(0x80 | (c >> 6 & 0x3F));
            out[n++] = (char)(0x80 | (c & 0x3F));
        }
    }
    if (at && !found) {
        *at = n;
    }
    out[n] = '\0';
    if (len) {
        *len = n;
    }
    free(in);
    return out;
}
