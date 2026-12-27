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

static void check_swap(unsigned rate, bool eq, bool right)
{
    peq_init(rate);
    assert(!peq_get_swap());
    peq_set_enabled(eq);
    audio_frame_t in[48] = {0};
    peq_stereo_t out[48];
    for (unsigned i = 0; i < 48; ++i) {
        in[i].left = right ? 0 : 1048576;
        in[i].right = right ? 1048576 : 0;
    }
    unsigned pos = 0;
    for (unsigned b = 0; b < 14; ++b) {
        bool swap = b == 1 || (b >= 4 && b < 10);
        peq_set_swap(swap);
        peq_publish_core0();
        peq_begin_block();
        if (b == 2) {
            for (unsigned i = 0; i < 48; ++i)
                peq_process_float(in[i].left, in[i].right, &out[i].l, &out[i].r);
        } else peq_process_block(in, out, 48);
        for (unsigned i = 0; i < 48; ++i) {
            if (swap && pos < 128) ++pos;
            if (!swap && pos) --pos;
            int l = (right ? pos : 128 - pos) * 8192;
            assert(peq_to_pcm24(out[i].l) == l);
            assert(peq_to_pcm24(out[i].r) == 1048576 - l);
        }
    }
    peq_set_swap(true);
    peq_publish_core0();
    peq_begin_block();
    for (int j = 0; j < 128; ++j) {
        int32_t l = 0, r = 0;
        peq_process_frame(&l, &r);
    }
    assert(peq_set_balance(0));
    peq_publish_core0();
    peq_begin_block();
    for (int j = 0; j < 128; ++j) {
        int32_t l = 1000000, r = -500000;
        peq_process_frame(&l, &r);
        if (j == 127) assert(l == -500000 && r == 0);
    } // Balance still affects the physical output.
}

int main(void)
{
    for (unsigned i = 0; i < AUDIO_RATE_COUNT; ++i) {
        for (int eq = 0; eq <= 1; ++eq) {
            check_swap(audio_rates[i], eq, false);
            check_swap(audio_rates[i], eq, true);
        }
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
    puts("Swap, balance, bypass, mono and crossfeed passed at all four rates");
}
