#include "limiter.h"
#include "peq.h"
#include "audio_rates.h"
#include "i2s_tone_config.h"
#include "i2s_audio.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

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
    float hz, gain_db, q;
    peq_filter_type_t type;
} prepared_band_t;
static prepared_band_t control[PEQ_BAND_COUNT], pending[PEQ_BAND_COUNT];
static prepared_band_t active[PEQ_BAND_COUNT];
typedef struct {
    float gain;
    unsigned width, balance, bass, crossfeed;
    bool eq, limiter, swap;
} dsp_settings_t;
static dsp_settings_t settings = {.limiter = true};
static dsp_settings_t pending_settings, active_settings;
static atomic_uint config_swaps;
static bool bands_dirty, pending_bands;
static atomic_bool ready;
static bool dirty;
static unsigned swap_position; // Core 1 only, 0 = normal, 128 = exchanged
static bool reset_for_rate;
static peq_coeff_t effective_coeffs[PEQ_BAND_COUNT];
static peq_coeff_t transition_target[PEQ_BAND_COUNT];
static peq_state_t states[PEQ_BAND_COUNT];
static atomic_uint current_sample_rate_hz;
static int16_t preamp_tenths;
static float gain_now, gain_target, gain_step;
static unsigned gain_remaining;
static float balance_now, balance_target, balance_step;
static unsigned balance_remaining;
static float width_now, width_target, width_step;
static unsigned width_remaining;
static float feed_now, feed_target, feed_step, feed_alpha, side_low;
static unsigned feed_remaining;
#define BASS_MAX_STEPS 12u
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
static unsigned ramp_band;
static uint32_t fading_bands;
static float band_mix[PEQ_BAND_COUNT];
static uint32_t fading_out;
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
    settings.eq = true;
    settings.swap = false;
    swap_position = 0;
    preamp_tenths = 0;
    settings.gain = gain_now = gain_target = 1.0f;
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
    settings.bass = 0u;
    bass_now = bass_target = 0.0f;
    bass_remaining = 0;
    settings.crossfeed = 0u;
    feed_now = feed_target = 0.0f;
    feed_remaining = 0;
    spatial_rate(sample_rate_hz);
    settings.balance = 100u;
    balance_now = balance_target = 0.0f;
    balance_remaining = 0;
    settings.width = 100u;
    width_now = width_target = 1.0f;
    width_remaining = 0;
    ready = dirty = bands_dirty = reset_for_rate = false;
    settings.limiter = true;
    active_settings = settings;
    config_swaps = 0;
    block_enabled = true;
    transition_frames_left = fading_bands = 0u;
    fading_out = 0;
    eq_wet_mix = 1.0f;
    for (uint8_t i = 0; i < PEQ_BAND_COUNT; ++i) {
        bands[i].frequency_hz = default_frequencies_hz[i];
        bands[i].gain_db = 0.0f;
        bands[i].q = 1.0f;
        bands[i].enabled = true;
        bands[i].type = PEQ_FILTER_PEAK;
        const peq_coeff_t flat = {1.0f, 0, 0, 0, 0};
        control[i] = (prepared_band_t){.enabled=true, .hz=bands[i].frequency_hz,
                                      .q=1.0f, .type=PEQ_FILTER_PEAK};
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
    pending_settings = settings;
    pending_bands = bands_dirty;
    if (bands_dirty) {
        for (unsigned i = 0; i < PEQ_BAND_COUNT; ++i) pending[i] = control[i];
        bands_dirty = false;
    }
    atomic_store_explicit(&ready, true, memory_order_release);
    dirty = false;
}

uint32_t peq_config_swaps(void) { return config_swaps; }

void limiter_set_enabled(bool on) { settings.limiter = on; dirty = true; }
bool limiter_get_enabled(void) { return settings.limiter; }

