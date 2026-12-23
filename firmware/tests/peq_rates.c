// Host regression for rate changes without resending the user's settings.
#include "peq.h"
#include <assert.h>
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

int main(void)
{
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
