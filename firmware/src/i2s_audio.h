#ifndef I2S_AUDIO_H_
#define I2S_AUDIO_H_

#include <stdbool.h>
#include <stdint.h>

#define I2S_AUDIO_FADE_MAX_Q15 32768u
#define I2S_AUDIO_FADE_STEP_Q15 14u

typedef struct {
    uint32_t level_q15;
} i2s_audio_fade_t;

/* Fade state is owned by the DMA IRQ once streaming is integrated. */
void i2s_audio_fade_reset(i2s_audio_fade_t *fade);
void i2s_audio_fade_advance(i2s_audio_fade_t *fade, bool fade_in);

/* sample is sign-extended PCM24; fade_q15 is clamped to the Q15 unity value. */
int32_t i2s_audio_scale_sample(int32_t sample, uint32_t fade_q15);

/* Packs the current PIO FIFO order: right channel first, then left. */
static inline void i2s_pack_frame(int32_t left, int32_t right, uint32_t dst[2])
{
    dst[0] = (uint32_t)right << 8;
    dst[1] = (uint32_t)left << 8;
}

#endif
