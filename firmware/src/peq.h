#ifndef PEQ_H_
#define PEQ_H_

#include <stdbool.h>
#include <stdint.h>

#define PEQ_BAND_COUNT 10u

typedef struct {
    float frequency_hz;
    float gain_db;
    float q;
    bool enabled;
} peq_band_t;

void peq_init(uint32_t sample_rate_hz);
void peq_set_sample_rate(uint32_t sample_rate_hz);
void peq_service_core1(void);
uint32_t peq_get_sample_rate(void);

bool peq_get_enabled(void);
void peq_set_enabled(bool enabled);

bool peq_get_band(uint8_t index, peq_band_t *band);
bool peq_set_band(uint8_t index, const peq_band_t *band);

/* Input and output are sign-extended PCM24. Call from the audio DMA IRQ. */
void peq_process_frame(int32_t *left, int32_t *right);

#endif
