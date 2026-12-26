// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "audio_ring.h"
#include "i2s_audio.h"

typedef struct {
    uint32_t run, frames, nonzero, left_errors, right_errors;
} direct_stats_t;

// Core 0. Bit 0 is requested, bit 1 is the route selected by Core 1.
void direct_request(bool enable);
unsigned direct_status(void);
direct_stats_t direct_stats(void);

// Core 1 DMA IRQ only. A mode change finishes at a silent block boundary.
void direct_begin_block(i2s_audio_fade_t *fade, uint32_t rate);
void direct_advance(i2s_audio_fade_t *fade);
void pack_stream_block(const audio_frame_t *frames, i2s_audio_fade_t *fade, uint32_t *dst);
void pack_stream_frame(const audio_frame_t *frame, uint32_t fade, uint32_t *dst);
// NULL invalidates the comparison after a missed reload.
void direct_end_block(const volatile uint32_t *dma);
