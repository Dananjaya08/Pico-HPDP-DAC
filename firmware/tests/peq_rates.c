// Host regression for rate changes without resending the user's settings.
#include "peq.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

int main(void)
{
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
