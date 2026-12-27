#include "i2s_tone.h"
#include <stdatomic.h>

#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/irq.h"
#include "hardware/pio.h"
#include "hardware/regs/pio.h"
#include "hardware/sync.h"
#include "hardware/structs/pio.h"
#include "audio_ring.h"
#include "i2s_audio.h"
#include "peq.h"
#include "direct.h"
#include "presets.h"
#include "limiter.h"
#include "system_monitor.h"
#include "i2s_tone.pio.h"
#include "i2s_tone_config.h"
#include "audio_rates.h"
#include "i2s_tone_samples.h"
#include "pico/stdlib.h"

#define I2S_BCK_GPIO 2u
#define I2S_LRCK_GPIO 3u
#define I2S_DIN_GPIO 4u
// Keep the last two publications immutable across a late reload.
#define DMA_BUFFER_COUNT 3u
#define I2S_TONE_START_SILENCE_US 200000u
#define I2S_DMA_IRQ_PRIORITY 0x40u
#define AUDIO_RING_PREFILL_FRAMES 1536u

typedef enum {
    RATE_CHANGE_IDLE,
    RATE_CHANGE_FADE_OUT,
    RATE_CHANGE_APPLY,
} rate_change_phase_t;

static uint32_t silence_buffer[I2S_TONE_WORDS_PER_DMA_BUFFER];
static uint32_t dma_buffers[DMA_BUFFER_COUNT][I2S_TONE_WORDS_PER_DMA_BUFFER];
static PIO const i2s_pio = pio0;
static uint i2s_sm;
static uint pio_program_offset;
static uint data_channel, reload_channel;
static const uint32_t *volatile next_source;
static unsigned next_buffer;
static volatile uint32_t dma_late;
static uint32_t stream_started_at_us;
static volatile bool tone_active;
static volatile bool tone_test_disabled;
static volatile uint32_t audio_rate_hz = I2S_TONE_DEFAULT_SAMPLE_RATE_HZ;
static volatile uint32_t requested_audio_rate_hz =
    I2S_TONE_DEFAULT_SAMPLE_RATE_HZ;
static i2s_audio_fade_t stream_fade;
static volatile i2s_tone_state_t stream_state;
static volatile uint32_t dma_blocks;
static volatile uint32_t max_irq_duration_us;
static volatile uint32_t underruns;
static volatile uint32_t ring_fill_min = UINT32_MAX;
static volatile uint32_t ring_fill_max;
static rate_change_phase_t rate_change_phase;
static i2s_clock_t divider_clock;
static uint32_t i2s_div_q8 = I2S_TONE_DIV_Q8_48000;
static uint32_t dither_high_blocks;
static uint32_t txstall_events;
static bool initialized;

static bool supported_sample_rate(uint32_t rate_hz)
{
    return audio_rate_index(rate_hz) < AUDIO_RATE_COUNT;
}

bool i2s_tone_request_sample_rate(uint32_t rate_hz)
{
    if (!supported_sample_rate(rate_hz)) {
        return false;
    }

    __dmb();
    requested_audio_rate_hz = rate_hz;
    __dmb();
    return true;
}

uint32_t i2s_tone_sample_rate_hz(void)
{
    return audio_rate_hz;
}

uint32_t i2s_tone_requested_rate_hz(void)
{
    __dmb();
    const uint32_t rate_hz = requested_audio_rate_hz;
    __dmb();
    return rate_hz;
}

static void set_i2s_divider_q8(uint32_t divider)
{
    pio_sm_set_clkdiv_int_frac8(
        i2s_pio, i2s_sm, divider >> 8, (uint8_t)divider);
    i2s_div_q8 = divider;
}

static void advance_i2s_divider(void)
{
    if (divider_clock.remainder) {
        const uint32_t divider = i2s_clock_next(&divider_clock);
        if (divider > divider_clock.base) ++dither_high_blocks;
        set_i2s_divider_q8(divider);
    }
}

