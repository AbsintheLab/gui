#include <stdlib.h>
#include "engine/windows/platform.h"
#include "engine/windows/utf8.h"

wchar_t *utf8_to_wide(const char *s) {
    if (!s) {
        return NULL;
    }
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) {
        return NULL;
    }
    wchar_t *w = malloc((size_t)n * sizeof(wchar_t));
    if (w) {
        MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    }
    return w;
}

char *wide_to_utf8(const wchar_t *s, size_t len) {
    int n = len > 0 ? WideCharToMultiByte(CP_UTF8, 0, s, (int)len, NULL, 0, NULL, NULL) : 0;
    if (n < 0) {
        n = 0;
    }
    char *out = malloc((size_t)n + 1);
    if (!out) {
        return NULL;
    }
    if (n > 0) {
        WideCharToMultiByte(CP_UTF8, 0, s, (int)len, out, n, NULL, NULL);
    }
    out[n] = '\0';
    return out;
}
