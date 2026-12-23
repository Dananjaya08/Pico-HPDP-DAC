// Build with src/peq.c and the firmware src include directory.
#include "peq.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int32_t sample(int32_t l, int32_t r)
{
    int32_t sum = l + r;
    peq_process_frame(&l, &r);
    assert(abs(l + r - sum) <= 2);
    return r;
}

static void settle(void)
{
    for (int n = 0; n < 384; ++n) {
        if (n % 48 == 0) { peq_publish_core0(); peq_begin_block(); }
        assert(abs(sample(100000,100000) - 100000) <= 1);
    }
}

static double transfer(unsigned rate, unsigned hz)
{
    peq_reset_spatial_history();
    double in = 0, out = 0;
    for (unsigned n = 0; n < rate / 5; ++n) {
        int32_t x = (int32_t)(1000000 * sin(6.283185307179586 * hz * n / rate));
        int32_t y = sample(x,0);
        if (n >= rate / 10) {
            in += (double)x*x;
            out += (double)y*y;
        }
    }
    return sqrt(out/in);
}

int main(void)
{
    peq_init(44100);
    assert(peq_get_crossfeed() == 0);
    assert(sample(1234567,-7654321) == -7654321);
    assert(peq_set_crossfeed(30) && !peq_set_crossfeed(31));
    const unsigned rates[] = {44100, 48000, 88200, 96000};
    for (unsigned r = 0; r < sizeof rates / sizeof rates[0]; ++r) {
        const unsigned rate = rates[r];
        peq_set_sample_rate(rate);
        assert(sample(0,0) == 0);
        for (int bypass = 0; bypass < 2; ++bypass) {
            peq_set_enabled(!bypass);
            assert(peq_set_crossfeed(30));
            settle();
            double low = transfer(rate,100), high = transfer(rate,8000);
            assert(low > 0.295 && low < 0.300 && high < 0.03);
            printf("%u Hz, bypass %d: opposite channel at 100 Hz %.4f, 8 kHz %.4f\n",
                   rate,bypass,low,high);
            peq_reset_spatial_history();
            for (int n = 0; n < 300; ++n) sample(0,1000000);
            assert(abs(sample(0,1000000)-700000) < 2);
            assert(peq_set_width(0));
            peq_publish_core0(); peq_begin_block();
            for (int n = 0; n < 128; ++n) sample(1000000,0);
            assert(sample(1000000,0) == 500000);
            assert(peq_set_width(100) && peq_set_crossfeed(0));
            peq_publish_core0(); peq_begin_block();
            for (int n = 0; n < 127; ++n) sample(1000000,0);
            assert(sample(1000000,0) == 0);
        }
        assert(peq_set_crossfeed(30));
        peq_publish_core0(); peq_begin_block();
        for (int n = 0; n < 256; ++n) sample(1000000,0);
    }
}