static void apply_audio_rate_from_dma_irq(uint32_t rate_hz)
{
    divider_clock = i2s_clock_init(rate_hz);
    set_i2s_divider_q8(i2s_clock_next(&divider_clock));
    audio_rate_hz = rate_hz;
    peq_set_sample_rate(rate_hz);
}

static void fill_rate_change_fade_out(
    uint32_t channel_index,
    bool audio_stream_active)
{
    uint32_t *const buffer = dma_buffers[channel_index];
    for (uint word = 0; word < I2S_TONE_WORDS_PER_DMA_BUFFER; ++word) {
        buffer[word] = 0u;
    }

    if (audio_stream_active && stream_state == I2S_TONE_STATE_RUN) {
        uint32_t frames = audio_ring_fill_snapshot();
        if (frames > I2S_TONE_FRAMES_PER_DMA_BUFFER) {
            frames = I2S_TONE_FRAMES_PER_DMA_BUFFER;
        }

        const uint32_t initial_level = stream_fade.level_q15;
        for (uint32_t frame_index = 0; frame_index < frames; ++frame_index) {
            audio_frame_t frame;
            if (!audio_ring_pop_from_dma_irq(&frame)) {
                break;
            }

            const uint32_t fade_level =
                (initial_level * (frames - frame_index - 1u)) / frames;
            pack_stream_frame(&frame, fade_level,
                              &buffer[frame_index * I2S_TONE_WORDS_PER_FRAME]);
        }
    } else if (!audio_stream_active && !tone_test_disabled && tone_active) {
        i2s_tone_fill_dma_buffer(buffer);
        for (uint32_t frame_index = 0;
             frame_index < I2S_TONE_FRAMES_PER_DMA_BUFFER;
             ++frame_index) {
            const uint32_t fade_level =
                (I2S_AUDIO_FADE_MAX_Q15 *
                 (I2S_TONE_FRAMES_PER_DMA_BUFFER - frame_index - 1u)) /
                I2S_TONE_FRAMES_PER_DMA_BUFFER;
            const int32_t right =
                (int32_t)buffer[frame_index * I2S_TONE_WORDS_PER_FRAME] >> 8;
            const int32_t left =
                (int32_t)buffer[
                    frame_index * I2S_TONE_WORDS_PER_FRAME + 1u] >> 8;
            i2s_pack_frame(
                i2s_audio_scale_sample(left, fade_level),
                i2s_audio_scale_sample(right, fade_level),
                &buffer[frame_index * I2S_TONE_WORDS_PER_FRAME]);
        }
    }

    i2s_audio_fade_reset(&stream_fade);
}

static atomic_bool boot_silence;

void i2s_request_boot_silence(void)
{
    atomic_store_explicit(&boot_silence, true, memory_order_relaxed);
}

