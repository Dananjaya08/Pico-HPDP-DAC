#ifndef PEQ_H_
#define PEQ_H_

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
void peq_begin_block(void);
uint32_t peq_get_sample_rate(void);

/* Core 0 controls preamp in tenths of a dB. */
int16_t peq_get_preamp(void);
bool peq_set_preamp(int16_t tenths_db);

// 0..30% opposite-channel contribution at DC. Zero disables crossfeed.
uint8_t peq_get_crossfeed(void);
bool peq_set_crossfeed(uint8_t percent);
void peq_reset_crossfeed_history(void);

// Stereo width is independent of EQ bypass. 100% is transparent.
uint8_t peq_get_width(void);
bool peq_set_width(uint8_t percent);

bool peq_get_enabled(void);
void peq_set_enabled(bool enabled);

bool peq_get_band(uint8_t index, peq_band_t *band);
bool peq_set_band(uint8_t index, const peq_band_t *band);

/* Input and output are sign-extended PCM24. Call from the audio DMA IRQ. */
void peq_process_frame(int32_t *left, int32_t *right);

#endif
