#include "peq.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static double measure(unsigned rate, unsigned hz)
{
    double in = 0, out = 0;
    for (unsigned i = 0; i < rate/5; ++i) {
        if (i % 48 == 0) { peq_publish_core0(); peq_begin_block(); }
        const double x = (int32_t)(1000000 * sin(6.283185307179586 * hz * i / rate));
        int32_t l = (int32_t)x, r = 0;
        peq_process_frame(&l, &r);
        assert(r == 0);
        if (i >= rate/10) {
            in += x * x;
            out += (double)l * l;
        }
    }
    return 10.0 * log10(out / in);
}

int main(void)
{
    peq_init(48000);
    assert(peq_get_bass_steps() == 0);
    const unsigned rates[] = {44100, 48000, 88200, 96000};
    for (unsigned r = 0; r < sizeof rates / sizeof rates[0]; ++r) {
        const unsigned rate = rates[r];
        peq_set_sample_rate(rate);
        for (int enabled = 0; enabled <= 1; ++enabled) {
            peq_set_enabled(enabled);
            for (unsigned steps = 0; steps <= 12; ++steps) {
                assert(peq_set_bass_steps(steps));
                assert(!peq_set_bass_steps(13) && peq_get_bass_steps() == steps);
                assert(fabs(measure(rate,20) - steps*0.5) < 0.04);
                assert(fabs(measure(rate,1000)) < 0.03);
            }
            double mid = measure(rate,120);
            printf("%u Hz EQ %d: 120 Hz gain %.3f dB\n",rate,enabled,mid);
            assert(fabs(mid - 3.0) < 0.02);
            assert(peq_set_bass_steps(0));
            peq_publish_core0(); peq_begin_block();
            for (int i=0; i<128; ++i) {
                int32_t l=123456, r=-543210;
                peq_process_frame(&l,&r);
                if (i==127) assert(l==123456 && r==-543210);
            }
        }
    }
}