static void dma_irq_handler(void)
{
    const uint32_t started_at_us = time_us_32();
    if (!dma_channel_get_irq0_status(reload_channel)) return;
    dma_irqn_acknowledge_channel(0, reload_channel);
    // Hardware takes one aligned pointer per block. While rendering, the
    // next trigger always has a valid, full-length silent block available.
    next_source = silence_buffer;
    __dmb();
    const unsigned channel_index = next_buffer;
    next_buffer = (next_buffer + 1u) % DMA_BUFFER_COUNT;
    ++dma_blocks;

    if (audio_ring_consume_flush_from_dma_irq()) {
        stream_state = I2S_TONE_STATE_PREFILL;
        i2s_audio_fade_reset(&stream_fade);
    }
    direct_begin_block(&stream_fade, audio_rate_hz);
    const bool audio_stream_active = audio_ring_stream_active();
    if (audio_stream_active) {
        tone_test_disabled = true;
        tone_active = false;
    }

    const uint32_t *source = silence_buffer;
    __dmb();
    if (rate_change_phase == RATE_CHANGE_IDLE &&
        requested_audio_rate_hz != audio_rate_hz) {
        rate_change_phase = RATE_CHANGE_FADE_OUT;
    }

    bool rate_changed = false;
    if (atomic_load_explicit(&boot_silence, memory_order_relaxed)) {
        static bool faded;
        if (!faded) {
            source = dma_buffers[channel_index];
            fill_rate_change_fade_out(channel_index, audio_stream_active);
            tone_active = false;
            tone_test_disabled = true;
            faded = true;
        }
    } else if (rate_change_phase == RATE_CHANGE_FADE_OUT) {
        source = dma_buffers[channel_index];
        fill_rate_change_fade_out(channel_index, audio_stream_active);
        rate_change_phase = RATE_CHANGE_APPLY;
    } else if (rate_change_phase == RATE_CHANGE_APPLY) {
        source = dma_buffers[channel_index];
        for (uint word = 0; word < I2S_TONE_WORDS_PER_DMA_BUFFER; ++word) {
            dma_buffers[channel_index][word] = 0u;
        }
        audio_ring_flush_from_dma_irq();
        stream_state = I2S_TONE_STATE_PREFILL;
        i2s_audio_fade_reset(&stream_fade);
        apply_audio_rate_from_dma_irq(requested_audio_rate_hz);
        rate_change_phase = RATE_CHANGE_IDLE;
        rate_changed = true;
    } else if (audio_stream_active) {
        const uint32_t ring_fill = audio_ring_fill_snapshot();
        if (ring_fill < ring_fill_min) {
            ring_fill_min = ring_fill;
        }
        if (ring_fill > ring_fill_max) {
            ring_fill_max = ring_fill;
        }

        if (stream_state == I2S_TONE_STATE_PREFILL &&
            ring_fill >= AUDIO_RING_PREFILL_FRAMES) {
            peq_reset_spatial_history();
            limiter_reset(audio_rate_hz);
            stream_state = I2S_TONE_STATE_RUN;
        }

        if (stream_state == I2S_TONE_STATE_RUN) {
            source = dma_buffers[channel_index];
            for (uint word = 0;
                 word < I2S_TONE_WORDS_PER_DMA_BUFFER;
                 ++word) {
                dma_buffers[channel_index][word] = 0u;
            }

            uint32_t available_frames = ring_fill;
            if (available_frames > I2S_TONE_FRAMES_PER_DMA_BUFFER) {
                available_frames = I2S_TONE_FRAMES_PER_DMA_BUFFER;
            }

            if (available_frames <
                I2S_TONE_FRAMES_PER_DMA_BUFFER) {
                for (uint32_t frame_index = 0;
                     frame_index < available_frames;
                     ++frame_index) {
                    audio_frame_t frame;
                    if (!audio_ring_pop_from_dma_irq(&frame)) {
                        available_frames = frame_index;
                        break;
                    }

                    const uint32_t fade_level =
                        (stream_fade.level_q15 *
                         (available_frames - frame_index - 1u)) /
                        available_frames;
                    uint32_t *const destination =
                        &dma_buffers[channel_index][frame_index * 2u];
                    pack_stream_frame(&frame, fade_level, destination);
                }

                ++underruns;
                stream_state = I2S_TONE_STATE_PREFILL;
                i2s_audio_fade_reset(&stream_fade);
            } else {
                static audio_frame_t frames[I2S_TONE_FRAMES_PER_DMA_BUFFER];
                unsigned n = 0;
                while (n < I2S_TONE_FRAMES_PER_DMA_BUFFER &&
                       audio_ring_pop_from_dma_irq(&frames[n])) ++n;
                if (n == I2S_TONE_FRAMES_PER_DMA_BUFFER) {
                    pack_stream_block(frames, &stream_fade, dma_buffers[channel_index]);
                } else {
                    for (unsigned i = 0; i < n; ++i) {
                        direct_advance(&stream_fade);
                        pack_stream_frame(&frames[i], stream_fade.level_q15,
                                          &dma_buffers[channel_index][i * 2u]);
                    }
                    ++underruns;
                    stream_state = I2S_TONE_STATE_PREFILL;
                    i2s_audio_fade_reset(&stream_fade);
                }
            }
        }
    } else {
        stream_state = I2S_TONE_STATE_PREFILL;
        i2s_audio_fade_reset(&stream_fade);
    }

    if (!audio_stream_active && !tone_test_disabled && tone_active) {
        source = dma_buffers[channel_index];
    }
    if (!rate_changed) {
        advance_i2s_divider();
    }
    // Publish finished samples before spending time on diagnostics.
    __dmb();
    next_source = source;
    __dmb();
    const bool late = dma_channel_get_irq0_status(reload_channel);
    if (late) ++dma_late;
    direct_end_block(late ? NULL : source);

    const uint32_t duration_us = time_us_32() - started_at_us;
    if (duration_us > max_irq_duration_us) {
        max_irq_duration_us = duration_us;
    }
    system_monitor_record_core1_irq(duration_us);
}

