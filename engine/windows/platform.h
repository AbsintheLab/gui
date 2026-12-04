#pragma once
#ifndef ENGINE_WINDOWS_PLATFORM_H
#define ENGINE_WINDOWS_PLATFORM_H

#if !defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0A00
#error "engine/windows precisa de _WIN32_WINNT >= 0x0A00 (veja o #cgo do facade.go)"
#endif

#include <windows.h>

#define BASE_DPI 96

#define load_proc(module, name) (void (*)(void))GetProcAddress(module, name)

#endif
