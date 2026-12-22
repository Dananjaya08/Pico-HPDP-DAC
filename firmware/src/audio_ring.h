#ifndef AUDIO_RING_H_
#define AUDIO_RING_H_

#include <stdbool.h>
#include <stdint.h>

#define AUDIO_RING_CAPACITY 4096u

typedef struct {
    int32_t left;
    int32_t right;
    // Independent USB byte reference, already aligned for 32-bit I2S slots.
    uint32_t usb_left, usb_right;
} audio_frame_t;

/* Producer: USB ISR only. A false result means the ring was full. */
bool audio_ring_push_from_usb_isr(audio_frame_t frame);

/* Consumer and rd_idx writer: DMA IRQ only. */
bool audio_ring_pop_from_dma_irq(audio_frame_t *frame);

uint32_t audio_ring_fill_snapshot(void);
void audio_ring_set_stream_active(bool active);
bool audio_ring_stream_active(void);

/* Requesters may set this flag; only DMA IRQ may consume and clear it. */
void audio_ring_request_flush(void);
bool audio_ring_consume_flush_from_dma_irq(void);
void audio_ring_flush_from_dma_irq(void);

#endif
