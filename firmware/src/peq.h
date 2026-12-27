#ifndef PEQ_H_
#define PEQ_H_

#include "audio_ring.h"
#include <stdbool.h>
#include <stdint.h>

#define PEQ_BAND_COUNT 10u

typedef enum {
    PEQ_FILTER_PEAK = 0,
    PEQ_FILTER_LOW_SHELF = 1,
    PEQ_FILTER_HIGH_SHELF = 2,
    PEQ_FILTER_LOW_PASS = 3,
    PEQ_FILTER_HIGH_PASS = 4,
    PEQ_FILTER_BAND_PASS = 5,
    PEQ_FILTER_ALL_PASS = 6,
} peq_filter_type_t;

typedef struct {
    peq_filter_type_t type;
    float frequency_hz;
    float gain_db;
    float q;
    bool enabled;
} peq_band_t;

void peq_init(uint32_t sample_rate_hz);
void peq_set_sample_rate(uint32_t sample_rate_hz);
void peq_publish_core0(void);
// Core 1 consumes a complete snapshot and returns its limiter switch.
bool peq_begin_block(void);
uint32_t peq_clip_count(void);
uint32_t peq_config_swaps(void);
uint32_t peq_get_sample_rate(void);

/* Core 0 controls preamp in tenths of a dB. */
int16_t peq_get_preamp(void);
bool peq_set_preamp(int16_t tenths_db);

// 0..30% opposite-channel contribution at DC. Zero disables crossfeed.
uint8_t peq_get_crossfeed(void);
bool peq_set_crossfeed(uint8_t percent);
void peq_reset_spatial_history(void);
void peq_reset_history(void);

// Independent 120 Hz bass shelf, in half-dB steps from 0 to 12.
uint8_t peq_get_bass_steps(void);
bool peq_set_bass_steps(uint8_t steps);

// Stereo width is independent of EQ bypass. 100% is transparent.
// 0 = left only, 100 = center, 200 = right only.
bool peq_get_swap(void);
void peq_set_swap(bool swap);
uint8_t peq_get_balance(void);
bool peq_set_balance(int position);

uint8_t peq_get_width(void);
bool peq_set_width(uint8_t percent);

bool peq_get_enabled(void);
void peq_set_enabled(bool enabled);

bool peq_get_band(uint8_t index, peq_band_t *band);
bool peq_set_band(uint8_t index, const peq_band_t *band);

// Keep headroom through DSP until the output limiter has run.
typedef struct { float l, r; } peq_stereo_t;
void peq_process_block(const audio_frame_t *frames, peq_stereo_t *out, unsigned n);
void peq_process_float(int32_t in_l, int32_t in_r, float *left, float *right);
int32_t peq_to_pcm24(float value);
void peq_pack_pcm24_block(const peq_stereo_t *audio, uint32_t *dst, unsigned n);

// Standalone chain without lookahead for direct PEQ processing and host tests.
static inline void peq_process_frame(int32_t *left, int32_t *right)
{
    float l, r;
    peq_process_float(*left, *right, &l, &r);
    *left = peq_to_pcm24(l);
    *right = peq_to_pcm24(r);
}

#endif
