#pragma once
#ifndef ENGINE_WINDOWS_UTF8_H
#define ENGINE_WINDOWS_UTF8_H

#include <stddef.h>
#include <wchar.h>

wchar_t *utf8_to_wide(const char *s);
char    *wide_to_utf8(const wchar_t *s, size_t len);

#endif
