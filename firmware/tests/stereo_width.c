// Host test: cc -std=c11 -Isrc tests/stereo_width.c src/peq.c -lm -o width_test
#include "peq.h"
#include <assert.h>
#include <stdio.h>

static void check(int32_t l, int32_t r, int32_t expected_l, int32_t expected_r)
{
    peq_process_frame(&l, &r);
    assert(l == expected_l && r == expected_r);
}

static void settle(unsigned percent)
{
    assert(peq_set_width(percent));
    for (unsigned i = 0; i < 128; i++) {
        if (i % 48 == 0) { peq_publish_core0(); peq_begin_block(); }
        check(123456, 123456, 123456, 123456);
    }
}

int main(void)
{
    const unsigned rates[] = {44100, 48000, 88200, 96000};
    for (unsigned r = 0; r < sizeof rates / sizeof rates[0]; ++r) {
        const unsigned rate = rates[r];
        peq_init(rate);
        assert(peq_get_width() == 100);
        for (unsigned bypass = 0; bypass <= 1; bypass++) {
            peq_set_enabled(!bypass);
            settle(100);
            check(-8388608, 8388607, -8388608, 8388607);
            assert(peq_set_width(0));
            for (int i = 1; i <= 128; i++) {
                if (i % 48 == 1) { peq_publish_core0(); peq_begin_block(); }
                check(12800, -12800, 12800 - i * 100, i * 100 - 12800);
            }
            check(4000, 0, 2000, 2000);
            settle(50);
            check(0, 4000, 1000, 3000);
            settle(150);
            check(4000, 0, 5000, -1000);
            check(8000000, -8000000, 8388607, -8388608);
            assert(!peq_set_width(151) && peq_get_width() == 150);
        }
    }
    puts("Stereo width tests passed");
}
