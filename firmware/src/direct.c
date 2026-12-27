// SPDX-License-Identifier: GPL-3.0-only
#include "direct.h"
#include "i2s_tone_config.h"
#include "peq.h"
#include "limiter.h"
#include <stdatomic.h>

static atomic_bool requested, selected;
static bool bypass, switching;
static unsigned count;
// References wait in a separate FIFO. The DSP limiter delays audio even
// when its gain processing is disabled. Direct Mode never uses this FIFO.
static struct { uint32_t r, l; } history[LIMITER_MAX_DELAY];
static unsigned delay, cursor, primed;
static uint32_t reference[I2S_TONE_WORDS_PER_DMA_BUFFER];
static direct_stats_t totals;
static atomic_uint sequence, run, frames, nonzero, left_errors, right_errors;

void direct_request(bool enable) { requested = enable; }
unsigned direct_status(void) { return (unsigned)requested | ((unsigned)selected << 1); }

direct_stats_t direct_stats(void)
{
    // Single writer on Core 1. The reader retries if publication overlapped.
    for (;;) {
        unsigned first = sequence;
        if (first & 1u) continue;
        direct_stats_t s = {run, frames, nonzero, left_errors, right_errors};
        if (sequence == first) return s;
    }
}

void direct_begin_block(i2s_audio_fade_t *fade, uint32_t rate)
{
    count = 0;
    bool target = requested;
    if (target != bypass && !fade->level_q15) {
        bypass = target;
        peq_reset_history();
        limiter_reset(rate);
        selected = bypass;
    }
    switching = target != bypass;
    const unsigned latency = bypass ? 0u : limiter_delay_frames(rate);
    if (delay != latency || switching || !fade->level_q15) {
        cursor = primed = 0;
        delay = latency;
    }
    // Consume pending settings even when bypassed to keep live edits available.
    limiter_begin_block(peq_begin_block());
}

void direct_advance(i2s_audio_fade_t *fade)
{
    i2s_audio_fade_advance(fade, !switching);
}

static inline void pack_output(const audio_frame_t *frame, uint32_t fade,
                               uint32_t *dst, int32_t left, int32_t right)
{
    if (fade == I2S_AUDIO_FADE_MAX_Q15 && !switching) {
        uint32_t r = frame->usb_right, l = frame->usb_left;
        if (delay) {
            unsigned slot = cursor;
            if (++cursor == delay) cursor = 0;
            r = history[slot].r;
            l = history[slot].l;
            history[slot].r = frame->usb_right;
            history[slot].l = frame->usb_left;
        }
        if (primed < delay) {
            ++primed;
        } else {
            reference[2 * count] = r;
            reference[2 * count + 1] = l;
            ++count;
        }
        i2s_pack_frame(left, right, dst);
        return;
    }
    cursor = primed = 0;
    i2s_pack_frame(i2s_audio_scale_sample(left, fade), i2s_audio_scale_sample(right, fade), dst);
}

void pack_stream_frame(const audio_frame_t *frame, uint32_t fade, uint32_t *dst)
{
    int32_t left = frame->left, right = frame->right;
    if (!bypass) {
        float l, r;
        peq_process_float(left, right, &l, &r);
        limiter_process(&l, &r);
        left = peq_to_pcm24(l);
        right = peq_to_pcm24(r);
    }
    pack_output(frame, fade, dst, left, right);
}

// Record the independent USB samples, even in Direct Mode. The FIFO can
// wrap inside a block at 44.1 or 88.2 kHz. Keep DMA readback in direct_end_block.
static void steady_reference(const audio_frame_t *frames)
{
    const unsigned n = I2S_TONE_FRAMES_PER_DMA_BUFFER;
    if (!delay) {
        for (unsigned i = 0; i < n; ++i) {
            reference[2*i] = frames[i].usb_right;
            reference[2*i+1] = frames[i].usb_left;
        }
    } else {
        for (unsigned i = 0; i < n;) {
            const unsigned span = delay - cursor < n - i ? delay - cursor : n - i;
            for (unsigned j = 0; j < span; ++j) {
                reference[2*i] = history[cursor+j].r;
                reference[2*i+1] = history[cursor+j].l;
                history[cursor+j].r = frames[i].usb_right;
                history[cursor+j].l = frames[i].usb_left;
                ++i;
            }
            cursor += span;
            if (cursor == delay) cursor = 0;
        }
    }
    count = n;
}

// Only called for a complete DMA block. Scratch lives outside the IRQ stack.
void pack_stream_block(const audio_frame_t *frames, i2s_audio_fade_t *fade, uint32_t *dst)
{
    static peq_stereo_t audio[I2S_TONE_FRAMES_PER_DMA_BUFFER];
    if (!bypass) {
        peq_process_block(frames, audio, I2S_TONE_FRAMES_PER_DMA_BUFFER);
        limiter_process_block(audio, I2S_TONE_FRAMES_PER_DMA_BUFFER);
    }
    if (!switching && fade->level_q15 == I2S_AUDIO_FADE_MAX_Q15 && primed == delay) {
        steady_reference(frames);
        if (bypass) {
            for (unsigned i = 0; i < I2S_TONE_FRAMES_PER_DMA_BUFFER; ++i)
                i2s_pack_frame(frames[i].left, frames[i].right, dst + 2*i);
        } else {
            peq_pack_pcm24_block(audio, dst, I2S_TONE_FRAMES_PER_DMA_BUFFER);
        }
        return;
    }
    for (unsigned i = 0; i < I2S_TONE_FRAMES_PER_DMA_BUFFER; ++i) {
        direct_advance(fade);
        int32_t l = frames[i].left, r = frames[i].right;
        if (!bypass) {
            l = peq_to_pcm24(audio[i].l);
            r = peq_to_pcm24(audio[i].r);
        }
        pack_output(&frames[i], fade->level_q15, dst + 2*i, l, r);
    }
}

void direct_end_block(const volatile uint32_t *dma)
{
    // Only compare entire steady blocks. Read back actual DMA memory after
    // publishing the buffer. A flush, fade or gap breaks the measurement run.
    if (!dma) cursor = primed = 0;
    if (!dma || count != I2S_TONE_FRAMES_PER_DMA_BUFFER) {
        if (!totals.frames) return;
        totals = (direct_stats_t){.run = totals.run + 1u};
    } else {
        for (unsigned i=0; i<count*2; i+=2) {
            totals.right_errors += dma[i] != reference[i];
            totals.left_errors += dma[i+1] != reference[i+1];
            totals.nonzero += (reference[i] | reference[i+1]) != 0;
        }
        totals.frames += count;
    }
    unsigned prior = sequence;
    sequence = prior + 1u;
    run = totals.run;
    frames = totals.frames;
    nonzero = totals.nonzero;
    left_errors = totals.left_errors;
    right_errors = totals.right_errors;
    sequence = prior + 2u;
}
