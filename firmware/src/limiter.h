#pragma once
#include <stdbool.h>
#include "peq.h"
#include <stdint.h>

// Core 0 control and peak gain reduction readback.
void limiter_set_enabled(bool enabled);
bool limiter_get_enabled(void);
uint16_t limiter_take_reduction_cdb(void);

// Core 1 owns all signal state. Use normalized float stereo before quantization.
enum { LIMITER_MAX_DELAY = 96 };
static inline unsigned limiter_delay_frames(uint32_t rate)
{
    unsigned frames = rate / 1000u;
    return frames && frames <= LIMITER_MAX_DELAY ? frames : LIMITER_MAX_DELAY;
}
void limiter_reset(uint32_t rate);
void limiter_begin_block(bool on);
void limiter_process(float *left, float *right);
void limiter_process_block(peq_stereo_t *audio, unsigned n);
