#ifndef USB_PCM_H_
#define USB_PCM_H_

#include "audio_ring.h"

// Alternate 0 stops the stream. Keep the original packed PCM24 on alt 1.
enum { PCM_ALT_IDLE = 0, PCM_ALT_24 = 1, PCM_ALT_16 = 2 };
#define PCM_MAX_FRAMES_PER_PACKET 97u  // 96 kHz plus one frame for feedback
#define PCM_MAX_PACKET(sample_bytes) (PCM_MAX_FRAMES_PER_PACKET * 2u * (sample_bytes))

static inline uint8_t pcm_sample_bytes(uint8_t alt)
{
    return alt == PCM_ALT_24 ? 3u : alt == PCM_ALT_16 ? 2u : 0u;
}

static inline bool pcm_packet_valid(uint8_t bytes, uint16_t size)
{
    return (bytes == 2u || bytes == 3u) && size <= PCM_MAX_PACKET(bytes) &&
           size % (2u * bytes) == 0u;
}

// Both formats enter the ring as signed PCM24. Multiplication keeps the
// PCM16 level unchanged without left-shifting a negative signed integer.
static inline int32_t pcm_decode_sample(const uint8_t *p, uint8_t bytes)
{
    const int32_t low = (int32_t)p[0] | ((int32_t)p[1] << 8);
    if (bytes == 2u) return ((low ^ 0x8000) - 0x8000) * 256;
    const int32_t value = low | ((int32_t)p[2] << 16);
    return (value ^ 0x800000) - 0x800000;
}

static inline audio_frame_t pcm_decode_frame(const uint8_t *p, uint8_t bytes)
{
    // Construct the reference directly from wire bytes without sign extension
    // or the sample decoder. Keep it paired with the same ring entry on flush.
    const uint8_t *r = p + bytes;
    const uint32_t lref = ((uint32_t)p[bytes-1] << 24) | ((uint32_t)p[bytes-2] << 16);
    const uint32_t rref = ((uint32_t)r[bytes-1] << 24) | ((uint32_t)r[bytes-2] << 16);
    return (audio_frame_t){
        pcm_decode_sample(p, bytes), pcm_decode_sample(r, bytes),
        lref | (bytes == 3 ? (uint32_t)p[0] << 8 : 0),
        rref | (bytes == 3 ? (uint32_t)r[0] << 8 : 0)
    };
}
#endif
