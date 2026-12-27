// cc -std=c11 -Isrc tests/limiter.c src/limiter.c src/peq.c -lm -o limiter_test
#include "limiter.h"
#include "peq.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static float frame(float input)
{
    float l = input, r = -input * 0.25f;
    limiter_process(&l, &r);
    assert(isfinite(l) && fabsf(l) <= 0.891251f);
    assert(r == -l * 0.25f);
    return l;
}

// Fit the fundamental over the final second to exclude the startup ramp.
// The remaining RMS relative to the fitted tone includes gain modulation.
static void check_sustained_tone(unsigned rate, unsigned hz)
{
    peq_init(rate);
    assert(peq_set_preamp(100));
    limiter_reset(rate);
    const double omega = 6.283185307179586 * hz / rate;
    double sine = 0, cosine = 0, energy = 0, peak = 0;
    for (unsigned i = 0; i < 2 * rate; ++i) {
        if (i % 48 == 0) {
            limiter_begin_block(limiter_get_enabled());
            peq_publish_core0(); peq_begin_block();
        }
        const int32_t sample = (int32_t)(8388607 * sin(omega * i));
        float l, r;
        peq_process_float(sample, sample, &l, &r);
        limiter_process(&l, &r);
        const double x = peq_to_pcm24(l) / 8388608.0;
        peak = fmax(peak, fabs(x));
        if (i < rate) continue;
        sine += x * sin(omega * i);
        cosine += x * cos(omega * i);
        energy += x * x;
    }
    const double fundamental = 2 * (sine * sine + cosine * cosine) / rate;
    assert(fundamental > 0 && peak > 0.89 && peak <= 0.891251);
    const double residual = sqrt(fmax(0, energy - fundamental) / fundamental);
    printf("%u Hz rate, %u Hz tone, +10 dB: %.5f%% residual\n", rate, hz, residual * 100);
    assert(residual < 0.0001);
}

static void compare_blocks(unsigned rate)
{
    enum { blocks = 256, n = 48 };
    static peq_stereo_t reference[blocks][n];
    uint16_t meter[blocks];
    for (unsigned pass = 0; pass < 2; ++pass) {
        limiter_reset(rate);
        for (unsigned b = 0; b < blocks; ++b) {
            peq_stereo_t x[n];
            limiter_begin_block(b % 32 < 26);
            for (unsigned i = 0; i < n; ++i) {
                x[i].l = i == b % n && b % 32 == 6 ? -1.5f : 0.25f;
                x[i].r = i == n-1 && b % 32 == 31 ? 2.0f : -0.125f;
            }
            if (pass) limiter_process_block(x, n);
            for (unsigned i = 0; i < n; ++i) {
                if (!pass) {
                    limiter_process(&x[i].l, &x[i].r);
                    reference[b][i] = x[i];
                } else {
                    assert(reference[b][i].l == x[i].l);
                    assert(reference[b][i].r == x[i].r);
                }
            }
            uint16_t reduction = limiter_take_reduction_cdb();
            if (!pass) meter[b] = reduction;
            else assert(meter[b] == reduction);
        }
    }
    limiter_begin_block(true);
}

int main(void)
{
    assert(limiter_get_enabled());
    const unsigned rates[] = {44100, 48000, 88200, 96000};
    for (unsigned r = 0; r < sizeof rates / sizeof rates[0]; ++r) {
        const unsigned rate = rates[r];
        compare_blocks(rate);
        peq_init(rate);
        peq_begin_block();
        const uint32_t start = peq_clip_count();
        assert(peq_to_pcm24(-1.0f) == -8388608);
        assert(peq_to_pcm24(8388607.0f/8388608.0f) == 8388607);
        peq_begin_block();
        assert(peq_clip_count() == start);
        assert(peq_to_pcm24(1.0f) == 8388607);
        assert(peq_to_pcm24(-1.25f) == -8388608);
        peq_begin_block();
        assert(peq_clip_count() == start + 2);
        check_sustained_tone(rate, 20);
        check_sustained_tone(rate, 40);
        check_sustained_tone(rate, 100);
        check_sustained_tone(rate, 1000);
        const unsigned n = rate / 1000;
        limiter_reset(rate);
        for (unsigned i=0; i<n; ++i) assert(frame(0.25f)==0);
        assert(frame(0.25f)==0.25f);
        float last=0.25f;
        for (unsigned i=0; i<n; ++i) {
            float y=frame(i==0?2.0f:0.25f);
            assert(y<last && last-y<0.005f);
            last=y;
        }
        assert(fabsf(frame(0.25f)-0.891251f)<0.00001f);
        limiter_begin_block(limiter_get_enabled());
        assert(abs((int)limiter_take_reduction_cdb()-702)<=1);
        // A poll during the next audio block must not erase its peak.
        frame(0.25f);
        (void)limiter_take_reduction_cdb();
        limiter_begin_block(limiter_get_enabled());
        limiter_begin_block(limiter_get_enabled());
        assert(abs((int)limiter_take_reduction_cdb()-702)<=1);
        limiter_begin_block(limiter_get_enabled());
        // The impulse entered one lookahead interval before it was heard.
        for (unsigned i=0; i<rate/40; i++) last=frame(0.25f);
        assert(fabsf(last/0.25f-0.445625f)<0.001f);
        for (unsigned i=0; i<rate/10; i++) last=frame(0.25f);
        assert(fabsf(last/0.25f-0.796f)<0.005f);
        for (unsigned i=0; i<rate; i++) last=frame(0.25f);
        assert(last==0.25f);
        limiter_begin_block(limiter_get_enabled());
        (void)limiter_take_reduction_cdb();
        frame(0.25f);
        limiter_begin_block(limiter_get_enabled());
        assert(limiter_take_reduction_cdb()==0);
        // Bypass maintains delay. A hot right channel is already queued on re-enable.
        limiter_set_enabled(false);
        limiter_begin_block(limiter_get_enabled());
        for (unsigned i=0; i<=n; i++) {
            float l=-0.5f, r=2.0f;
            limiter_process(&l,&r);
            if(i<n) assert(l==0.25f); else assert(l==-0.5f && r==2.0f);
        }
        limiter_set_enabled(true);
        limiter_begin_block(limiter_get_enabled());
        float l=0,r=0;
        limiter_process(&l,&r);
        assert(fabsf(r-0.891251f)<0.00001f && l==-r*0.25f);
        limiter_reset(rate);
        for (unsigned i=0;i<n;i++) assert(frame(0)==0);
        // Drive combined DSP above full scale and verify the final PCM output.
        peq_init(rate);
        assert(peq_set_preamp(120) && peq_set_width(150));
        assert(peq_set_crossfeed(15) && peq_set_bass_steps(12));
        int max_pcm=0;
        for (unsigned i=0;i<rate;i++) {
            if(i%48==0){peq_publish_core0(); peq_begin_block();limiter_begin_block(limiter_get_enabled());}
            peq_process_float(i%233<115?8000000:-8000000, i%91<45?2000000:-2000000,&l,&r);
            limiter_process(&l,&r);
            assert(isfinite(l) && isfinite(r));
            assert(fabsf(l)<=0.891251f && fabsf(r)<=0.891251f);
            if(abs(peq_to_pcm24(l))>max_pcm)max_pcm=abs(peq_to_pcm24(l));
        }
        peq_begin_block();
        assert(peq_clip_count() == start + 2);
        assert(max_pcm>7400000);
        printf("%u Hz: delay %u, max PCM %d, linked gain and release passed\n",rate,n,max_pcm);
    }
}
