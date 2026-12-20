#include "peq.h"

#include <math.h>
#include <stddef.h>
#include <stdatomic.h>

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
static peq_coeff_t coeffs[2][PEQ_BAND_COUNT];
static peq_coeff_t effective_coeffs[PEQ_BAND_COUNT];
static peq_coeff_t transition_target[PEQ_BAND_COUNT];
static peq_state_t states[PEQ_BAND_COUNT];
static volatile uint32_t current_sample_rate_hz = 48000u;
static volatile bool eq_enabled = true;
static volatile uint32_t active_coeff_bank;
static volatile uint32_t reading_coeff_bank = UINT32_MAX;
static volatile uint32_t rate_generation;
static uint32_t rate_generation_serviced;
static uint32_t effective_bank_seen;
static uint32_t transition_frames_left;
static float eq_wet_mix;
#define PEQ_TRANSITION_FRAMES 128u
static atomic_flag peq_writer_lock = ATOMIC_FLAG_INIT;

static void lock_state(void)
{
    while (atomic_flag_test_and_set_explicit(&peq_writer_lock, memory_order_acquire)) {
        tight_loop_contents();
    }
}

static void unlock_state(void)
{
    atomic_flag_clear_explicit(&peq_writer_lock, memory_order_release);
}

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
    active_coeff_bank = 0u;
    reading_coeff_bank = UINT32_MAX;
    rate_generation = 0u;
    rate_generation_serviced = 0u;
    effective_bank_seen = 0u;
    transition_frames_left = 0u;
    eq_wet_mix = 1.0f;
    atomic_flag_clear(&peq_writer_lock);
    for (uint8_t i = 0; i < PEQ_BAND_COUNT; ++i) {
        bands[i].frequency_hz = default_frequencies_hz[i];
        bands[i].gain_db = 0.0f;
        bands[i].q = 1.0f;
        bands[i].enabled = true;
        coeffs[0][i] = make_peaking_coeff(&bands[i], sample_rate_hz);
        coeffs[1][i] = coeffs[0][i];
        effective_coeffs[i] = coeffs[0][i];
        transition_target[i] = coeffs[0][i];
    }
    reset_filter_states();
}

void peq_set_sample_rate(uint32_t sample_rate_hz)
{
    if (sample_rate_hz == 0u) {
        return;
    }

    current_sample_rate_hz = sample_rate_hz;
    __dmb();
    ++rate_generation;
}

static void publish_coefficients_locked(uint32_t sample_rate_hz)
{
    const uint32_t target = active_coeff_bank ^ 1u;
    while (reading_coeff_bank == target) {
        tight_loop_contents();
    }
    for (uint8_t i = 0u; i < PEQ_BAND_COUNT; ++i) {
        coeffs[target][i] = make_peaking_coeff(&bands[i], sample_rate_hz);
    }
    __dmb();
    active_coeff_bank = target;
}

void peq_service_core1(void)
{
    if (rate_generation_serviced == rate_generation) return;
    lock_state();
    const uint32_t generation = rate_generation;
    const uint32_t sample_rate_hz = current_sample_rate_hz;
    publish_coefficients_locked(sample_rate_hz);
    rate_generation_serviced = generation;
    unlock_state();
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
    lock_state();
    eq_enabled = enabled;
    unlock_state();
}

bool peq_get_band(uint8_t index, peq_band_t *band)
{
    if (index >= PEQ_BAND_COUNT || band == NULL) {
        return false;
    }

    lock_state();
    *band = bands[index];
    unlock_state();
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

        lock_state();
        if (current_sample_rate_hz != sample_rate_hz) {
            unlock_state();
            continue;
        }
        bands[index] = *band;
        publish_coefficients_locked(sample_rate_hz);
        unlock_state();
        return true;
    }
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
    if (left == NULL || right == NULL) {
        return;
    }

    uint32_t bank;
    do {
        bank = active_coeff_bank;
        reading_coeff_bank = bank;
        __dmb();
    } while (bank != active_coeff_bank);

    if (bank != effective_bank_seen) {
        for (uint8_t i = 0u; i < PEQ_BAND_COUNT; ++i) {
            transition_target[i] = coeffs[bank][i];
        }
        effective_bank_seen = bank;
        transition_frames_left = PEQ_TRANSITION_FRAMES;
    }
    reading_coeff_bank = UINT32_MAX;

    if (transition_frames_left > 0u) {
        const float divisor = (float)transition_frames_left;
        for (uint8_t i = 0u; i < PEQ_BAND_COUNT; ++i) {
            effective_coeffs[i].b0 += (transition_target[i].b0 - effective_coeffs[i].b0) / divisor;
            effective_coeffs[i].b1 += (transition_target[i].b1 - effective_coeffs[i].b1) / divisor;
            effective_coeffs[i].b2 += (transition_target[i].b2 - effective_coeffs[i].b2) / divisor;
            effective_coeffs[i].a1 += (transition_target[i].a1 - effective_coeffs[i].a1) / divisor;
            effective_coeffs[i].a2 += (transition_target[i].a2 - effective_coeffs[i].a2) / divisor;
        }
        --transition_frames_left;
    }

    const float wet_target = eq_enabled ? 1.0f : 0.0f;
    const float wet_step = 1.0f / (float)PEQ_TRANSITION_FRAMES;
    if (eq_wet_mix < wet_target) {
        eq_wet_mix = fminf(wet_target, eq_wet_mix + wet_step);
    } else if (eq_wet_mix > wet_target) {
        eq_wet_mix = fmaxf(wet_target, eq_wet_mix - wet_step);
    }

    const float left_normalized = (float)*left / PEQ_PCM_SCALE;
    const float right_normalized = (float)*right / PEQ_PCM_SCALE;
    float output_left = left_normalized;
    float output_right = right_normalized;
    for (uint8_t i = 0u; i < PEQ_BAND_COUNT; ++i) {
        const peq_coeff_t *const c = &effective_coeffs[i];
        peq_state_t *const s = &states[i];
        float next = c->b0 * output_left + s->z1[0];
        s->z1[0] = c->b1 * output_left - c->a1 * next + s->z2[0];
        s->z2[0] = c->b2 * output_left - c->a2 * next;
        output_left = next;
        next = c->b0 * output_right + s->z1[1];
        s->z1[1] = c->b1 * output_right - c->a1 * next + s->z2[1];
        s->z2[1] = c->b2 * output_right - c->a2 * next;
        output_right = next;
    }
    *left = float_to_pcm24(left_normalized + eq_wet_mix * (output_left - left_normalized));
    *right = float_to_pcm24(right_normalized + eq_wet_mix * (output_right - right_normalized));
}