// Small single-slider edits retain the delay history. Large jumps, filter
// changes and multi-band recalls fade only the affected filters through
// unity, replacing coefficients and delay state at zero wet contribution.
static void prepare_transition(unsigned rate, bool updated)
{
    uint32_t changed = 0;
    bool small = false;
    unsigned index = 0;
    for (unsigned i = 0; i < PEQ_BAND_COUNT; ++i) {
        const prepared_band_t *old = &active[i];
        const prepared_band_t *next = updated ? &pending[i] : old;
        peq_coeff_t c = next->coeff[rate];
        peq_coeff_t prev = transition_target[i];
        if (reset_for_rate) {
            effective_coeffs[i] = c;
        } else if (c.b0 != prev.b0 || c.b1 != prev.b1 || c.b2 != prev.b2 ||
                   c.a1 != prev.a1 || c.a2 != prev.a2) {
            changed |= 1u << i;
            index = i;
            small = old->enabled && next->enabled && old->type == next->type &&
                    fabsf(next->gain_db - old->gain_db) <= 2.0f &&
                    fabsf(next->hz - old->hz) <= old->hz * 0.1f &&
                    fabsf(next->q - old->q) <= old->q * 0.2f &&
                    fabsf(c.a1 - prev.a1) < 0.25f && fabsf(c.a2 - prev.a2) < 0.25f;
        }
        transition_target[i] = c;
        if (updated) active[i] = *next;
    }
    if (reset_for_rate) {
        transition_frames_left = fading_bands = 0;
        fading_out = 0;
        reset_for_rate = false;
    } else if (changed) {
        if (transition_frames_left) changed |= 1u << ramp_band;
        if (!fading_bands && small && changed == (1u << index)) {
            ramp_band = index;
            transition_frames_left = PEQ_TRANSITION_FRAMES;
        } else {
            transition_frames_left = 0;
            for (unsigned i = 0; i < PEQ_BAND_COUNT; ++i) {
                if ((changed & ~fading_bands) & (1u << i)) band_mix[i] = 1.0f;
            }
            fading_bands |= changed;
            fading_out |= changed;
        }
    }
}

// Core 1 counts each channel sample clamped before the output fade.
// Publish once per block so Core 0 can poll without per-sample atomics.
static uint32_t clip_count;
static atomic_uint published_clips;
uint32_t peq_clip_count(void)
{
    return atomic_load_explicit(&published_clips, memory_order_relaxed);
}

bool peq_begin_block(void)
{
    atomic_store_explicit(&published_clips, clip_count, memory_order_relaxed);
    const bool updated = atomic_load_explicit(&ready, memory_order_acquire);
    const bool new_bands = updated && pending_bands;
    if (new_bands || reset_for_rate)
        prepare_transition(audio_rate_index(current_sample_rate_hz), new_bands);
    if (updated) {
        active_settings = pending_settings;
        atomic_store_explicit(&ready, false, memory_order_release);
        config_swaps = config_swaps + 1u;
    }
    block_enabled = active_settings.eq;
    const float bass = bass_mix[active_settings.bass];
    if (bass != bass_target) {
        bass_target = bass;
        bass_remaining = PEQ_TRANSITION_FRAMES;
        bass_step = (bass_target - bass_now) / PEQ_TRANSITION_FRAMES;
    }
    const float feed = (float)active_settings.crossfeed * 0.01f;
    if (feed != feed_target) {
        feed_target = feed;
        feed_remaining = PEQ_TRANSITION_FRAMES;
        feed_step = (feed_target - feed_now) / PEQ_TRANSITION_FRAMES;
    }
    const float balance = ((int)active_settings.balance - 100) / 100.0f;
    if (balance != balance_target) {
        balance_target = balance;
        balance_remaining = PEQ_TRANSITION_FRAMES;
        balance_step = (balance_target - balance_now) / PEQ_TRANSITION_FRAMES;
    }
    const float width = (float)active_settings.width / 100.0f;
    if (width != width_target) {
        width_target = width;
        width_remaining = PEQ_TRANSITION_FRAMES;
        width_step = (width_target - width_now) / PEQ_TRANSITION_FRAMES;
    }
    const float gain = active_settings.gain;
    if (gain != gain_target) {
        gain_target = gain;
        gain_remaining = PEQ_TRANSITION_FRAMES;
        gain_step = (gain_target - gain_now) / PEQ_TRANSITION_FRAMES;
    }
    return active_settings.limiter;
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
    dirty = true;
    settings.gain = powf(10.0f, tenths_db / 200.0f);
    return true;
}

uint8_t peq_get_bass_steps(void)
{
    return (uint8_t)settings.bass;
}

bool peq_set_bass_steps(uint8_t steps)
{
    if (steps > BASS_MAX_STEPS) return false;
    dirty = true;
    settings.bass = steps;
    return true;
}