bool i2s_tone_init(void)
{
    if (clock_get_hz(clk_sys) != I2S_TONE_SYS_CLOCK_HZ) {
        return false;
    }

    for (unsigned i = 0; i < DMA_BUFFER_COUNT; ++i) i2s_tone_fill_dma_buffer(dma_buffers[i]);

    i2s_sm = pio_claim_unused_sm(i2s_pio, true);
    pio_program_offset = pio_add_program(i2s_pio, &i2s_tone_program);

    pio_gpio_init(i2s_pio, I2S_BCK_GPIO);
    pio_gpio_init(i2s_pio, I2S_LRCK_GPIO);
    pio_gpio_init(i2s_pio, I2S_DIN_GPIO);

    pio_sm_config config =
        i2s_tone_program_get_default_config(pio_program_offset);
    sm_config_set_out_pins(&config, I2S_DIN_GPIO, 1);
    sm_config_set_sideset_pins(&config, I2S_BCK_GPIO);
    sm_config_set_out_shift(&config, false, true, 32);
    sm_config_set_fifo_join(&config, PIO_FIFO_JOIN_TX);
    sm_config_set_clkdiv_int_frac8(
        &config, I2S_TONE_CLKDIV_INT, I2S_TONE_CLKDIV_FRAC8);

    pio_sm_init(i2s_pio, i2s_sm, pio_program_offset, &config);
    pio_sm_set_consecutive_pindirs(
        i2s_pio, i2s_sm, I2S_BCK_GPIO, 2, true);
    pio_sm_set_consecutive_pindirs(
        i2s_pio, i2s_sm, I2S_DIN_GPIO, 1, true);
    pio_sm_clear_fifos(i2s_pio, i2s_sm);
    pio_sm_restart(i2s_pio, i2s_sm);
    pio_sm_clkdiv_restart(i2s_pio, i2s_sm);
    pio_sm_exec(
        i2s_pio,
        i2s_sm,
        pio_encode_jmp(pio_program_offset + i2s_tone_offset_entry_point));

    for (uint word = 0; word < 8; ++word) {
        pio_sm_put(i2s_pio, i2s_sm, 0);
    }

    data_channel = dma_claim_unused_channel(true);
    reload_channel = dma_claim_unused_channel(true);
    next_source = silence_buffer;
    next_buffer = dma_late = 0;

    dma_channel_config data = dma_channel_get_default_config(data_channel);
    channel_config_set_transfer_data_size(&data, DMA_SIZE_32);
    channel_config_set_read_increment(&data, true);
    channel_config_set_write_increment(&data, false);
    channel_config_set_dreq(&data, pio_get_dreq(i2s_pio, i2s_sm, true));
    channel_config_set_chain_to(&data, reload_channel);
    dma_channel_configure(data_channel, &data, &i2s_pio->txf[i2s_sm],
                          silence_buffer, I2S_TONE_WORDS_PER_DMA_BUFFER, false);

    // A one-word control transfer reloads READ_ADDR and triggers the data
    // channel in a single write. Both counts reload on every trigger.
    _Static_assert(sizeof next_source == sizeof(uint32_t), "DMA pointer size");
    dma_channel_config reload = dma_channel_get_default_config(reload_channel);
    channel_config_set_transfer_data_size(&reload, DMA_SIZE_32);
    channel_config_set_read_increment(&reload, false);
    channel_config_set_write_increment(&reload, false);
    dma_channel_configure(reload_channel, &reload,
                          &dma_channel_hw_addr(data_channel)->al3_read_addr_trig,
                          &next_source, 1u, false);
    dma_channel_set_irq0_enabled(reload_channel, true);

    irq_set_enabled(DMA_IRQ_0, false);

    tone_active = false;
    tone_test_disabled = false;
    i2s_audio_fade_reset(&stream_fade);
    stream_state = I2S_TONE_STATE_PREFILL;
    dma_blocks = 0;
    max_irq_duration_us = 0;
    underruns = 0;
    ring_fill_min = UINT32_MAX;
    ring_fill_max = 0;
    rate_change_phase = RATE_CHANGE_IDLE;
    divider_clock = i2s_clock_init(I2S_TONE_DEFAULT_SAMPLE_RATE_HZ);
    i2s_div_q8 = I2S_TONE_DIV_Q8_48000;
    dither_high_blocks = 0u;
    txstall_events = 0;
    stream_started_at_us = time_us_32();
    initialized = true;

    return true;
}

