#include "peq.h"
#include "audio_rates.h"

#include <math.h>
#include <stddef.h>

#include <stdatomic.h>

#define PEQ_PCM_SCALE 8388608.0f
#define PEQ_PCM_MAX 8388607
#define PEQ_PCM_MIN (-8388608)
#define PEQ_MIN_FREQUENCY_HZ 20.0f
#define PEQ_MIN_GAIN_DB (-12.0f)
#define PEQ_MAX_GAIN_DB 12.0f
#define PEQ_MIN_Q 0.3f
#define PEQ_MAX_Q 10.0f
#define PEQ_PI 3.14159265358979323846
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
// Core 0 prepares all supported rates. Core 1 consumes one immutable
// snapshot per DMA block. Further edits coalesce in the control copy.
typedef struct {
    peq_coeff_t coeff[AUDIO_RATE_COUNT];
    bool enabled;
} prepared_band_t;
static prepared_band_t control[PEQ_BAND_COUNT], pending[PEQ_BAND_COUNT];
static prepared_band_t active[PEQ_BAND_COUNT];
static atomic_bool ready;
static bool dirty;
static bool reset_for_rate;
static peq_coeff_t effective_coeffs[PEQ_BAND_COUNT];
static peq_coeff_t transition_target[PEQ_BAND_COUNT];
static peq_state_t states[PEQ_BAND_COUNT];
static atomic_uint current_sample_rate_hz;
static atomic_bool eq_enabled;
static int16_t preamp_tenths;
static _Atomic float requested_gain;
static float gain_now, gain_target, gain_step;
static unsigned gain_remaining;
static atomic_uint requested_balance;
static float balance_now, balance_target, balance_step;
static unsigned balance_remaining;
static atomic_uint requested_width;
static float width_now, width_target, width_step;
static unsigned width_remaining;
static atomic_uint requested_crossfeed;
static float feed_now, feed_target, feed_step, feed_alpha, side_low;
static unsigned feed_remaining;
#define BASS_MAX_STEPS 12u
static atomic_uint requested_bass;
static float bass_mix[BASS_MAX_STEPS + 1u];
static float bass_now, bass_target, bass_step;
static unsigned bass_remaining;
static peq_coeff_t bass_by_rate[AUDIO_RATE_COUNT], bass_coeff;
static float feed_by_rate[AUDIO_RATE_COUNT];
static peq_state_t bass_state;

static void spatial_rate(uint32_t rate)
{
    const unsigned index = audio_rate_index(rate);
    feed_alpha = feed_by_rate[index];
    bass_coeff = bass_by_rate[index];
    peq_reset_spatial_history();
}

