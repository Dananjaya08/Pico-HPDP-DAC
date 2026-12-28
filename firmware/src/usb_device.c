#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "audio_ring.h"
#include "audio_rates.h"
#include "hardware/sync.h"
#include "hardware/gpio.h"
#include "hardware/uart.h"
#include "i2s_tone.h"
#include "peq.h"
#include "direct.h"
#include "presets.h"
#include "limiter.h"
#include "pico/time.h"
#include "pico/bootrom.h"
#include "remote_boot.h"
#ifdef DAC_AB
#include "ab/app.h"
#endif
#include "system_monitor.h"
#include "tusb.h"
#include "usb_descriptors.h"
#include "usb_device.h"

#define AUDIO_FEEDBACK_TARGET_FRAMES 2048u
#define AUDIO_FEEDBACK_MAX_CORRECTION_PPM 400
#define AUDIO_FEEDBACK_FILTER_SHIFT 4u
#define PEQ_HID_REPORT_BYTES 64u
#define HID_QUEUE_SLOTS 4u

typedef struct {
    uint8_t bytes[PEQ_HID_REPORT_BYTES];
} hid_packet_t;

static hid_packet_t hid_commands[HID_QUEUE_SLOTS];
static hid_packet_t hid_replies[HID_QUEUE_SLOTS];
static volatile uint8_t hid_command_head;
static volatile uint8_t hid_command_tail;
static volatile uint8_t hid_reply_head;
static volatile uint8_t hid_reply_tail;
static uint32_t hid_command_drops;
static uint32_t hid_reply_drops;
static remote_boot_t boot;

static bool hid_queue_push(hid_packet_t *queue, volatile uint8_t *head,
                           volatile uint8_t *tail, const uint8_t *bytes)
{
    const uint8_t current = *head;
    const uint8_t next = (uint8_t)((current + 1u) % HID_QUEUE_SLOTS);
    if (next == *tail) return false;
    memcpy(queue[current].bytes, bytes, PEQ_HID_REPORT_BYTES);
    __dmb();
    *head = next;
    return true;
}

static bool hid_queue_pop(hid_packet_t *queue, volatile uint8_t *head,
                          volatile uint8_t *tail, hid_packet_t *packet)
{
    const uint8_t current = *tail;
    if (current == *head) return false;
    __dmb();
    memcpy(packet->bytes, queue[current].bytes, PEQ_HID_REPORT_BYTES);
    *tail = (uint8_t)((current + 1u) % HID_QUEUE_SLOTS);
    return true;
}

