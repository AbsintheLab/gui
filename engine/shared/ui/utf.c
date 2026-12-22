#include <stddef.h>
#include <stdint.h>

// The phones count text in UTF-16 units; the engine keeps UTF-8 bytes. A byte that is not UTF-8 is one
// replacement character.

static size_t utf8_step(const char *s, size_t left, uint32_t *c) {
    const unsigned char *p = (const unsigned char *)s;
    size_t n = p[0] < 0x80 ? 1 : p[0] < 0xC2 ? 0 : p[0] < 0xE0 ? 2 : p[0] < 0xF0 ? 3 : p[0] < 0xF5 ? 4 : 0;
    if (n == 0 || n > left) {
        *c = 0xFFFD;
        return 1;
    }
    *c = n == 1 ? p[0] : p[0] & (0x7F >> n);
    for (size_t i = 1; i < n; i++) {
        if ((p[i] & 0xC0) != 0x80) {
            *c = 0xFFFD;
            return i;
        }
        *c = *c << 6 | (p[i] & 0x3F);
    }
    return n;
}

// out holds at least len units.
static size_t utf16_from(const char *s, size_t len, uint16_t *out) {
    size_t n = 0;
    for (size_t i = 0; i < len;) {
        uint32_t c;
        i += utf8_step(s + i, len - i, &c);
        if (c >= 0x10000) {
            out[n++] = (uint16_t)(0xD800 + ((c - 0x10000) >> 10));
            out[n++] = (uint16_t)(0xDC00 + ((c - 0x10000) & 0x3FF));
        } else {
            out[n++] = (uint16_t)c;
        }
    }
    return n;
}

static int32_t utf16_count(const char *s, size_t len) {
    int32_t n = 0;
    for (size_t i = 0; i < len;) {
        uint32_t c;
        i += utf8_step(s + i, len - i, &c);
        n += c >= 0x10000 ? 2 : 1;
    }
    return n;
}

static size_t utf8_offset(const char *s, size_t len, int32_t units) {
    size_t i = 0;
    while (i < len && units > 0) {
        uint32_t c;
        i += utf8_step(s + i, len - i, &c);
        units -= c >= 0x10000 ? 2 : 1;
    }
    return i < len ? i : len;
}