void i2s_tone_core1_start(void)
{
    if (!initialized) return;

    irq_set_exclusive_handler(DMA_IRQ_0, dma_irq_handler);
    irq_set_priority(DMA_IRQ_0, I2S_DMA_IRQ_PRIORITY);
    irq_set_enabled(DMA_IRQ_0, true);
    pio_sm_set_enabled(i2s_pio, i2s_sm, true);
    dma_start_channel_mask(1u << data_channel);
}

void audio_dsp_core1_task(void)
{
    i2s_tone_core1_start();
    for (;;) {
        const uint32_t work_started_us = time_us_32();
        const uint32_t irq_started_us = system_monitor_core1_irq_total_us();
        i2s_tone_poll();
        presets_worker_core1();
        const uint32_t elapsed_us = time_us_32() - work_started_us;
        const uint32_t irq_elapsed_us =
            system_monitor_core1_irq_total_us() - irq_started_us;
        system_monitor_record_core1_work(
            elapsed_us > irq_elapsed_us ? elapsed_us - irq_elapsed_us : 0u);
        __wfi();
    }
}

void i2s_tone_poll(void)
{
    if (!initialized) {
        return;
    }

    if (!tone_active && !tone_test_disabled &&
        (uint32_t)(time_us_32() - stream_started_at_us) >=
            I2S_TONE_START_SILENCE_US) {
        tone_active = true;
    }

    const uint32_t txstall_mask =
        1u << (PIO_FDEBUG_TXSTALL_LSB + i2s_sm);
    if ((i2s_pio->fdebug & txstall_mask) != 0) {
        i2s_pio->fdebug = txstall_mask;
        ++txstall_events;
    }
}

i2s_tone_stats_t i2s_tone_take_stats(void)
{
    const i2s_tone_stats_t stats = {
        .dma_blocks = dma_blocks,
        .dma_late = dma_late,
        .max_irq_duration_us = max_irq_duration_us,
        .txstall_events = txstall_events,
        .underruns = underruns,
        .ring_fill_min =
            ring_fill_min == UINT32_MAX ? 0u : ring_fill_min,
        .ring_fill_max =
            ring_fill_min == UINT32_MAX ? 0u : ring_fill_max,
        .rate_hz = audio_rate_hz,
        .i2s_div_q8 = i2s_div_q8,
        .dither_high_blocks = dither_high_blocks,
        .tx_fifo_level = (uint8_t)pio_sm_get_tx_fifo_level(i2s_pio, i2s_sm),
        .tone_active = tone_active,
        .state = stream_state,
    };
    return stats;
}