static uint16_t hid_u16_get(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t hid_u32_get(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
        ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void hid_u16_put(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void hid_u32_put(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint8_t audio_rx_packet[CFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_MAX];
static volatile uint8_t audio_stream_alt;
static bool media_release_pending;

uint8_t usb_device_pcm_bits(void)
{
    return audio_ring_stream_active() ? 8u * pcm_sample_bytes(audio_stream_alt) : 0u;
}

bool usb_device_media_key(media_key_t key)
{
    if (media_release_pending || !tud_hid_n_ready(1u)) return false;
    uint16_t usage;
    switch (key) {
    case MEDIA_VOLUME_UP:   usage = HID_USAGE_CONSUMER_VOLUME_INCREMENT; break;
    case MEDIA_VOLUME_DOWN: usage = HID_USAGE_CONSUMER_VOLUME_DECREMENT; break;
    case MEDIA_NEXT:        usage = HID_USAGE_CONSUMER_SCAN_NEXT_TRACK; break;
    case MEDIA_PREVIOUS:    usage = HID_USAGE_CONSUMER_SCAN_PREVIOUS_TRACK; break;
    default: return false;
    }
    media_release_pending = tud_hid_n_report(1u, 0u, &usage, sizeof(usage));
    return media_release_pending;
}
static volatile uint64_t usb_rx_bytes_total;
static volatile uint64_t usb_frames_total;
static volatile uint32_t usb_unexpected_pkt_sizes;
static volatile uint32_t usb_overruns;
static volatile uint32_t usb_gap_max_us;
static volatile uint32_t usb_gaps_over_2ms;
static volatile uint16_t usb_last_unexpected_size;
static volatile uint32_t usb_unexpected_by_size[USB_UNEXPECTED_SIZE_BIN_COUNT];
static volatile uint32_t usb_stream_generation;
static uint32_t usb_last_rx_callback_us;
static bool usb_have_previous_rx_callback;
static uint32_t usb_rx_generation_seen;
static volatile uint32_t feedback_nominal_q16 = 3145728u;
static volatile int32_t feedback_correction_ppm;
static uint32_t feedback_fill_q8;
static bool feedback_fill_initialized;

static void set_audio_stream_alt(uint8_t alt)
{
    audio_stream_alt = alt;
    audio_ring_set_stream_active(alt != PCM_ALT_IDLE);
}

static bool supported_sample_rate(uint32_t sample_rate);

static void record_unexpected_packet_size(uint16_t size)
{
    ++usb_unexpected_pkt_sizes;
    usb_last_unexpected_size = size;

    uint bin;
    if (size < 48u) {
        bin = 0u;
    } else if (size == 48u) {
        bin = 1u;
    } else if (size < 288u) {
        bin = 2u;
    } else if (size == 288u) {
        bin = 3u;
    } else {
        bin = 4u;
    }
    ++usb_unexpected_by_size[bin];
}

static bool supported_sample_rate(uint32_t sample_rate)
{
    return audio_rate_index(sample_rate) < AUDIO_RATE_COUNT;
}

static uint32_t audio_feedback_nominal_q16(uint32_t sample_rate_hz)
{
    return (uint32_t)(((uint64_t)sample_rate_hz << 16) / 1000u);
}

static void reset_audio_feedback_controller(uint32_t sample_rate_hz)
{
    feedback_nominal_q16 = audio_feedback_nominal_q16(sample_rate_hz);
    feedback_correction_ppm = 0;
    feedback_fill_q8 = audio_ring_fill_snapshot() << 8;
    feedback_fill_initialized = true;
    (void)tud_audio_fb_set(feedback_nominal_q16);
}

void usb_audio_feedback_set_rate(uint32_t sample_rate_hz)
{
    if (supported_sample_rate(sample_rate_hz)) {
        reset_audio_feedback_controller(sample_rate_hz);
    }
}

void tud_audio_feedback_params_cb(
    uint8_t func_id,
    uint8_t alt_itf,
    audio_feedback_params_t *feedback_param)
{
    (void)func_id;
    (void)alt_itf;

    const uint32_t sample_rate_hz = i2s_tone_requested_rate_hz();
    feedback_param->method = AUDIO_FEEDBACK_METHOD_FREQUENCY_FIXED;
    feedback_param->sample_freq = sample_rate_hz;
    feedback_param->frequency.mclk_freq = 150000000u;
    reset_audio_feedback_controller(sample_rate_hz);
}

TU_ATTR_FAST_FUNC void tud_audio_feedback_interval_isr(
    uint8_t func_id,
    uint32_t frame_number,
    uint8_t interval_shift)
{
    (void)frame_number;
    (void)interval_shift;
    if (func_id != 0u || audio_stream_alt == PCM_ALT_IDLE) {
        return;
    }

    const uint32_t fill_q8 = audio_ring_fill_snapshot() << 8;
    if (!feedback_fill_initialized) {
        feedback_fill_q8 = fill_q8;
        feedback_fill_initialized = true;
    } else {
        const int32_t fill_delta_q8 =
            (int32_t)fill_q8 - (int32_t)feedback_fill_q8;
        feedback_fill_q8 = (uint32_t)(
            (int32_t)feedback_fill_q8 +
            fill_delta_q8 / (int32_t)(1u << AUDIO_FEEDBACK_FILTER_SHIFT));
    }

    const int32_t fill_error_q8 =
        (int32_t)(AUDIO_FEEDBACK_TARGET_FRAMES << 8) -
        (int32_t)feedback_fill_q8;
    int32_t correction_ppm = fill_error_q8 / 256;
    if (correction_ppm > AUDIO_FEEDBACK_MAX_CORRECTION_PPM) {
        correction_ppm = AUDIO_FEEDBACK_MAX_CORRECTION_PPM;
    } else if (correction_ppm < -AUDIO_FEEDBACK_MAX_CORRECTION_PPM) {
        correction_ppm = -AUDIO_FEEDBACK_MAX_CORRECTION_PPM;
    }
    feedback_correction_ppm = correction_ppm;

    const uint32_t nominal_q16 = feedback_nominal_q16;
    const int32_t correction_q16 = (int32_t)(
        ((int64_t)nominal_q16 * (int64_t)correction_ppm) / 1000000);
    (void)tud_audio_fb_set(
        (uint32_t)((int32_t)nominal_q16 + correction_q16));
}

void tud_control_request_debug_cb(
    uint8_t rhport,
    tusb_control_request_t const *request)
{
    (void)rhport;

    if (TU_U16_HIGH(request->wValue) != AUDIO20_CS_CTRL_SAM_FREQ) {
        return;
    }

    usb_device_logf(
        "USB UAC2 clock EP0 bmRequestType=0x%02x"
        " bRequest=0x%02x wValue=0x%04x wIndex=0x%04x wLength=%u\r\n",
        (unsigned)request->bmRequestType,
        (unsigned)request->bRequest,
        (unsigned)request->wValue,
        (unsigned)request->wIndex,
        (unsigned)request->wLength);
}

static bool audio_clock_get_request(
    uint8_t rhport,
    tusb_control_request_t const *request)
{
    const uint8_t selector = TU_U16_HIGH(request->wValue);

    if (selector == AUDIO20_CS_CTRL_SAM_FREQ) {
        if (request->bRequest == AUDIO20_CS_REQ_CUR) {
            const uint32_t requested_rate_hz =
                i2s_tone_requested_rate_hz();
            audio20_control_cur_4_t current = {
                .bCur = (int32_t)tu_htole32(requested_rate_hz),
            };
            const bool queued = tud_audio_buffer_and_schedule_control_xfer(
                rhport, request, &current, sizeof(current));
            usb_device_logf(
                "USB rate GET_CUR requested=%" PRIu32 " response=%s\r\n",
                requested_rate_hz,
                queued ? "queued" : "failed");
            return queued;
        }

        if (request->bRequest == AUDIO20_CS_REQ_RANGE) {
            audio20_control_range_4_n_t(AUDIO_RATE_COUNT) range = {
                .wNumSubRanges = tu_htole16(AUDIO_RATE_COUNT),
            };
            _Static_assert(sizeof range <= CFG_TUD_AUDIO_CTRL_BUF_SZ, "Clock RANGE exceeds EP0 buffer");
            for (unsigned i = 0; i < AUDIO_RATE_COUNT; ++i) {
                range.subrange[i].bMin = (int32_t)tu_htole32(audio_rates[i]);
                range.subrange[i].bMax = range.subrange[i].bMin;
            }

            const bool queued = tud_audio_buffer_and_schedule_control_xfer(
                rhport, request, &range, sizeof(range));
            usb_device_logf(
                "USB rate GET_RANGE values=44100,48000,88200,96000 response=%s\r\n",
                queued ? "queued" : "failed");
            return queued;
        }
    }

    if (selector == AUDIO20_CS_CTRL_CLK_VALID &&
        request->bRequest == AUDIO20_CS_REQ_CUR) {
        audio20_control_cur_1_t valid = {.bCur = 1};
        const bool queued = tud_audio_buffer_and_schedule_control_xfer(
            rhport, request, &valid, sizeof(valid));
        usb_device_logf("USB rate GET_VALID value=1 response=%s\r\n", queued ? "queued" : "failed");
        return queued;
    }

    usb_device_logf(
        "USB rate GET rejected selector=%u request=%u\r\n",
        (unsigned)selector,
        (unsigned)request->bRequest);
    return false;
}

static bool audio_clock_set_request(
    uint8_t rhport,
    tusb_control_request_t const *request,
    uint8_t const *buffer)
{
    (void)rhport;

    const uint8_t selector = TU_U16_HIGH(request->wValue);
    if (selector != AUDIO20_CS_CTRL_SAM_FREQ ||
        request->bRequest != AUDIO20_CS_REQ_CUR ||
        request->wLength != sizeof(audio20_control_cur_4_t)) {
        usb_device_logf(
            "USB rate SET data_rate=unavailable result=rejected"
            " selector=%u request=%u length=%u\r\n",
            (unsigned)selector,
            (unsigned)request->bRequest,
            (unsigned)request->wLength);
        return false;
    }

    const audio20_control_cur_4_t *current =
        (audio20_control_cur_4_t const *)buffer;
    const uint32_t requested =
        tu_le32toh((uint32_t)current->bCur);
    usb_device_logf("USB rate SET requested=%" PRIu32 "\r\n", requested);

    if (!supported_sample_rate(requested) ||
        !i2s_tone_request_sample_rate(requested)) {
        usb_device_logf("USB rate SET rejected=%" PRIu32 "\r\n", requested);
        return false;
    }

    usb_device_logf("USB rate SET accepted=%" PRIu32 "\r\n", requested);
    usb_audio_feedback_set_rate(requested);
    return true;
}

bool tud_audio_get_req_entity_cb(
    uint8_t rhport,
    tusb_control_request_t const *request)
{
    const uint8_t entity = TU_U16_HIGH(request->wIndex);
    if (entity == UAC2_ENTITY_CLOCK) {
        return audio_clock_get_request(rhport, request);
    }

    usb_device_logf(
        "USB audio GET unsupported entity=%u selector=%u\r\n",
        (unsigned)entity,
        (unsigned)TU_U16_HIGH(request->wValue));
    return false;
}

bool tud_audio_set_req_entity_cb(
    uint8_t rhport,
    tusb_control_request_t const *request,
    uint8_t *buffer)
{
    const uint8_t entity = TU_U16_HIGH(request->wIndex);
    if (entity == UAC2_ENTITY_CLOCK) {
        return audio_clock_set_request(rhport, request, buffer);
    }

    const uint8_t selector = TU_U16_HIGH(request->wValue);
    if (selector == AUDIO20_CS_CTRL_SAM_FREQ &&
        request->bRequest == AUDIO20_CS_REQ_CUR &&
        request->wLength == sizeof(audio20_control_cur_4_t)) {
        const audio20_control_cur_4_t *current =
            (audio20_control_cur_4_t const *)buffer;
        const uint32_t requested =
            tu_le32toh((uint32_t)current->bCur);
        usb_device_logf(
            "USB rate SET data_rate=%" PRIu32
            " result=rejected reason=entity_%u\r\n",
            requested,
            (unsigned)entity);
        return false;
    }

    usb_device_logf(
        "USB audio SET unsupported entity=%u selector=%u result=rejected\r\n",
        (unsigned)entity,
        (unsigned)selector);
    return false;
}

bool tud_audio_rx_done_isr(
    uint8_t rhport,
    uint16_t n_bytes_received,
    uint8_t func_id,
    uint8_t ep_out,
    uint8_t cur_alt_setting)
{
    (void)rhport;
    (void)ep_out;

    const uint32_t stream_generation = usb_stream_generation;
    if (stream_generation != usb_rx_generation_seen) {
        usb_rx_generation_seen = stream_generation;
        usb_have_previous_rx_callback = false;
    }

    const uint32_t callback_time_us = time_us_32();
    if (usb_have_previous_rx_callback) {
        const uint32_t gap_us = callback_time_us - usb_last_rx_callback_us;
        if (gap_us > usb_gap_max_us) {
            usb_gap_max_us = gap_us;
        }
        if (gap_us > 2000u) {
            ++usb_gaps_over_2ms;
        }
    }
    usb_last_rx_callback_us = callback_time_us;
    usb_have_previous_rx_callback = true;

    if (func_id >= CFG_TUD_AUDIO) {
        ++usb_unexpected_pkt_sizes;
        return true;
    }

    usb_rx_bytes_total += n_bytes_received;
    const uint8_t bytes = pcm_sample_bytes(cur_alt_setting);
    if (cur_alt_setting != audio_stream_alt || !pcm_packet_valid(bytes, n_bytes_received) ||
        n_bytes_received > sizeof(audio_rx_packet)) {
        record_unexpected_packet_size(n_bytes_received);
        (void)tud_audio_n_clear_ep_out_ff(func_id);
        return true;
    }
    if (tud_audio_n_read(func_id, audio_rx_packet, n_bytes_received) != n_bytes_received) {
        record_unexpected_packet_size(n_bytes_received);
        (void)tud_audio_n_clear_ep_out_ff(func_id);
        return true;
    }

    bool packet_overran_ring = false;
    for (uint16_t offset = 0; offset < n_bytes_received; offset += 2u * bytes) {
        const audio_frame_t frame = pcm_decode_frame(&audio_rx_packet[offset], bytes);
        ++usb_frames_total;
        if (!audio_ring_push_from_usb_isr(frame)) {
            packet_overran_ring = true;
        }
    }

    if (packet_overran_ring) {
        ++usb_overruns;
    }
    return true;
}

bool tud_audio_set_itf_cb(
    uint8_t rhport,
    tusb_control_request_t const *request)
{
    (void)rhport;

    const uint8_t interface_number = (uint8_t)tu_le16toh(request->wIndex);
    const uint8_t alternate_setting = (uint8_t)tu_le16toh(request->wValue);
    usb_device_logf(
        "USB set_interface itf=%u alt=%u pcm_bits=%u\r\n",
        (unsigned)interface_number,
        (unsigned)alternate_setting,
        (unsigned)(8u * pcm_sample_bytes(alternate_setting)));

    if (interface_number != ITF_NUM_AUDIO_STREAMING ||
        (alternate_setting != PCM_ALT_IDLE && !pcm_sample_bytes(alternate_setting))) {
        return false;
    }

    if (alternate_setting == 0u) {
        ++usb_stream_generation;
        set_audio_stream_alt(PCM_ALT_IDLE);
        audio_ring_request_flush();
    } else {
        ++usb_stream_generation;
        audio_ring_request_flush();
        set_audio_stream_alt(alternate_setting);
        usb_audio_feedback_set_rate(i2s_tone_requested_rate_hz());
    }
    return true;
}

bool tud_audio_set_itf_close_ep_cb(
    uint8_t rhport,
    tusb_control_request_t const *request)
{
    (void)rhport;

    const uint8_t interface_number = (uint8_t)tu_le16toh(request->wIndex);
    if (interface_number == ITF_NUM_AUDIO_STREAMING) {
        set_audio_stream_alt(PCM_ALT_IDLE);
        audio_ring_request_flush();
    }
    return true;
}

void tud_mount_cb(void)
{
    boot_cancel_pending(&boot);
    hid_command_tail = hid_command_head;
    hid_reply_tail = hid_reply_head;
    set_audio_stream_alt(PCM_ALT_IDLE);
    audio_ring_request_flush();
    reset_audio_feedback_controller(i2s_tone_requested_rate_hz());
    media_release_pending = false;
    usb_device_logf("USB mount\r\n");
}

void tud_umount_cb(void)
{
    boot_cancel_pending(&boot);
    hid_command_tail = hid_command_head;
    hid_reply_tail = hid_reply_head;
    ++usb_stream_generation;
    set_audio_stream_alt(PCM_ALT_IDLE);
    audio_ring_request_flush();
    usb_device_logf("USB unmount\r\n");
}

void tud_suspend_cb(bool remote_wakeup_en)
{
    boot_cancel_pending(&boot);
    hid_command_tail = hid_command_head;
    hid_reply_tail = hid_reply_head;
    ++usb_stream_generation;
    // Suspend pauses transfers. TinyUSB retains ep_out_alt, and the host
    // may resume sending without selecting the interface again.
    audio_ring_set_stream_active(false);
    audio_ring_request_flush();
    usb_device_logf("USB suspend remote_wakeup=%u\r\n", remote_wakeup_en ? 1u : 0u);
}

void tud_resume_cb(void)
{
    // Unmount, interface close and SET_INTERFACE still update the selected
    // format. Never restore an old format over a newer host selection.
    const uint8_t alt = audio_stream_alt;
    if (alt != PCM_ALT_IDLE) {
        usb_audio_feedback_set_rate(i2s_tone_requested_rate_hz());
    }
    audio_ring_set_stream_active(alt != PCM_ALT_IDLE);
    usb_device_logf("USB resume\r\n");
}

usb_audio_stats_t usb_audio_take_stats(void)
{
    const uint32_t interrupt_state = save_and_disable_interrupts();
    usb_audio_stats_t stats = {
        .rx_bytes_total = usb_rx_bytes_total,
        .frames_total = usb_frames_total,
        .unexpected_pkt_sizes = usb_unexpected_pkt_sizes,
        .overruns = usb_overruns,
        .feedback_ppm = feedback_correction_ppm,
        .gap_max_us = usb_gap_max_us,
        .gaps_over_2ms = usb_gaps_over_2ms,
        .last_unexpected_size = usb_last_unexpected_size,
    };
    for (uint bin = 0; bin < USB_UNEXPECTED_SIZE_BIN_COUNT; ++bin) {
        stats.unexpected_by_size[bin] = usb_unexpected_by_size[bin];
        usb_unexpected_by_size[bin] = 0u;
    }
    usb_gap_max_us = 0u;
    usb_gaps_over_2ms = 0u;
    restore_interrupts(interrupt_state);
    return stats;
}

static char cdc_command_line[192];
static uint16_t cdc_command_length;
static bool cdc_discard_line;
// Separate from CDC so a phone that never opens the COM port cannot stop TX.
// Core 0 only. Never wait for FIFO space or use a UART interrupt.
static uint8_t uart_queue[4096];
static volatile unsigned uart_head, uart_tail;
static volatile uint32_t uart_drops;

void debug_uart_init(void)
{
    uart_init(uart0, 115200);
    uart_set_format(uart0, 8, 1, UART_PARITY_NONE);
    uart_set_hw_flow(uart0, false, false);
    gpio_set_function(0, GPIO_FUNC_UART);
}

static void debug_uart_enqueue(const char *data, size_t len)
{
    const uint32_t irq = save_and_disable_interrupts();
    const unsigned mask = sizeof uart_queue - 1u;
    unsigned head = uart_head;
    if (len > ((uart_tail - head - 1u) & mask)) {
        ++uart_drops;
    } else {
        for (size_t i = 0; i < len; ++i) {
            uart_queue[head] = (uint8_t)data[i];
            head = (head + 1u) & mask;
        }
        uart_head = head;
    }
    restore_interrupts(irq);
}

void debug_uart_poll(void)
{
    for (unsigned i = 0; i < 32 && uart_tail != uart_head && uart_is_writable(uart0); ++i) {
        uart_get_hw(uart0)->dr = uart_queue[uart_tail];
        uart_tail = (uart_tail + 1u) & (sizeof uart_queue - 1u);
    }
}

uint32_t debug_uart_drops(void) { return uart_drops; }

#define CDC_TX_QUEUE_SIZE 2048u
#define CDC_INSTANCE 0u
static char cdc_tx_queue[CDC_TX_QUEUE_SIZE];
static uint16_t cdc_tx_head;
static uint16_t cdc_tx_tail;
static uint16_t cdc_tx_used;
static uint32_t cdc_rx_lines;
static uint32_t cdc_tx_bytes;
static uint32_t cdc_tx_queue_drops;

// Core 0 owns both queues. Discard pending diagnostics when a sink is disabled.
static uint8_t log_outputs;

void debug_set_outputs(uint8_t mask)
{
    if (mask == log_outputs) return;
    const uint32_t irq = save_and_disable_interrupts();
    log_outputs = mask;
    if (!(mask & LOG_USB)) cdc_tx_head = cdc_tx_tail = cdc_tx_used = 0;
    if (!(mask & LOG_UART)) uart_tail = uart_head;
    restore_interrupts(irq);
}

static bool cdc_queue_bytes(const char *data, size_t length)
{
    if (length > CDC_TX_QUEUE_SIZE - cdc_tx_used) {
        ++cdc_tx_queue_drops;
        return false;
    }
    for (size_t i = 0u; i < length; ++i) {
        cdc_tx_queue[cdc_tx_head] = data[i];
        cdc_tx_head = (uint16_t)((cdc_tx_head + 1u) % CDC_TX_QUEUE_SIZE);
    }
    cdc_tx_used = (uint16_t)(cdc_tx_used + length);
    return true;
}

static bool cdc_queue_line(const char *line)
{
    const size_t length = strlen(line);
    if (length + 2u > CDC_TX_QUEUE_SIZE - cdc_tx_used) {
        ++cdc_tx_queue_drops;
        return false;
    }
    (void)cdc_queue_bytes(line, length);
    return cdc_queue_bytes("\r\n", 2u);
}

void usb_device_logf(const char *format, ...)
{
    if (!log_outputs) return;
    char message[512];
    va_list args;
    va_start(args, format);
    const int length = vsnprintf(message, sizeof(message), format, args);
    va_end(args);

    if (length <= 0) return;

    size_t bytes = (size_t)length;
    if (bytes >= sizeof(message)) bytes = sizeof(message) - 1u;
    if (log_outputs & LOG_UART) debug_uart_enqueue(message, bytes);
    if (log_outputs & LOG_USB) (void)cdc_queue_bytes(message, bytes);
}

void usb_device_cdc_task(void)
{
    if (cdc_tx_used == 0u || !tud_cdc_n_connected(CDC_INSTANCE)) {
        return;
    }

    uint32_t available = tud_cdc_n_write_available(CDC_INSTANCE);
    if (available > 64u) available = 64u;
    const uint32_t contiguous = CDC_TX_QUEUE_SIZE - cdc_tx_tail;
    if (available > contiguous) available = contiguous;
    if (available > cdc_tx_used) available = cdc_tx_used;
    if (available == 0u) return;

    const uint32_t written = tud_cdc_n_write(
        CDC_INSTANCE, &cdc_tx_queue[cdc_tx_tail], available);
    cdc_tx_tail = (uint16_t)((cdc_tx_tail + written) % CDC_TX_QUEUE_SIZE);
    cdc_tx_used = (uint16_t)(cdc_tx_used - written);
    cdc_tx_bytes += written;
    if (written > 0u) tud_cdc_n_write_flush(CDC_INSTANCE);
}

usb_cdc_stats_t usb_device_cdc_stats(void)
{
    const usb_cdc_stats_t stats = {
        .rx_lines = cdc_rx_lines,
        .tx_bytes = cdc_tx_bytes,
        .tx_pending_bytes = cdc_tx_used,
        .tx_queue_drops = cdc_tx_queue_drops,
    };
    return stats;
}

static void cdc_reply_error(const char *message)
{
    char response[128];
    (void)snprintf(response, sizeof(response),
                   "{\"ok\":false,\"error\":\"%s\"}", message);
    (void)cdc_queue_line(response);
}

static void cdc_handle_command(const char *line)
{
    (void)line;
    cdc_reply_error("PEQ control uses HID");
}

void tud_cdc_rx_cb(uint8_t interface_number)
{
    uint8_t buffer[64];
    while (tud_cdc_n_available(interface_number) > 0u) {
        const uint32_t count = tud_cdc_n_read(interface_number, buffer, sizeof(buffer));
        for (uint32_t i = 0u; i < count; ++i) {
            const char ch = (char)buffer[i];
            if (ch == '\n') {
                if (!cdc_discard_line && cdc_command_length > 0u) {
                    cdc_command_line[cdc_command_length] = '\0';
                    ++cdc_rx_lines;
                    usb_device_logf("cdc_rx_line=%" PRIu32 " bytes=%u\r\n",
                           cdc_rx_lines, (unsigned)cdc_command_length);
                    cdc_handle_command(cdc_command_line);
                }
                cdc_command_length = 0u;
                cdc_discard_line = false;
            } else if (ch != '\r') {
                if (cdc_command_length + 1u < sizeof(cdc_command_line)) {
                    cdc_command_line[cdc_command_length++] = ch;
                } else {
                    cdc_command_length = 0u;
                    cdc_discard_line = true;
                }
            }
        }
        if (count == 0u) break;
    }
}

void usb_device_hid_init(void)
{
    hid_command_head = 0u;
    hid_command_tail = 0u;
    hid_reply_head = 0u;
    hid_reply_tail = 0u;
    hid_command_drops = 0u;
    hid_reply_drops = 0u;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id,
                           hid_report_type_t report_type,
                           uint8_t const *buffer, uint16_t bufsize)
{
    if (instance != 0u || report_id != 0u ||
        report_type != HID_REPORT_TYPE_OUTPUT || bufsize != PEQ_HID_REPORT_BYTES) {
        ++hid_command_drops;
        return;
    }

    if (!hid_queue_push(hid_commands, &hid_command_head,
                        &hid_command_tail, buffer)) {
        ++hid_command_drops;
    }
}

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id,
                               hid_report_type_t report_type,
                               uint8_t *buffer, uint16_t reqlen)
{
    if (instance == 1u && report_id == 0u && buffer &&
        report_type == HID_REPORT_TYPE_INPUT && reqlen >= 2u) {
        hid_u16_put(buffer, 0u);
        return 2u;
    }
    if (instance != 0u || report_id != 0u || buffer == NULL ||
        report_type != HID_REPORT_TYPE_INPUT || reqlen < PEQ_HID_REPORT_BYTES) {
        return 0u;
    }
    memset(buffer, 0, PEQ_HID_REPORT_BYTES);
    buffer[0] = 1u;
    return PEQ_HID_REPORT_BYTES;
}

static void hid_process_command(const hid_packet_t *command, hid_packet_t *reply)
{
    const uint8_t *const in = command->bytes;
    uint8_t *const out = reply->bytes;
    memset(out, 0, PEQ_HID_REPORT_BYTES);
    out[0] = 1u;
    out[1] = (uint8_t)(in[1] | 0x80u);
    out[2] = in[2];
    out[3] = 1u;
    if (in[0] != 1u) return;

    switch (in[1]) {
    case 0x01u: /* GET_INFO */
        out[3] = 0u;
        out[4] = peq_get_enabled() ? 1u : 0u;
        hid_u32_put(&out[5], peq_get_sample_rate());
        out[9] = 1u; /* Preamp supported */
        hid_u16_put(&out[10], (uint16_t)peq_get_preamp());
        out[12] = 1u; /* Stereo width supported */
        out[13] = peq_get_width();
        out[14] = 30u; /* Maximum supported crossfeed percentage */
        out[15] = peq_get_crossfeed();
        out[16] = 12u; /* Bass boost in half-dB steps */
        out[17] = peq_get_bass_steps();
        out[18] = 1u; /* Stereo limiter and meter supported */
        out[19] = limiter_get_enabled();
        out[20] = 1u; /* Channel balance supported */
        out[21] = peq_get_balance();
        out[22] = PRESET_COUNT;
        out[23] = 1u; // Direct Mode supported
        out[24] = direct_status();
        out[25] = 1u; // Input swap supported
        out[26] = peq_get_swap();
        out[34] = 1u; // Diagnostic routing supported.
        out[35] = log_outputs;
        out[27] = 1u; // Remote BOOTSEL v1
#ifdef DAC_AB
        if (watchdog_hw->scratch[0]-AB_NORMAL<2u) {
            out[28] = 1u;
            out[29] = watchdog_hw->scratch[0]-AB_NORMAL;
            hid_u32_put(&out[30],watchdog_hw->scratch[2]);
        }
#endif
        return;
    case 0x02u: { /* GET_BAND */
        peq_band_t band;
        if (!peq_get_band(in[3], &band)) return;
        out[3] = 0u;
        out[4] = in[3];
        hid_u32_put(&out[5], (uint32_t)(band.frequency_hz + 0.5f));
        hid_u16_put(&out[9], (uint16_t)(int16_t)(band.gain_db * 100.0f + (band.gain_db < 0 ? -0.5f : 0.5f)));
        hid_u16_put(&out[11], (uint16_t)(band.q * 1000.0f + 0.5f));
        out[13] = band.enabled ? 1u : 0u;
        out[14] = (uint8_t)band.type;
        // Preserve fractional centers in preset exports, e.g. 31.25 Hz.
        hid_u32_put(&out[15], (uint32_t)(band.frequency_hz * 100.0f + 0.5f));
        return;
    }
    case 0x03u: { /* SET_BAND */
        const uint8_t index = in[3];
        const float frequency = in[14] == 1u ? (float)hid_u32_get(&in[15]) / 100.0f
                                             : (float)hid_u32_get(&in[4]);
        const float gain = (float)(int16_t)hid_u16_get(&in[8]) / 100.0f;
        const float q = (float)hid_u16_get(&in[10]) / 1000.0f;
        if (in[12] > 1u || in[13] > (uint8_t)PEQ_FILTER_ALL_PASS) return;
        const peq_band_t band = {
            .type = (peq_filter_type_t)in[13],
            .frequency_hz = frequency,
            .gain_db = gain,
            .q = q,
            .enabled = in[12] != 0u,
        };
        if (!peq_set_band(index, &band)) return;
        out[3] = 0u;
        return;
    }
    case 0x04u: /* SET_ENABLED */
        if (in[3] > 1u) return;
        peq_set_enabled(in[3] != 0u);
        out[3] = 0u;
        return;
    case 0x05u: { /* GET_STATUS */
        const system_monitor_status_t stats = system_monitor_get_status();
        out[3] = 0u;
        out[4] = stats.core0_load_percent;
        out[5] = stats.core1_load_percent;
        hid_u16_put(&out[6], (uint16_t)stats.temperature_centi_c);
        hid_u32_put(&out[8], i2s_tone_sample_rate_hz());
        hid_u16_put(&out[12], (uint16_t)peq_get_preamp());
        out[14] = usb_device_pcm_bits();
        out[15] = 1u; /* Active bit depth available, zero when idle */
        out[16] = peq_get_balance();
        out[17] = presets_active();
        out[18] = presets_flags();
        out[19] = presets_revision();
        out[20] = direct_status();
        out[21] = 1u; // Timing extension, latest completed report interval
        hid_u32_put(&out[22], stats.irq_peak_us);
        hid_u32_put(&out[26], stats.irq_sum_us);
        hid_u32_put(&out[30], stats.irq_count);
        hid_u32_put(&out[34], peq_clip_count());
        hid_u32_put(&out[38], peq_config_swaps());
        out[42] = peq_get_swap();
        return;
    }
    case 0x10u: /* GET_PRESET */
        if (in[3] >= PRESET_COUNT) return;
        out[3] = 0;
        out[4] = presets_active();
        out[5] = presets_flags();
        out[6] = presets_revision();
        out[7] = FACTORY_COUNT;
        memcpy(out+8, presets_name(in[3]), strlen(presets_name(in[3])));
        return;
    case PRESET_LOAD:
    case PRESET_SAVE:
    case PRESET_RENAME:
    case PRESET_DELETE:
        if (presets_action(in[1], in[3], (const char *)&in[4])) out[3] = 0;
        return;
    case 0x0eu: /* SET_SWAP */
        if (in[3] > 1u) return;
        peq_set_swap(in[3] != 0);
        out[3] = 0;
        out[4] = peq_get_swap();
        return;
    case 0x0du: /* SET_DIRECT, volatile and independent of presets */
        if (in[3] > 1u) return;
        direct_request(in[3] != 0);
        out[3] = 0;
        out[4] = direct_status();
        return;
    case 0x0cu: /* SET_BALANCE */
        if (peq_set_balance(in[3])) out[3] = 0u;
        return;
    case 0x0au: /* SET_LIMITER */
        if (in[3] > 1u) return;
        limiter_set_enabled(in[3] != 0u);
        out[3] = 0u;
        return;
    case 0x0bu: /* GET_LIMITER */
        out[3] = 0u;
        out[4] = limiter_get_enabled();
        hid_u16_put(&out[5], limiter_take_reduction_cdb());
        out[7] = 1u; // PCM clamp counter supported
        hid_u32_put(&out[8], peq_clip_count());
        out[12] = (uint8_t)direct_status();
        return;
    case 0x09u: /* SET_BASS */
        if (peq_set_bass_steps(in[3])) out[3] = 0u;
        return;
    case 0x08u: /* SET_CROSSFEED */
        if (peq_set_crossfeed(in[3])) out[3] = 0u;
        return;
    case 0x07u: /* SET_WIDTH */
        if (peq_set_width(in[3])) out[3] = 0u;
        return;
    case 0x06u: /* SET_PREAMP */
        if (peq_set_preamp((int16_t)hid_u16_get(&in[3]))) out[3] = 0u;
        return;
    default:
        return;
    }
}

void tud_hid_report_complete_cb(uint8_t instance, const uint8_t *report, uint16_t len)
{
    if (!instance && boot.phase == BOOT_WAIT_ACK)
        boot_ack(&boot, report, len, time_us_32());
}

// While the host collects the acknowledgement, prevent new UI or preset
// changes. TinyUSB callbacks and this task both run on Core 0.
bool usb_device_hid_task(void)
{
    if (boot.phase != BOOT_IDLE) {
        const uint32_t now = time_us_32();
        boot_expire(&boot, now);
        if (boot.phase == BOOT_CONFIRMED) {
            i2s_request_boot_silence();
            boot.phase = BOOT_DRAIN;
            boot.since = now;
        }
        if (boot.phase == BOOT_DRAIN && now - boot.since >= BOOT_DRAIN_US) {
#ifdef DAC_AB
            if (boot.mask==2) ab_reset(AB_ENTER);
#endif
            reset_usb_boot(0, boot.mask);
        }
        return boot.phase != BOOT_IDLE;
    }
    // Always release a media key, even if the UI changes screens.
    if (media_release_pending && tud_hid_n_ready(1u)) {
        const uint16_t release = 0u;
        if (tud_hid_n_report(1u, 0u, &release, sizeof(release))) {
            media_release_pending = false;
        }
    }
    hid_packet_t command;
    hid_packet_t reply;
    if (hid_queue_pop(hid_commands, &hid_command_head,
                      &hid_command_tail, &command)) {
        hid_process_command(&command, &reply);
        if (boot_request_valid(command.bytes)) {
            // Never queue a successful boot response behind another transfer.
            // A rejected or failed submission cannot arm the reboot.
            if (hid_reply_head == hid_reply_tail && tud_hid_n_ready(0u) &&
                !(presets_flags() & PRESET_PENDING)) {
                reply.bytes[3] = 0;
                reply.bytes[4] = command.bytes[3];
                if (!tud_hid_n_report(0u, 0u, reply.bytes, PEQ_HID_REPORT_BYTES))
                    return false;
                boot = (remote_boot_t){BOOT_WAIT_ACK, command.bytes[2],
                                       command.bytes[3], time_us_32()};
                return true;
            }
            reply.bytes[3] = 2; // Busy
        }
        if (!hid_queue_push(hid_replies, &hid_reply_head,
                            &hid_reply_tail, reply.bytes)) {
            ++hid_reply_drops;
        }
    }
    if (tud_hid_n_ready(0u) &&
        hid_queue_pop(hid_replies, &hid_reply_head,
                      &hid_reply_tail, &reply)) {
        (void)tud_hid_n_report(0u, 0u, reply.bytes, PEQ_HID_REPORT_BYTES);
    }
    return false;
}