void peq_reset_spatial_history(void)
{
    side_low = 0.0f;
    bass_state = (peq_state_t){0};
}
static bool block_enabled;
static uint32_t transition_frames_left;
static float eq_wet_mix;
#define PEQ_TRANSITION_FRAMES 128u
static peq_coeff_t make_coeff(const peq_band_t *band, uint32_t sample_rate_hz)
{
    peq_coeff_t result = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    if (!band->enabled ||
        sample_rate_hz == 0u || band->frequency_hz >= (float)sample_rate_hz * 0.49f) {
        return result;
    }

    const double omega = 2.0 * PEQ_PI * band->frequency_hz / (float)sample_rate_hz;
    const double sine = sin(omega);
    const double cosine = cos(omega);
    if (band->type == PEQ_FILTER_PEAK) {
        if (fabsf(band->gain_db) < 0.0001) return result;
        const double a = pow(10.0, band->gain_db / 40.0);
        const double alpha = sine / (2.0 * band->q);
        const double a0 = 1.0 + alpha / a;
        result.b0 = (1.0 + alpha * a) / a0;
        result.b1 = (-2.0 * cosine) / a0;
        result.b2 = (1.0 - alpha * a) / a0;
        result.a1 = (-2.0 * cosine) / a0;
        result.a2 = (1.0 - alpha / a) / a0;
    } else if (band->type == PEQ_FILTER_LOW_SHELF ||
               band->type == PEQ_FILTER_HIGH_SHELF) {
        if (fabsf(band->gain_db) < 0.0001) return result;
        const double a = pow(10.0, band->gain_db / 40.0);
        const double beta = sqrt(a) * sine / band->q;
        const double sign = band->type == PEQ_FILTER_LOW_SHELF ? 1.0 : -1.0;
        const double a0 = a + 1.0 + sign * (a - 1.0) * cosine + beta;
        if (band->type == PEQ_FILTER_LOW_SHELF) {
            result.b0 = (a * ((a + 1.0) - (a - 1.0) * cosine + beta)) / a0;
            result.b1 = (2.0 * a * ((a - 1.0) - (a + 1.0) * cosine)) / a0;
            result.b2 = (a * ((a + 1.0) - (a - 1.0) * cosine - beta)) / a0;
            result.a1 = (-2.0 * ((a - 1.0) + (a + 1.0) * cosine)) / a0;
            result.a2 = ((a + 1.0) + (a - 1.0) * cosine - beta) / a0;
        } else {
            result.b0 = (a * ((a + 1.0) + (a - 1.0) * cosine + beta)) / a0;
            result.b1 = (-2.0 * a * ((a - 1.0) + (a + 1.0) * cosine)) / a0;
            result.b2 = (a * ((a + 1.0) + (a - 1.0) * cosine - beta)) / a0;
            result.a1 = (2.0 * ((a - 1.0) - (a + 1.0) * cosine)) / a0;
            result.a2 = ((a + 1.0) - (a - 1.0) * cosine - beta) / a0;
        }
    } else {
        const double alpha = sine / (2.0 * band->q);
        const double a0 = 1.0 + alpha;
        if (band->type == PEQ_FILTER_LOW_PASS) {
            result.b0 = ((1.0 - cosine) * 0.5) / a0;
            result.b1 = (1.0 - cosine) / a0;
            result.b2 = ((1.0 - cosine) * 0.5) / a0;
            result.a1 = (-2.0 * cosine) / a0;
            result.a2 = (1.0 - alpha) / a0;
        } else if (band->type == PEQ_FILTER_HIGH_PASS) {
            result.b0 = ((1.0 + cosine) * 0.5) / a0;
            result.b1 = (-(1.0 + cosine)) / a0;
            result.b2 = ((1.0 + cosine) * 0.5) / a0;
            result.a1 = (-2.0 * cosine) / a0;
            result.a2 = (1.0 - alpha) / a0;
        } else if (band->type == PEQ_FILTER_BAND_PASS) {
            result.b0 = alpha / a0;
            result.b1 = 0.0;
            result.b2 = -alpha / a0;
            result.a1 = (-2.0 * cosine) / a0;
            result.a2 = (1.0 - alpha) / a0;
        } else if (band->type == PEQ_FILTER_ALL_PASS) {
            result.b0 = (1.0 - alpha) / a0;
            result.b1 = (-2.0 * cosine) / a0;
            result.b2 = (1.0 + alpha) / a0;
            result.a1 = (-2.0 * cosine) / a0;
            result.a2 = (1.0 - alpha) / a0;
        }
    }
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

void peq_reset_history(void)
{
    reset_filter_states();
    peq_reset_spatial_history();
}

void peq_init(uint32_t sample_rate_hz)
{
    if (audio_rate_index(sample_rate_hz) == AUDIO_RATE_COUNT) {
        sample_rate_hz = 48000u;
    }

    current_sample_rate_hz = sample_rate_hz;
    eq_enabled = true;
    preamp_tenths = 0;
    requested_gain = gain_now = gain_target = 1.0f;
    gain_remaining = 0;
    // Prepare a fixed low shelf on Core 0. Ramping its mix keeps the poles
    // and delay states stable during live changes.
    const peq_band_t bass = {
        .type = PEQ_FILTER_LOW_SHELF, .frequency_hz = 120.0f,
        .gain_db = 6.0f, .q = 0.70710678f, .enabled = true
    };
    for (unsigned i = 0; i < AUDIO_RATE_COUNT; ++i) {
        bass_by_rate[i] = make_coeff(&bass, audio_rates[i]);
        feed_by_rate[i] = (float)(1.0 - exp(-2.0 * PEQ_PI * 700.0 / audio_rates[i]));
    }
    for (unsigned i = 0; i <= BASS_MAX_STEPS; ++i) {
        bass_mix[i] = (powf(10.0f, i / 40.0f) - 1.0f) / (powf(10.0f, 0.3f) - 1.0f);
    }
    requested_bass = 0u;
    bass_now = bass_target = 0.0f;
    bass_remaining = 0;
    requested_crossfeed = 0u;
    feed_now = feed_target = 0.0f;
    feed_remaining = 0;
    spatial_rate(sample_rate_hz);
    requested_balance = 100u;
    balance_now = balance_target = 0.0f;
    balance_remaining = 0;
    requested_width = 100u;
    width_now = width_target = 1.0f;
    width_remaining = 0;
    ready = dirty = reset_for_rate = false;
    block_enabled = true;
    transition_frames_left = 0u;
    eq_wet_mix = 1.0f;
    for (uint8_t i = 0; i < PEQ_BAND_COUNT; ++i) {
        bands[i].frequency_hz = default_frequencies_hz[i];
        bands[i].gain_db = 0.0f;
        bands[i].q = 1.0f;
        bands[i].enabled = true;
        bands[i].type = PEQ_FILTER_PEAK;
        const peq_coeff_t flat = {1.0f, 0, 0, 0, 0};
        control[i].enabled = true;
        for (unsigned j = 0; j < AUDIO_RATE_COUNT; ++j) control[i].coeff[j] = flat;
        active[i] = control[i];
        transition_target[i] = effective_coeffs[i] = flat;
    }
    reset_filter_states();
}

void peq_set_sample_rate(uint32_t sample_rate_hz)
{
    if (audio_rate_index(sample_rate_hz) == AUDIO_RATE_COUNT || sample_rate_hz == current_sample_rate_hz) {
        return;
    }

    current_sample_rate_hz = sample_rate_hz;
    reset_filter_states();
    spatial_rate(sample_rate_hz);
    reset_for_rate = true;
}

void peq_publish_core0(void)
{
    if (!dirty || atomic_load_explicit(&ready, memory_order_acquire)) return;
    for (unsigned i = 0; i < PEQ_BAND_COUNT; ++i) pending[i] = control[i];
    atomic_store_explicit(&ready, true, memory_order_release);
    dirty = false;
}

void peq_begin_block(void)
{
    block_enabled = eq_enabled;
    const float bass = bass_mix[peq_get_bass_steps()];
    if (bass != bass_target) {
        bass_target = bass;
        bass_remaining = PEQ_TRANSITION_FRAMES;
        bass_step = (bass_target - bass_now) / PEQ_TRANSITION_FRAMES;
    }
    const float feed = (float)peq_get_crossfeed() * 0.01f;
    if (feed != feed_target) {
        feed_target = feed;
        feed_remaining = PEQ_TRANSITION_FRAMES;
        feed_step = (feed_target - feed_now) / PEQ_TRANSITION_FRAMES;
    }
    const float balance = ((int)peq_get_balance() - 100) / 100.0f;
    if (balance != balance_target) {
        balance_target = balance;
        balance_remaining = PEQ_TRANSITION_FRAMES;
        balance_step = (balance_target - balance_now) / PEQ_TRANSITION_FRAMES;
    }
    const float width = (float)atomic_load_explicit(&requested_width, memory_order_relaxed) / 100.0f;
    if (width != width_target) {
        width_target = width;
        width_remaining = PEQ_TRANSITION_FRAMES;
        width_step = (width_target - width_now) / PEQ_TRANSITION_FRAMES;
    }
    const float gain = atomic_load_explicit(&requested_gain, memory_order_relaxed);
    if (gain != gain_target) {
        gain_target = gain;
        gain_remaining = PEQ_TRANSITION_FRAMES;
        gain_step = (gain_target - gain_now) / PEQ_TRANSITION_FRAMES;
    }
    const bool updated = atomic_load_explicit(&ready, memory_order_acquire);
    if (!updated && !reset_for_rate) return;
    const unsigned rate_index = audio_rate_index(current_sample_rate_hz);
    for (unsigned i = 0; i < PEQ_BAND_COUNT; ++i) {
        if (updated) active[i] = pending[i];
        transition_target[i] = active[i].coeff[rate_index];
        if (reset_for_rate) effective_coeffs[i] = transition_target[i];
    }
    if (updated) atomic_store_explicit(&ready, false, memory_order_release);
    transition_frames_left = reset_for_rate ? 0u : PEQ_TRANSITION_FRAMES;
    reset_for_rate = false;
}

uint32_t peq_get_sample_rate(void)
{
    return current_sample_rate_hz;
}

int16_t peq_get_preamp(void)
{
    return preamp_tenths;
}

bool peq_set_preamp(int16_t tenths_db)
{
    if (tenths_db < -240 || tenths_db > 120) return false;
    preamp_tenths = tenths_db;
    atomic_store_explicit(&requested_gain, powf(10.0f, tenths_db / 200.0f),
                          memory_order_relaxed);
    return true;
}

uint8_t peq_get_bass_steps(void)
{
    return (uint8_t)atomic_load_explicit(&requested_bass, memory_order_relaxed);
}

bool peq_set_bass_steps(uint8_t steps)
{
    if (steps > BASS_MAX_STEPS) return false;
    atomic_store_explicit(&requested_bass, steps, memory_order_relaxed);
    return true;
}

uint8_t peq_get_crossfeed(void)
{
    return (uint8_t)atomic_load_explicit(&requested_crossfeed, memory_order_relaxed);
}

bool peq_set_crossfeed(uint8_t percent)
{
    if (percent > 30u) return false;
    atomic_store_explicit(&requested_crossfeed, percent, memory_order_relaxed);
    return true;
}

uint8_t peq_get_balance(void)
{
    return (uint8_t)atomic_load_explicit(&requested_balance, memory_order_relaxed);
}

bool peq_set_balance(int position)
{
    if (position < 0 || position > 200) return false;
    atomic_store_explicit(&requested_balance, (unsigned)position, memory_order_relaxed);
    return true;
}

uint8_t peq_get_width(void)
{
    return (uint8_t)atomic_load_explicit(&requested_width, memory_order_relaxed);
}

bool peq_set_width(uint8_t percent)
{
    if (percent > 150u) return false;
    atomic_store_explicit(&requested_width, percent, memory_order_relaxed);
    return true;
}

bool peq_get_enabled(void)
{
    return eq_enabled;
}

void peq_set_enabled(bool enabled)
{
    eq_enabled = enabled;
}

bool peq_get_band(uint8_t index, peq_band_t *band)
{
    if (index >= PEQ_BAND_COUNT || band == NULL) {
        return false;
    }

    *band = bands[index];
    return true;
}

bool peq_set_band(uint8_t index, const peq_band_t *band)
{
    if (index >= PEQ_BAND_COUNT || band == NULL ||
        (unsigned)band->type > PEQ_FILTER_ALL_PASS ||
        !isfinite(band->frequency_hz) || !isfinite(band->gain_db) ||
        !isfinite(band->q) ||
        band->frequency_hz < PEQ_MIN_FREQUENCY_HZ ||
        band->gain_db < PEQ_MIN_GAIN_DB || band->gain_db > PEQ_MAX_GAIN_DB ||
        band->q < PEQ_MIN_Q || band->q > PEQ_MAX_Q ||
        band->frequency_hz >= 44100.0f * 0.49f) return false;

    control[index].enabled = band->enabled;
    for (unsigned i = 0; i < AUDIO_RATE_COUNT; ++i)
        control[index].coeff[i] = make_coeff(band, audio_rates[i]);
    bands[index] = *band;
    dirty = true;
    return true;
}

int32_t peq_to_pcm24(float value)
{
    float scaled = value * PEQ_PCM_SCALE;
    if (scaled > (float)PEQ_PCM_MAX) {
        scaled = (float)PEQ_PCM_MAX;
    } else if (scaled < (float)PEQ_PCM_MIN) {
        scaled = (float)PEQ_PCM_MIN;
    }
    return (int32_t)scaled;
}

static inline float bass_sample(float x, unsigned ch)
{
    const float y = bass_coeff.b0 * x + bass_state.z1[ch];
    bass_state.z1[ch] = bass_coeff.b1 * x - bass_coeff.a1 * y + bass_state.z2[ch];
    bass_state.z2[ch] = bass_coeff.b2 * x - bass_coeff.a2 * y;
    return x + bass_now * (y - x);
}

static inline void output_frame(float l, float r, float *left, float *right)
{
    if (bass_remaining) {
        bass_now += bass_step;
        if (--bass_remaining == 0u) {
            bass_now = bass_target;
            if (bass_now == 0.0f) bass_state = (peq_state_t){0};
        }
    }
    if (bass_now != 0.0f) {
        l = bass_sample(l, 0);
        r = bass_sample(r, 1);
    }
    if (width_remaining) {
        width_now += width_step;
        if (--width_remaining == 0u) width_now = width_target;
    }
    if (feed_remaining) {
        feed_now += feed_step;
        if (--feed_remaining == 0u) {
            feed_now = feed_target;
            if (feed_now == 0.0f) side_low = 0.0f;
        }
    }
    // The opposite-channel low-pass mix leaves the mid signal unchanged.
    if (width_now != 1.0f || feed_now != 0.0f) {
        const float mid = 0.5f * (l + r);
        float side = 0.5f * (l - r);
        if (feed_now != 0.0f) {
            side_low += feed_alpha * (side - side_low);
            side -= 2.0f * feed_now * side_low;
        }
        side *= width_now;
        l = mid + side;
        r = mid - side;
    }
    // Apply after the stereo mix so crossfeed cannot refill a muted channel.
    if (balance_remaining) {
        balance_now += balance_step;
        if (--balance_remaining == 0u) balance_now = balance_target;
    }
    if (balance_now > 0.0f) l *= 1.0f - balance_now;
    else if (balance_now < 0.0f) r *= 1.0f + balance_now;
    *left = l;
    *right = r;
}

void peq_process_float(int32_t in_l, int32_t in_r, float *left, float *right)
{
    if (left == NULL || right == NULL) {
        return;
    }

    if (transition_frames_left > 0u) {
        const float step = 1.0f / (float)transition_frames_left;
        for (uint8_t i = 0u; i < PEQ_BAND_COUNT; ++i) {
            effective_coeffs[i].b0 += (transition_target[i].b0 - effective_coeffs[i].b0) * step;
            effective_coeffs[i].b1 += (transition_target[i].b1 - effective_coeffs[i].b1) * step;
            effective_coeffs[i].b2 += (transition_target[i].b2 - effective_coeffs[i].b2) * step;
            effective_coeffs[i].a1 += (transition_target[i].a1 - effective_coeffs[i].a1) * step;
            effective_coeffs[i].a2 += (transition_target[i].a2 - effective_coeffs[i].a2) * step;
        }
        --transition_frames_left;
        if (transition_frames_left == 0u) {
            for (uint8_t i = 0u; i < PEQ_BAND_COUNT; ++i) {
                effective_coeffs[i] = transition_target[i];
                if (!active[i].enabled) states[i] = (peq_state_t){0};
            }
        }
    }

    const float wet_target = block_enabled ? 1.0f : 0.0f;
    const float wet_step = 1.0f / (float)PEQ_TRANSITION_FRAMES;
    if (eq_wet_mix < wet_target) {
        eq_wet_mix = fminf(wet_target, eq_wet_mix + wet_step);
    } else if (eq_wet_mix > wet_target) {
        eq_wet_mix = fmaxf(wet_target, eq_wet_mix - wet_step);
        if (!block_enabled && eq_wet_mix == 0.0f) {
            reset_filter_states();
        }
    }

    if (gain_remaining && --gain_remaining == 0u) gain_now = gain_target;
    else if (gain_remaining) gain_now += gain_step;
    const float left_normalized = (float)in_l * gain_now / PEQ_PCM_SCALE;
    const float right_normalized = (float)in_r * gain_now / PEQ_PCM_SCALE;
    if (eq_wet_mix == 0.0f) {
        output_frame(left_normalized, right_normalized, left, right);
        return;
    }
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
    output_frame(left_normalized + eq_wet_mix * (output_left - left_normalized),
                 right_normalized + eq_wet_mix * (output_right - right_normalized), left, right);
}
