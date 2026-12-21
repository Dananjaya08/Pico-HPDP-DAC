// cc -std=c11 -Isrc tests/usb_pcm.c src/i2s_audio.c -o usb_pcm_test
#include "usb_pcm.h"
#include "i2s_audio.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    assert(pcm_sample_bytes(0) == 0 && pcm_sample_bytes(3) == 0);
    assert(pcm_sample_bytes(1) == 3 && pcm_sample_bytes(2) == 2);
    assert(!pcm_packet_valid(0, 0));
    for (unsigned n = 0; n <= 300; ++n) {
        assert(pcm_packet_valid(2, n) == (n <= 196 && n % 4 == 0));
        assert(pcm_packet_valid(3, n) == (n <= 294 && n % 6 == 0));
    }
    // Opposite bit patterns catch sign, scaling and L/R order mistakes.
    for (int32_t l = -32768; l <= 32767; ++l) {
        const int32_t r = -1 - l;
        const uint8_t raw[] = {
            (uint8_t)l, (uint8_t)((uint16_t)l >> 8),
            (uint8_t)r, (uint8_t)((uint16_t)r >> 8)
        };
        const uint8_t packed[] = {0, raw[0], raw[1], 0, raw[2], raw[3]};
        audio_frame_t a = pcm_decode_frame(raw, 2);
        audio_frame_t b = pcm_decode_frame(packed, 3);
        assert(a.left == l * 256 && a.right == r * 256);
        assert(a.left == b.left && a.right == b.right);
        uint32_t slots[2];
        i2s_pack_frame(a.left, a.right, slots);
        assert(slots[0] == ((uint32_t)r << 16));
        assert(slots[1] == ((uint32_t)l << 16));
    }
    const uint8_t edges[] = {0xff, 0xff, 0x7f, 0, 0, 0x80};
    audio_frame_t edge = pcm_decode_frame(edges, 3);
    assert(edge.left == 8388607 && edge.right == -8388608);
    puts("PCM16 full range, packed PCM24, packet lengths and I2S slots passed");
}
