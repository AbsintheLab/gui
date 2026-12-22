#pragma once
#ifndef ENGINE_SHARED_AUDIO_AUDIO_H
#define ENGINE_SHARED_AUDIO_AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "types/audio.h"

// Sounds are kept by id in a table, apart from any window: they work before engine_start and after
// it returns. Every call is thread safe, except that audio_load and AUDIO_VOLUME on sound 0 both
// may start the audio engine, so those two must not run at the same time.
bool audio_load(uint64_t id, const char *path, size_t path_len, bool stream, const char **error);
void audio_command(uint64_t id, int32_t op, float value);
bool audio_is_playing(uint64_t id);
// Holds every sound where it is while the app is in the background.
void audio_suspend(bool on);

#endif