uint8_t peq_get_crossfeed(void)
{
    return (uint8_t)settings.crossfeed;
}

bool peq_set_crossfeed(uint8_t percent)
{
    if (percent > 30u) return false;
    dirty = true;
    settings.crossfeed = percent;
    return true;
}

bool peq_get_swap(void) { return settings.swap; }

void peq_set_swap(bool swap)
{
    if (settings.swap == swap) return;
    settings.swap = swap;
    dirty = true;
}

uint8_t peq_get_balance(void)
{
    return (uint8_t)settings.balance;
}

bool peq_set_balance(int position)
{
    if (position < 0 || position > 200) return false;
    dirty = true;
    settings.balance = (unsigned)position;
    return true;
}

uint8_t peq_get_width(void)
{
    return (uint8_t)settings.width;
}

bool peq_set_width(uint8_t percent)
{
    if (percent > 150u) return false;
    dirty = true;
    settings.width = percent;
    return true;
}

bool peq_get_enabled(void)
{
    return settings.eq;
}

void peq_set_enabled(bool enabled)
{
    settings.eq = enabled;
    dirty = true;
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
    control[index].hz = band->frequency_hz;
    control[index].gain_db = band->gain_db;
    control[index].q = band->q;
    control[index].type = band->type;
    for (unsigned i = 0; i < AUDIO_RATE_COUNT; ++i)
        control[index].coeff[i] = make_coeff(band, audio_rates[i]);
    bands[index] = *band;
    bands_dirty = true;
    dirty = true;
    return true;
}

int32_t peq_to_pcm24(float value)
{
    float scaled = value * PEQ_PCM_SCALE;
    if (scaled > (float)PEQ_PCM_MAX) {
        ++clip_count;
        scaled = (float)PEQ_PCM_MAX;
    } else if (scaled < (float)PEQ_PCM_MIN) {
        ++clip_count;
        scaled = (float)PEQ_PCM_MIN;
    }
    return (int32_t)scaled;
}

