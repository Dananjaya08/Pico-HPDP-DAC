#include "peq.h"

#include <math.h>
#include <stddef.h>

#include "hardware/sync.h"

#define PEQ_PCM_SCALE 8388608.0f
#define PEQ_PCM_MAX 8388607
#define PEQ_PCM_MIN (-8388608)
#define PEQ_MIN_FREQUENCY_HZ 20.0f
#define PEQ_MIN_GAIN_DB (-12.0f)
#define PEQ_MAX_GAIN_DB 12.0f
#define PEQ_MIN_Q 0.3f
#define PEQ_MAX_Q 10.0f
#define PEQ_PI 3.14159265358979323846f

typedef struct {
    float b0;
    float b1;
    float b2;
    float a1;
    float a2;
} peq_coeff_t;

typedef struct {
    float z1[2];
    float z2[2];
} peq_state_t;

static const float default_frequencies_hz[PEQ_BAND_COUNT] = {
    31.25f, 62.5f, 125.0f, 250.0f, 500.0f,
    1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f
};

static peq_band_t bands[PEQ_BAND_COUNT];
static peq_coeff_t coeffs[PEQ_BAND_COUNT];
static peq_state_t states[PEQ_BAND_COUNT];
static volatile uint32_t current_sample_rate_hz = 48000u;
static volatile bool eq_enabled = true;

static peq_coeff_t make_peaking_coeff(const peq_band_t *band, uint32_t sample_rate_hz)
{
    peq_coeff_t result = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    if (!band->enabled || fabsf(band->gain_db) < 0.0001f ||
        sample_rate_hz == 0u || band->frequency_hz >= (float)sample_rate_hz * 0.49f) {
        return result;
    }

    const float omega = 2.0f * PEQ_PI * band->frequency_hz / (float)sample_rate_hz;
    const float sine = sinf(omega);
    const float cosine = cosf(omega);
    const float alpha = sine / (2.0f * band->q);
    const float a = powf(10.0f, band->gain_db / 40.0f);
    const float a0 = 1.0f + alpha / a;

    result.b0 = (1.0f + alpha * a) / a0;
    result.b1 = (-2.0f * cosine) / a0;
    result.b2 = (1.0f - alpha * a) / a0;
    result.a1 = (-2.0f * cosine) / a0;
    result.a2 = (1.0f - alpha / a) / a0;
    return result;
}

static void reset_filter_states(void)
{
    for (uint8_t i = 0; i < PEQ_BAND_COUNT; ++i) {
        for (uint8_t channel = 0; channel < 2u; ++channel) {
            states[i].z1[channel] = 0.0f;
            states[i].z2[channel] = 0.0f;
        }
    }
}

void peq_init(uint32_t sample_rate_hz)
{
    if (sample_rate_hz == 0u) {
        sample_rate_hz = 48000u;
    }

    current_sample_rate_hz = sample_rate_hz;
    eq_enabled = true;
    for (uint8_t i = 0; i < PEQ_BAND_COUNT; ++i) {
        bands[i].frequency_hz = default_frequencies_hz[i];
        bands[i].gain_db = 0.0f;
        bands[i].q = 1.0f;
        bands[i].enabled = true;
        coeffs[i] = make_peaking_coeff(&bands[i], sample_rate_hz);
    }
    reset_filter_states();
}

void peq_set_sample_rate(uint32_t sample_rate_hz)
{
    if (sample_rate_hz == 0u) {
        return;
    }

    current_sample_rate_hz = sample_rate_hz;
    for (uint8_t i = 0; i < PEQ_BAND_COUNT; ++i) {
        coeffs[i] = make_peaking_coeff(&bands[i], sample_rate_hz);
    }
    reset_filter_states();
}

uint32_t peq_get_sample_rate(void)
{
    return current_sample_rate_hz;
}

bool peq_get_enabled(void)
{
    return eq_enabled;
}

void peq_set_enabled(bool enabled)
{
    uint32_t irq_state = save_and_disable_interrupts();
    eq_enabled = enabled;
    reset_filter_states();
    restore_interrupts(irq_state);
}

bool peq_get_band(uint8_t index, peq_band_t *band)
{
    if (index >= PEQ_BAND_COUNT || band == NULL) {
        return false;
    }

    uint32_t irq_state = save_and_disable_interrupts();
    *band = bands[index];
    restore_interrupts(irq_state);
    return true;
}

bool peq_set_band(uint8_t index, const peq_band_t *band)
{
    if (index >= PEQ_BAND_COUNT || band == NULL ||
        !isfinite(band->frequency_hz) || !isfinite(band->gain_db) ||
        !isfinite(band->q) ||
        band->frequency_hz < PEQ_MIN_FREQUENCY_HZ ||
        band->gain_db < PEQ_MIN_GAIN_DB || band->gain_db > PEQ_MAX_GAIN_DB ||
        band->q < PEQ_MIN_Q || band->q > PEQ_MAX_Q) {
        return false;
    }

    for (;;) {
        const uint32_t sample_rate_hz = current_sample_rate_hz;
        if (band->frequency_hz >= (float)sample_rate_hz * 0.49f) {
            return false;
        }

        const peq_coeff_t next_coeff = make_peaking_coeff(band, sample_rate_hz);
        uint32_t irq_state = save_and_disable_interrupts();
        if (current_sample_rate_hz != sample_rate_hz) {
            restore_interrupts(irq_state);
            continue;
        }

        bands[index] = *band;
        coeffs[index] = next_coeff;
        states[index].z1[0] = 0.0f;
        states[index].z1[1] = 0.0f;
        states[index].z2[0] = 0.0f;
        states[index].z2[1] = 0.0f;
        restore_interrupts(irq_state);
        return true;
    }
}

static float process_channel(float input, uint8_t channel)
{
    float output = input;
    for (uint8_t i = 0; i < PEQ_BAND_COUNT; ++i) {
        const peq_coeff_t *const c = &coeffs[i];
        peq_state_t *const s = &states[i];
        const float next = c->b0 * output + s->z1[channel];
        s->z1[channel] = c->b1 * output - c->a1 * next + s->z2[channel];
        s->z2[channel] = c->b2 * output - c->a2 * next;
        output = next;
    }
    return output;
}

static int32_t float_to_pcm24(float value)
{
    float scaled = value * PEQ_PCM_SCALE;
    if (scaled > (float)PEQ_PCM_MAX) {
        scaled = (float)PEQ_PCM_MAX;
    } else if (scaled < (float)PEQ_PCM_MIN) {
        scaled = (float)PEQ_PCM_MIN;
    }
    return (int32_t)scaled;
}

void peq_process_frame(int32_t *left, int32_t *right)
{
    if (left == NULL || right == NULL || !eq_enabled) {
        return;
    }

    const float left_normalized = (float)*left / PEQ_PCM_SCALE;
    const float right_normalized = (float)*right / PEQ_PCM_SCALE;
    *left = float_to_pcm24(process_channel(left_normalized, 0u));
    *right = float_to_pcm24(process_channel(right_normalized, 1u));
}
