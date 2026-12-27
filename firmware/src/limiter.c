#include "limiter.h"
#include <math.h>
#include <stdatomic.h>
#include <string.h>

#define CEILING 0.8912509f  // -1 dBFS, rounded down
typedef struct { float l, r; } frame_t;
static frame_t delay[LIMITER_MAX_DELAY];
static unsigned length, pos;
static unsigned hold_frames, hold_left;
static float gain, attack_step, release, previous_peak, current_peak;
static bool enabled = true;
static _Atomic float published_gain = 1.0f;
static atomic_uint meter_epoch;
static unsigned seen_epoch;
static float min_gain = 1.0f, block_min = 1.0f;

uint16_t limiter_take_reduction_cdb(void)
{
    // Single reader requests a fresh peak window at the next DMA boundary.
    const float g = published_gain;
    meter_epoch = meter_epoch + 1u;
    return (uint16_t)(-2000.0f * log10f(fmaxf(g, 0.000001f)) + 0.5f);
}

void limiter_reset(uint32_t rate)
{
    length = limiter_delay_frames(rate);
    // 1 - exp(-1 / (0.100 * rate)). No transcendental calls on Core 1.
    switch (rate) {
    case 44100u: release = 0.0002267317f; break;
    case 88200u: release = 0.0001133723f; break;
    case 96000u: release = 0.0001041612f; break;
    default: release = 0.0002083116f; break;
    }
    memset(delay, 0, sizeof delay);
    pos = 0;
    // Opposite peaks of a 20 Hz sine are 25 ms apart. Bridge that gap
    // without adding audio delay or slowing the attack on a larger peak.
    hold_frames = (rate * 26u + 999u) / 1000u;
    hold_left = 0;
    gain = min_gain = block_min = 1.0f;
    published_gain = 1.0f;
    attack_step = current_peak = previous_peak = 0.0f;
}

void limiter_begin_block(bool on)
{
    enabled = on;
    // A poll can arrive mid-block. Always include that whole block in the new window.
    const unsigned epoch = meter_epoch;
    if (seen_epoch != epoch) {
        seen_epoch = epoch;
        min_gain = 1.0f;
    }
    min_gain = fminf(min_gain, block_min);
    published_gain = min_gain;
    block_min = 1.0f;
}

void limiter_process(float *left, float *right)
{
    const frame_t out = delay[pos];
    delay[pos] = (frame_t){*left, *right};
    const float peak = fmaxf(fabsf(*left), fabsf(*right));
    current_peak = fmaxf(current_peak, peak);

    // Two adjacent 1 ms windows cover every sample still in the delay,
    // including the sample leaving it. The release hold is independent.
    const float detector = fmaxf(previous_peak, current_peak);
    if (++pos == length) {
        pos = 0;
        previous_peak = current_peak;
        current_peak = 0.0f;
    }

    if (!enabled) {
        // Keep the delay running in bypass and return smoothly to unity.
        hold_left = 0;
        gain = fminf(1.0f, gain + 1.0f / 128.0f);
        attack_step = 0.0f;
    } else {
        const float target = detector > CEILING ? CEILING / detector : 1.0f;
        // Only refresh on peaks that need the current attenuation. Allow
        // a small tolerance for peaks falling between sample positions.
        if (peak > CEILING && peak * gain >= CEILING * 0.9999f) {
            hold_left = hold_frames;
        } else if (hold_left) {
            --hold_left;
        }
        if (target < gain) {
            // A larger incoming peak may accelerate an attack, never slow it.
            attack_step = fmaxf(attack_step, (gain - target) / (float)length);
            gain = fmaxf(target, gain - attack_step);
            if (gain == target) attack_step = 0.0f;
        } else {
            attack_step = 0.0f;
            if (!hold_left) {
                const float next = gain + (target - gain) * release;
                // At high rates the release increment can round to zero
                // before reaching unity. Finish once float32 stops advancing.
                gain = (target == 1.0f && (next == gain || next > 0.9998f)) ? target : next;
            }
        }
        // Guard the first delayed samples when enabling during a loud passage.
        const float leaving = fmaxf(fabsf(out.l), fabsf(out.r));
        if (leaving * gain > CEILING) gain = CEILING / leaving;
    }
    block_min = fminf(block_min, gain);
    *left = out.l * gain;
    *right = out.r * gain;
}

// At unity the delay still runs, including its detector history. Reuse
// contiguous spans up to each detector boundary and resume the scalar
// envelope at the very first over-ceiling input, before consuming it.
void limiter_process_block(peq_stereo_t *audio, unsigned n)
{
    unsigned i = 0;
    if (gain == 1.0f && !hold_left && attack_step == 0.0f) {
        while (i < n && (!enabled || (previous_peak <= CEILING && current_peak <= CEILING))) {
            const unsigned span = n - i < length - pos ? n - i : length - pos;
            unsigned j = 0;
            float high = current_peak;
            for (; j < span; ++j) {
                const float l = audio[i+j].l, r = audio[i+j].r;
                const float peak = fmaxf(fabsf(l), fabsf(r));
                if (enabled && peak > CEILING) break;
                high = fmaxf(high, peak);
                const frame_t out = delay[pos+j];
                delay[pos+j] = (frame_t){l, r};
                audio[i+j] = (peq_stereo_t){out.l, out.r};
            }
            current_peak = high;
            i += j;
            pos += j;
            if (pos == length) {
                pos = 0;
                previous_peak = current_peak;
                current_peak = 0.0f;
            }
            if (j < span) break;
        }
    }
    for (; i < n; ++i)
        limiter_process(&audio[i].l, &audio[i].r);
}
