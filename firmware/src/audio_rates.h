#ifndef AUDIO_RATES_H_
#define AUDIO_RATES_H_

#include <stdint.h>

static const uint32_t audio_rates[] = {44100u, 48000u, 88200u, 96000u};
enum { AUDIO_RATE_COUNT = sizeof audio_rates / sizeof audio_rates[0] };

static inline unsigned audio_rate_index(uint32_t hz)
{
    for (unsigned i = 0; i < AUDIO_RATE_COUNT; ++i)
        if (hz == audio_rates[i]) return i;
    return AUDIO_RATE_COUNT;
}

#endif
