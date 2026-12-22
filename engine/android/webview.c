#include <stdlib.h>
#include "engine/shared/webview/webview.h"

// Android's WebView. GuiWeb.java holds the browsers, by the same id as here.

struct Browser {
    uint64_t id;
};

static jobjectArray web_strings(const char *const *list, size_t len) {
    jobjectArray out = (*env)->NewObjectArray(env, (jsize)len, string_class, NULL);
    for (size_t i = 0; i < len && out; i++) {
        jstring s = java_text(list[i]);
        (*env)->SetObjectArrayElement(env, out, (jsize)i, s);
        (*env)->DeleteLocalRef(env, s);
    }
    return out;
}

Browser *browser_create(const WebView *spec, void *parent) {
    (void)parent;
    Browser *b = calloc(1, sizeof(*b));
    if (!b || (*env)->PushLocalFrame(env, 16) != 0) {
        java_ok();
        free(b);
        return NULL;
    }
    b->id = spec->view_id;
    jboolean made = (*env)->CallStaticBooleanMethod(
        env, web_class, java.web_create, (jlong)spec->view_id, java_text(spec->url), java_text(spec->html),
        web_strings(spec->scripts, spec->scripts_len), java_text(spec->bridge), java_text(spec->profile),
        (jboolean)spec->private_mode, java_text(spec->user_agent), (jboolean)spec->dev_tools,
        web_strings(spec->allow, spec->allow_len));
    bool ok = java_ok() && made;
    (*env)->PopLocalFrame(env, NULL);
    if (!ok) {
        free(b);
        return NULL;
    }
    return b;
}

void browser_destroy(Browser *b) {
    (*env)->CallStaticVoidMethod(env, web_class, java.web_destroy, (jlong)b->id);
    java_ok();
    free(b);
}

void browser_place(Browser *b, int x, int y, int width, int height) {
    (*env)->CallStaticVoidMethod(env, web_class, java.web_place, (jlong)b->id, (jint)x, (jint)y, (jint)width,
                                 (jint)height);
    java_ok();
}

void browser_command(Browser *b, int32_t op, const char *arg) {
    jstring s = java_text(arg);
    (*env)->CallStaticVoidMethod(env, web_class, java.web_command, (jlong)b->id, (jint)op, s);
    java_ok();
    (*env)->DeleteLocalRef(env, s);
}

// A browser is a view inside the page, so there is nothing to tell it when the window moves.
void browser_parent_moved(Browser *b) {
    (void)b;
}

void browser_backend_shutdown(void) {
}
