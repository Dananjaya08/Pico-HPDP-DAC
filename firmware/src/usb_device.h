#ifndef USB_DEVICE_H_
#define USB_DEVICE_H_

#include <stdbool.h>
#include <stdint.h>

#define USB_UNEXPECTED_SIZE_BIN_COUNT 5u

typedef struct {
    uint64_t rx_bytes_total;
    uint64_t frames_total;
    uint32_t unexpected_pkt_sizes;
    uint32_t overruns;
    int32_t feedback_ppm;
    uint32_t gap_max_us;
    uint32_t gaps_over_2ms;
    uint16_t last_unexpected_size;
    uint32_t unexpected_by_size[USB_UNEXPECTED_SIZE_BIN_COUNT];
} usb_audio_stats_t;

typedef struct {
    uint32_t rx_lines;
    uint32_t tx_bytes;
    uint16_t tx_pending_bytes;
    uint32_t tx_queue_drops;
} usb_cdc_stats_t;

void debug_uart_init(void);
void debug_set_outputs(uint8_t mask);
void debug_uart_poll(void);
uint32_t debug_uart_drops(void);
void usb_device_cdc_task(void);
void usb_device_logf(const char *format, ...);
void usb_device_hid_init(void);
// True while a remote BOOTSEL request owns the control loop.
bool usb_device_hid_task(void);
typedef enum {
    MEDIA_VOLUME_UP, MEDIA_VOLUME_DOWN, MEDIA_NEXT, MEDIA_PREVIOUS
} media_key_t;
bool usb_device_media_key(media_key_t key);
uint8_t usb_device_pcm_bits(void);
void usb_audio_feedback_set_rate(uint32_t sample_rate_hz);
usb_audio_stats_t usb_audio_take_stats(void);
usb_cdc_stats_t usb_device_cdc_stats(void);

#endif