// Steady playback only. Keep quantization beside the clip counter so the
// compiler can inline both channels without changing the scalar conversion.
void peq_pack_pcm24_block(const peq_stereo_t *audio, uint32_t *dst, unsigned n)
{
    for (unsigned i = 0; i < n; ++i) {
        const int32_t l = peq_to_pcm24(audio[i].l);
        const int32_t r = peq_to_pcm24(audio[i].r);
        i2s_pack_frame(l, r, dst + 2*i);
    }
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

static inline void biquad(const peq_coeff_t *c, peq_state_t *s, float *left, float *right)
{
    const float l = *left, r = *right;
    float next = c->b0 * l + s->z1[0];
    s->z1[0] = c->b1 * l - c->a1 * next + s->z2[0];
    s->z2[0] = c->b2 * l - c->a2 * next;
    *left = next;
    next = c->b0 * r + s->z1[1];
    s->z1[1] = c->b1 * r - c->a1 * next + s->z2[1];
    s->z2[1] = c->b2 * r - c->a2 * next;
    *right = next;
}

static inline void process_band(unsigned i, float *left, float *right)
{
    biquad(&effective_coeffs[i], &states[i], left, right);
}

static inline void advance_coefficients(void)
{
    if (transition_frames_left > 0u) {
        const float step = 1.0f / (float)transition_frames_left;
        const unsigned i = ramp_band;
        peq_coeff_t *c = &effective_coeffs[i];
        const peq_coeff_t *t = &transition_target[i];
        c->b0 += (t->b0 - c->b0) * step;
        c->b1 += (t->b1 - c->b1) * step;
        c->b2 += (t->b2 - c->b2) * step;
        c->a1 += (t->a1 - c->a1) * step;
        c->a2 += (t->a2 - c->a2) * step;
        if (--transition_frames_left == 0u) *c = *t;
    }
}

static inline void advance_gain(void)
{
    if (gain_remaining && --gain_remaining == 0u) gain_now = gain_target;
    else if (gain_remaining) gain_now += gain_step;
}

static inline void process_fading_band(unsigned i, float *left, float *right)
{
    const uint32_t bit = 1u << i;
    if (fading_bands & bit) {
        const float step = 1.0f / PEQ_TRANSITION_FRAMES;
        if (fading_out & bit) {
            if (band_mix[i] > 0.0f) band_mix[i] -= step;
            if (band_mix[i] == 0.0f) {
                effective_coeffs[i] = transition_target[i];
                states[i] = (peq_state_t){0};
                fading_out &= ~bit;
            }
        } else {
            band_mix[i] += step;
            if (band_mix[i] == 1.0f) fading_bands &= ~bit;
        }
    }
    const float dry_l = *left, dry_r = *right;
    process_band(i, left, right);
    if (fading_bands & (1u << i)) {
        *left = dry_l + band_mix[i] * (*left - dry_l);
        *right = dry_r + band_mix[i] * (*right - dry_r);
    }
}

static inline void advance_wet(void)
{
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
}

// Crossfade only while changing routes. The settled path selects the
// original integer samples directly, with no interpolation or new delay.
static inline peq_stereo_t route_input(int32_t left, int32_t right)
{
    if (active_settings.swap) {
        if (swap_position < PEQ_TRANSITION_FRAMES) ++swap_position;
    } else if (swap_position) --swap_position;
    if (!swap_position) return (peq_stereo_t){left, right};
    if (swap_position == PEQ_TRANSITION_FRAMES) return (peq_stereo_t){right, left};
    const float delta = (float)(right - left) * ((float)swap_position / PEQ_TRANSITION_FRAMES);
    return (peq_stereo_t){left + delta, right - delta};
}

void peq_process_float(int32_t in_l, int32_t in_r, float *left, float *right)
{
    if (left == NULL || right == NULL) {
        return;
    }

    advance_coefficients();
    advance_wet();
    advance_gain();
    const peq_stereo_t routed = route_input(in_l, in_r);
    const float left_normalized = routed.l * gain_now / PEQ_PCM_SCALE;
    const float right_normalized = routed.r * gain_now / PEQ_PCM_SCALE;
    if (eq_wet_mix == 0.0f) {
        output_frame(left_normalized, right_normalized, left, right);
        return;
    }
    float output_left = left_normalized;
    float output_right = right_normalized;
    // Steady playback and single-band coefficient ramps need no wet/dry
    // bookkeeping. Keep the same filter order and state in both paths.
    if (!fading_bands) {
        for (unsigned i = 0; i < PEQ_BAND_COUNT; ++i)
            process_band(i, &output_left, &output_right);
    } else {
        for (uint8_t i = 0u; i < PEQ_BAND_COUNT; ++i) {
            process_fading_band(i, &output_left, &output_right);
        }
    }
    output_frame(left_normalized + eq_wet_mix * (output_left - left_normalized),
                 right_normalized + eq_wet_mix * (output_right - right_normalized), left, right);
}

// A ramp to unity can leave two samples of filter history. Only skip a
// stable identity once both channels' delay registers are empty.
static inline bool idle_band(unsigned i)
{
    const peq_coeff_t *c = &effective_coeffs[i];
    const peq_state_t *st = &states[i];
    return c->b0 == 1.0f && c->b1 == 0.0f && c->b2 == 0.0f &&
           c->a1 == 0.0f && c->a2 == 0.0f &&
           st->z1[0] == 0.0f && st->z1[1] == 0.0f &&
           st->z2[0] == 0.0f && st->z2[1] == 0.0f;
}

// A preset can start ten fades together. Keep a band's state local until
// the sample that changes its coefficients or completes the fade.
static void fade_block(unsigned i, peq_stereo_t *out, unsigned n)
{
    unsigned j = 0;
    const uint32_t bit = 1u << i;
    while (j < n && (fading_bands & bit)) {
        const bool down = (fading_out & bit) != 0;
        float mix = band_mix[i];
        const unsigned steps = (unsigned)((down ? mix : 1.0f - mix) * PEQ_TRANSITION_FRAMES);
        if (steps > 1) {
            const unsigned span = steps - 1 < n - j ? steps - 1 : n - j;
            const float step = (down ? -1.0f : 1.0f) / PEQ_TRANSITION_FRAMES;
            const peq_coeff_t c = effective_coeffs[i];
            peq_state_t st = states[i];
            const unsigned end = j + span;
            for (; j < end; ++j) {
                const float l = out[j].l, r = out[j].r;
                mix += step;
                biquad(&c, &st, &out[j].l, &out[j].r);
                out[j].l = l + mix * (out[j].l - l);
                out[j].r = r + mix * (out[j].r - r);
            }
            band_mix[i] = mix;
            states[i] = st;
        }
        if (j < n) {
            process_fading_band(i, &out[j].l, &out[j].r);
            ++j;
        }
    }
    for (; j < n; ++j)
        process_band(i, &out[j].l, &out[j].r);
}

static inline bool spatial_idle(void)
{
    return !bass_remaining && !width_remaining && !feed_remaining && !balance_remaining &&
           bass_now == 0.0f && width_now == 1.0f && feed_now == 0.0f && balance_now == 0.0f;
}

// Core 1 only. Reuse the existing DMA block, with no extra playback delay.
// Each band sees the same samples in the same order as the scalar path.
void peq_process_block(const audio_frame_t *frames, peq_stereo_t *out, unsigned n)
{
    static peq_stereo_t input[I2S_TONE_FRAMES_PER_DMA_BUFFER];
    if (n > I2S_TONE_FRAMES_PER_DMA_BUFFER) {
        for (unsigned j = 0; j < n; ++j)
            peq_process_float(frames[j].left, frames[j].right, &out[j].l, &out[j].r);
        return;
    }
    // On fade-out the first fully dry frame resets the filters before
    // processing. The 1/128 mix steps are exactly representable.
    unsigned wet = n;
    if (!block_enabled) {
        unsigned remaining = (unsigned)(eq_wet_mix * PEQ_TRANSITION_FRAMES);
        if (remaining <= n) wet = remaining ? remaining - 1 : 0;
    }
    const bool ramp = gain_remaining || !block_enabled || eq_wet_mix != 1.0f;
    const bool swap = active_settings.swap;
    if (swap_position == (swap ? PEQ_TRANSITION_FRAMES : 0u) && !gain_remaining) {
        for (unsigned j = 0; j < n; ++j) {
            const int32_t l = swap ? frames[j].right : frames[j].left;
            const int32_t r = swap ? frames[j].left : frames[j].right;
            out[j].l = (float)l * gain_now / PEQ_PCM_SCALE;
            out[j].r = (float)r * gain_now / PEQ_PCM_SCALE;
        }
    } else {
        for (unsigned j = 0; j < n; ++j) {
            const peq_stereo_t routed = route_input(frames[j].left, frames[j].right);
            advance_gain();
            out[j].l = routed.l * gain_now / PEQ_PCM_SCALE;
            out[j].r = routed.r * gain_now / PEQ_PCM_SCALE;
        }
    }
    if (wet) memcpy(input, out, wet * sizeof *input);
    const bool neutral = spatial_idle();
    for (unsigned i = 0; wet && i < PEQ_BAND_COUNT; ++i) {
        if (fading_bands & (1u << i)) {
            fade_block(i, out, wet);
        } else if (transition_frames_left && i == ramp_band) {
            for (unsigned j = 0; j < wet; ++j) {
                advance_coefficients();
                process_band(i, &out[j].l, &out[j].r);
            }
        } else if (!idle_band(i)) {
            // Locals keep coefficients and delay state in registers on Cortex-M33.
            const peq_coeff_t c = effective_coeffs[i];
            peq_state_t state = states[i];
            for (unsigned j = 0; j < wet; ++j)
                biquad(&c, &state, &out[j].l, &out[j].r);
            states[i] = state;
        }
    }
    if (!ramp) {
        for (unsigned j = 0; j < n; ++j) {
            // Retain the scalar wet mix's float rounding even at unity.
            const float l = input[j].l, r = input[j].r;
            out[j].l = l + (out[j].l - l);
            out[j].r = r + (out[j].r - r);
            if (!neutral) output_frame(out[j].l, out[j].r, &out[j].l, &out[j].r);
        }
        return;
    }
    // Coefficients advance through dry frames, but band fades pause.
    for (unsigned j = wet; transition_frames_left && j < n; ++j)
        advance_coefficients();
    for (unsigned j = 0; j < wet; ++j) {
        advance_wet();
        const float l = input[j].l, r = input[j].r;
        out[j].l = l + eq_wet_mix * (out[j].l - l);
        out[j].r = r + eq_wet_mix * (out[j].r - r);
    }
    if (wet < n && eq_wet_mix != 0.0f) advance_wet();
    if (!neutral) {
        for (unsigned j = 0; j < n; ++j)
            output_frame(out[j].l, out[j].r, &out[j].l, &out[j].r);
    }
}
