// SPDX-License-Identifier: GPL-3.0-only
#include "direct.h"
#include "usb_pcm.h"
#include "peq.h"
#include "limiter.h"
#include "i2s_tone_config.h"
// Keep test assertions and the setup calls inside them in optimized builds.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>

enum { N = I2S_TONE_FRAMES_PER_DMA_BUFFER };
static uint32_t dma[N*2], seed=12345;
static i2s_audio_fade_t fade;
static uint32_t sample(unsigned i)
{
    const uint32_t edge[] = {0, 0x80000000, 0x7fffffff, 0xffffffff, 0x00000100, 0x12345678};
    if (i<6) return edge[i];
    seed = seed * 1664525u + 1013904223u;
    return seed;
}

static void block(unsigned bytes, unsigned rate, bool exact, bool corrupt)
{
    peq_publish_core0();
    direct_begin_block(&fade,rate);
    audio_frame_t frames[N];
    uint32_t expected[2*N];
    for (unsigned i=0;i<N;i++) {
        uint32_t l=sample(i), r=sample(N-i-1);
        uint8_t wire[6];
        unsigned shift=32-8*bytes;
        for(unsigned j=0;j<bytes;j++) {
            wire[j]=(uint8_t)(l>>(shift+8*j));
            wire[j+bytes]=(uint8_t)(r>>(shift+8*j));
        }
        expected[2*i]=(r>>shift)<<shift;
        expected[2*i+1]=(l>>shift)<<shift;
        frames[i]=pcm_decode_frame(wire,bytes);
    }
    pack_stream_block(frames,&fade,dma);
    if (exact) {
        for (unsigned i=0;i<N;i++) {
            assert(dma[2*i]==expected[2*i]);
            assert(dma[2*i+1]==expected[2*i+1]);
        }
    }
    if(corrupt) { dma[1]^=256; dma[8]^=65536; }
    direct_end_block(dma);
}

int main(void)
{
    unsigned rates[]={44100,48000,88200,96000};
    // A neutral path must compare equal despite lookahead, including at
    // fractional-kHz rates. With -6 dB the same checker must see both channels.
    for (unsigned k=0;k<4;k++) for(unsigned bytes=2;bytes<=3;bytes++) {
        unsigned rate=rates[k];
        peq_init(rate);
        peq_publish_core0();
        limiter_set_enabled(false);
        limiter_reset(rate);
        i2s_audio_fade_reset(&fade);
        for(unsigned i=0;i<150;i++) block(bytes,rate,false,false);
        direct_stats_t flat=direct_stats();
        assert(flat.frames>4000 && flat.nonzero>0);
        assert(!flat.left_errors && !flat.right_errors);
        assert(peq_set_preamp(-60));
        for(unsigned i=0;i<100;i++) block(bytes,rate,false,false);
        direct_stats_t cut=direct_stats();
        assert(cut.left_errors>4500 && cut.right_errors>4500);
        assert(cut.frames-flat.frames==100*N);
        direct_end_block(NULL);
        assert(!direct_stats().frames && direct_stats().run != cut.run);
        printf("%u-bit / %u Hz: flat DSP matched, -6 dB detected L=%u R=%u\n",
               bytes*8,rate,cut.left_errors,cut.right_errors);
    }
    peq_init(48000);
    assert(!direct_status());
    peq_set_swap(true);
    assert(peq_set_preamp(-150) && peq_set_width(0) && peq_set_crossfeed(30));
    assert(peq_set_balance(0) && peq_set_bass_steps(12));
    peq_set_enabled(true);
    peq_band_t b={PEQ_FILTER_PEAK,1000,10,1,true};
    assert(peq_set_band(0,&b));
    peq_publish_core0();
    limiter_set_enabled(true);
    for (unsigned k=0;k<4;k++) for(unsigned bytes=2;bytes<=3;bytes++) {
        unsigned rate=rates[k];
        peq_set_sample_rate(rate);
        limiter_reset(rate);
        direct_request(true);
        for(unsigned i=0;i<110;i++) block(bytes,rate,false,false);
        assert(direct_status()==3);
        direct_stats_t before=direct_stats();
        for(unsigned i=0;i<6000;i++) block(bytes,rate,true,false);
        direct_stats_t after=direct_stats();
        assert(after.frames-before.frames==6000*N && after.nonzero>before.nonzero);
        assert(!after.left_errors && !after.right_errors);
        block(bytes,rate,true,true);
        assert(direct_stats().left_errors==1 && direct_stats().right_errors==1);
        direct_request(false);
        block(bytes,rate,false,false);
        assert(direct_status()==2 && direct_stats().frames==0);
        assert(direct_stats().run!=before.run);
        for(unsigned i=0;i<110;i++) block(bytes,rate,false,false);
        assert(!direct_status() && peq_get_preamp()==-150 && peq_get_balance()==0);
        assert(limiter_get_enabled() && peq_get_enabled());
        for(unsigned i=0;i<N;i++) assert(dma[2*i]==0); // restored hard-left balance
        printf("%u-bit / %u Hz: %u exact frames, injected faults detected, DSP restored\n",bytes*8,rate,6000*N);
    }
}
