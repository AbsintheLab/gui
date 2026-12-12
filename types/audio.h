#pragma once
#ifndef TYPES_AUDIO_H
#define TYPES_AUDIO_H

// Operations of engine_audio. The values match internal/sound.
enum {
    AUDIO_PLAY   = 0, // from the beginning
    AUDIO_RESUME = 1,
    AUDIO_PAUSE  = 2,
    AUDIO_STOP   = 3, // and rewind
    AUDIO_LOOP   = 4, // value: 0 or 1
    AUDIO_VOLUME = 5, // value: 1 is normal; sound id 0 is the volume of everything
    AUDIO_CLOSE  = 6,
};

#endif
