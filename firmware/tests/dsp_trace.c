// SPDX-License-Identifier: GPL-3.0-only
// Host differential test. Build the same source against both revisions,
// then compare the binary DMA words, PCM diagnostics and limiter meters.
#include "direct.h"
#include "i2s_tone_config.h"
#include "peq.h"
#include "limiter.h"
#include <stdio.h>
#undef NDEBUG
#include <assert.h>

static uint32_t seed = 777;
static int32_t sample(unsigned bits)
{
    seed = seed * 1664525u + 1013904223u;
    return (int32_t)((seed >> 8) & (bits == 16 ? 0xffff00u : 0xffffffu)) - 8388608;
}

static void edits(unsigned b)
{
    if (b == 1) peq_set_enabled(false);
    if (b == 3) limiter_set_enabled(false);
    if (b == 64) peq_set_enabled(true);
    if (b == 100) {
        assert(peq_set_preamp(-120) && peq_set_balance(120));
        assert(peq_set_crossfeed(30) && peq_set_width(150) && peq_set_bass_steps(12));
    }
    if (b < 120) return;
    if (b % 125 == 0) {
        for (unsigned i = 0; i < 10; ++i) {
            peq_band_t band = {(peq_filter_type_t)((i+b)%7), 50u << (i%9),
                               (int)((b+i)%17)-8, 0.8f, (b+i)%11!=0};
            assert(peq_set_band(i, &band));
        }
    }
    if (b % 17 < 3) {
        peq_band_t band;
        unsigned i = b%10;
        assert(peq_get_band(i, &band));
        band.gain_db = b%17 ? band.gain_db + 0.1f : 0;
        assert(peq_set_band(i, &band));
    }
    if (b%53 == 0) assert(peq_set_preamp((b%106) ? 100 : -120));
    if (b%23 == 0) limiter_set_enabled(b%46 == 0);
    if (b%71 == 0 || b%71 == 2 || b%71 == 5) peq_set_enabled(!peq_get_enabled());
    if (b%103 == 0) {
        bool on = b%206 == 0;
        assert(peq_set_width(on ? 150 : 100) && peq_set_balance(on ? 75 : 100));
        assert(peq_set_bass_steps(on ? 12 : 0) && peq_set_crossfeed(on ? 30 : 0));
    }
    if (b==815 || b==1650) direct_request(true);
    if (b==1000 || b==1800) direct_request(false);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    FILE *f = fopen(argv[1], "wb");
    assert(f);
    const unsigned rates[] = {44100,48000,88200,96000};
    enum { N = I2S_TONE_FRAMES_PER_DMA_BUFFER };
    for (unsigned k=0;k<4;k++) for (unsigned bits=16;bits<=24;bits+=8) {
        peq_init(rates[k]);
        limiter_reset(rates[k]);
        i2s_audio_fade_t fade = {0};
        for (unsigned b=0;b<2000;b++) {
            edits(b);
            peq_publish_core0();
            direct_begin_block(&fade,rates[k]);
            audio_frame_t in[N];
            uint32_t dma[2*N];
            for(unsigned i=0;i<N;i++) {
                in[i].left=sample(bits);
                in[i].right=sample(bits);
                in[i].usb_left=(uint32_t)in[i].left<<8;
                in[i].usb_right=(uint32_t)in[i].right<<8;
            }
            if (b%97 == 96) {
                for(unsigned i=0;i<N;i++) {
                    direct_advance(&fade);
                    pack_stream_frame(&in[i],fade.level_q15,dma+2*i);
                }
            } else {
                pack_stream_block(in,&fade,dma);
            }
            direct_end_block(dma);
            direct_stats_t d=direct_stats();
            uint32_t diag[]={d.run,d.frames,d.nonzero,d.left_errors,d.right_errors,
                             peq_clip_count(),limiter_take_reduction_cdb()};
            assert(fwrite(dma,sizeof dma,1,f)==1);
            assert(fwrite(diag,sizeof diag,1,f)==1);
        }
    }
    return fclose(f);
}
