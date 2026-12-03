#include <stdio.h>
#include "engine_internal.h"

#if defined(__APPLE__)
    #include <TargetConditionals.h>
#endif

static AsyncHandler async_handler;

void engine_set_async_handler(AsyncHandler handler) {
    async_handler = handler;
}

AsyncHandler engine_async_handler(void) {
    return async_handler;
}

void linux_runner(App *app) {
    printf("linux\n");
}

void macos_runner(App *app) {
    printf("macos\n");
}

void android_runner(App *app) {
    printf("android\n");
}

void iphone_runner(App *app) {
    printf("iphone\n");
}

void engine_start(App *app) {
#if defined(__ANDROID__)
    android_runner(app);
#elif defined(__linux__)
    linux_runner(app);
#elif defined(_WIN32)
    windows_runner(app);
#elif defined(__APPLE__)
    #if TARGET_OS_IPHONE
        iphone_runner(app);
    #else
        macos_runner(app);
    #endif
#else
    printf("unsupported os\n");
#endif
}
