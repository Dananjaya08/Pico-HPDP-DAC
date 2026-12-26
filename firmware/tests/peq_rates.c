// Host regression for rate changes without resending the user's settings.
#include "peq.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <string.h>
#include <math.h>
#include <stdio.h>

// This used to overshoot full scale before the limiter on a -20 dBFS input.
static void rapid_bass_edits(void)
{
    peq_init(96000);
    float peak = 0;
    for (unsigned block=0; block<4000; ++block) {
        if (block % 16 == 0) {
            const bool boost = (block / 16) & 1;
            peq_band_t b = {PEQ_FILTER_PEAK, boost ? 30 : 500,
                            boost ? 12 : -12, 1, true};
            assert(peq_set_band(0, &b));
            peq_publish_core0();
        }
        peq_begin_block();
        for (unsigned i=0; i<48; ++i) {
            int x = (int)(838861 * sin((block*48+i)*6.283185307*40/96000));
            float l, r;
            peq_process_float(x, x, &l, &r);
            assert(isfinite(l) && l == r);
            peak = fmaxf(peak, fabsf(l));
        }
    }
    printf("Rapid 40 Hz edits peak %.5f FS\n", peak);
    assert(peak > 0.11f && peak < 0.4f);
}

// Compare pre-limiter float samples through edits, bypass and filter resets.
// Reinitialize for each pass so both implementations start with identical state.
static void compare_blocks(unsigned rate)
{
    enum { N = 48, BLOCKS = 2000 };
    static peq_stereo_t reference[BLOCKS][N];
    for (unsigned pass = 0; pass < 2; ++pass) {
        uint32_t seed = 777;
        peq_init(rate);
        assert(peq_set_preamp(-40) && peq_set_balance(121));
        assert(peq_set_crossfeed(30) && peq_set_width(150) && peq_set_bass_steps(12));
        for (unsigned b = 0; b < BLOCKS; ++b) {
            if (b % 125 == 0) {
                for (unsigned i = 0; i < PEQ_BAND_COUNT; ++i) {
                    peq_band_t band = {(peq_filter_type_t)((i+b)%7), 50u << (i%9),
                                       (int)((b+i)%17)-8, 0.8f, (b+i)%11 != 0};
                    assert(peq_set_band(i, &band));
                }
            }
            if (b % 17 == 1 || b % 17 == 2) {
                peq_band_t band;
                unsigned i = b % PEQ_BAND_COUNT;
                assert(peq_get_band(i, &band));
                band.gain_db += 0.1f;
                assert(peq_set_band(i, &band));
            }
            if (b % 211 == 0) peq_set_enabled(b % 422 == 0);
            if (b % 137 == 0) assert(peq_set_preamp(b % 274 ? -35 : -40));
            peq_publish_core0();
            peq_begin_block();
            audio_frame_t frames[N];
            peq_stereo_t out[N];
            for (unsigned j = 0; j < N; ++j) {
                seed = seed * 1664525u + 1013904223u;
                frames[j] = (audio_frame_t){.left=(int)(seed>>8)-8388608,
                                            .right=(int)(seed&16777215)-8388608};
                if (!pass) peq_process_float(frames[j].left, frames[j].right,
                                             &reference[b][j].l, &reference[b][j].r);
            }
            if (pass) {
                peq_process_block(frames, out, N);
                assert(memcmp(out, reference[b], sizeof out) == 0);
            }
        }
    }
    printf("%u Hz: %u stereo frames identical before limiter\n", rate, N * BLOCKS);
}

int main(void)
{
    compare_blocks(44100);
    compare_blocks(48000);
    compare_blocks(88200);
    compare_blocks(96000);
    rapid_bass_edits();
    peq_init(48000);
    peq_set_enabled(true);
    const peq_band_t band = {PEQ_FILTER_PEAK, 8000, 6, 4, true};
    assert(peq_set_band(0, &band));
    peq_publish_core0();
    const unsigned rates[] = {96000, 44100, 88200, 48000, 96000};
    for (unsigned i = 0; i < sizeof rates / sizeof rates[0]; ++i) {
        const unsigned rate = rates[i];
        peq_set_sample_rate(rate);
        assert(peq_get_sample_rate() == rate);
        double input = 0, output = 0;
        for (unsigned n = 0; n < rate / 5; ++n) {
            if (n % 48 == 0) peq_begin_block();
            const int32_t x = (int32_t)(1000000 * sin(6.283185307179586 * 8000 * n / rate));
            int32_t l = x, r = -x;
            peq_process_frame(&l, &r);
            assert(l == -r);
            if (n >= rate / 10) {
                input += (double)x * x;
                output += (double)l * l;
            }
        }
        const double gain = 10 * log10(output / input);
        printf("%u Hz: 8 kHz peak %.4f dB\n", rate, gain);
        assert(fabs(gain - 6) < 0.01);
    }
}
