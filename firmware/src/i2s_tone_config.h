#ifndef I2S_TONE_CONFIG_H_
#define I2S_TONE_CONFIG_H_

#include <stdint.h>

#define I2S_TONE_SYS_CLOCK_HZ 150000000u
#define I2S_TONE_DEFAULT_SAMPLE_RATE_HZ 48000u
#define I2S_TONE_SM_CLOCK_HZ 6144000u
#define I2S_TONE_CLKDIV_INT 24u
#define I2S_TONE_CLKDIV_FRAC8 106u
#define I2S_TONE_DIV_Q8_48000 6250u
#define I2S_TONE_FRAMES_PER_DMA_BUFFER 48u
#define I2S_TONE_WORDS_PER_FRAME 2u
#define I2S_TONE_WORDS_PER_DMA_BUFFER \
    (I2S_TONE_FRAMES_PER_DMA_BUFFER * I2S_TONE_WORDS_PER_FRAME)

_Static_assert(
    ((uint64_t)I2S_TONE_SYS_CLOCK_HZ * 256u) % I2S_TONE_SM_CLOCK_HZ == 0,
    "PIO clock divider must be exactly representable in 16.8 format");
_Static_assert(
    ((uint64_t)I2S_TONE_SYS_CLOCK_HZ * 256u) / I2S_TONE_SM_CLOCK_HZ ==
        (I2S_TONE_CLKDIV_INT * 256u + I2S_TONE_CLKDIV_FRAC8),
    "PIO clock divider does not match the selected integer/fraction");
_Static_assert(
    I2S_TONE_SYS_CLOCK_HZ % I2S_TONE_DEFAULT_SAMPLE_RATE_HZ == 0 &&
        I2S_TONE_SYS_CLOCK_HZ / I2S_TONE_DEFAULT_SAMPLE_RATE_HZ == 3125u,
    "48 kHz frame period must be 3125 system-clock cycles");
_Static_assert(
    I2S_TONE_SM_CLOCK_HZ == 2u * 64u * I2S_TONE_DEFAULT_SAMPLE_RATE_HZ,
    "PIO state machine clock must be two cycles per I2S bit clock");
_Static_assert(
    ((uint64_t)I2S_TONE_SYS_CLOCK_HZ * 2u) /
            I2S_TONE_DEFAULT_SAMPLE_RATE_HZ ==
        I2S_TONE_DIV_Q8_48000,
    "48 kHz Q8 divider does not match the system clock");
// 128 PIO cycles per stereo frame, Q8 fractional divider. Carry the
// remainder across equal-length DMA blocks for the 44.1 and 88.2 kHz rates.
typedef struct {
    uint32_t base, remainder, rate, accumulator;
} i2s_clock_t;

static inline i2s_clock_t i2s_clock_init(uint32_t rate)
{
    const uint32_t numerator = I2S_TONE_SYS_CLOCK_HZ * 2u;
    return (i2s_clock_t){numerator / rate, numerator % rate, rate, 0};
}

static inline uint32_t i2s_clock_next(i2s_clock_t *clock)
{
    clock->accumulator += clock->remainder;
    if (clock->accumulator < clock->rate) return clock->base;
    clock->accumulator -= clock->rate;
    return clock->base + 1u;
}

#endif
