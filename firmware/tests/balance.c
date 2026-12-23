#include "peq.h"
#include "audio_rates.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static void check(int target, int left, int right)
{
    assert(peq_set_balance(target));
    int32_t last_l = 0, last_r = 0;
    for (unsigned n = 0; n < 144; ++n) {
        if (n % 48 == 0) { peq_publish_core0(); peq_begin_block(); }
        int32_t l = 1000000, r = -500000;
        peq_process_frame(&l, &r);
        assert(l >= 0 && l <= 1000000 && r <= 250000 && r >= -500000);
        if (n) {
            assert(abs(l-last_l) <= 15626 && abs(r-last_r) <= 7814);
            if (n >= 127) assert(l == left && r == right);
        }
        last_l = l;
        last_r = r;
    }
}

int main(void)
{
    for (unsigned i = 0; i < AUDIO_RATE_COUNT; ++i) {
        peq_init(audio_rates[i]);
        assert(peq_get_balance() == 100);
        for (int on=0; on<=1; ++on) {
            peq_set_enabled(on);
            check(100,1000000,-500000);
            check(50,1000000,-250000);
            check(0,1000000,0);
            check(200,0,-500000);
            check(150,500000,-500000);
            assert(!peq_set_balance(201) && !peq_set_balance(-1));
            assert(peq_get_balance()==150);
        }
        assert(peq_set_width(0) && peq_set_crossfeed(30));
        peq_publish_core0(); peq_begin_block();
        for (int n=0;n<128;++n) {
            int32_t l=0,r=0;
            peq_process_frame(&l,&r);
        }
        check(0,250000,0);
        check(200,0,250000);
    }
    puts("Balance, bypass, mono and crossfeed passed at all four rates");
}
