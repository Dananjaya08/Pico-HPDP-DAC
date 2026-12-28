#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>

#include "hardware/clocks.h"
#include "hardware/pwm.h"
#include "hardware/sync.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "pico/time.h"
#include "tusb.h"
#include "usb_device.h"
#include "buttons.h"
#include "i2s_tone.h"
#include "i2s_tone_config.h"
#include "oled.h"
#include "oled_ui.h"
#include "peq.h"
#include "limiter.h"
#include "direct.h"
#include "presets.h"
#include "system_monitor.h"
#ifdef DAC_AB
#include "ab/app.h"
#endif

#ifndef FW_GIT_SHA
#define FW_GIT_SHA "unknown"
#endif

#define INDICATOR_GPIO 25u
#define CORE0_POLL_INTERVAL_MS 1

static bool core0_poll_timer_callback(repeating_timer_t *timer)
{
    (void)timer;
    return true;
}

int main(void)
{
#ifdef DAC_AB
    ab_start();
    const bool trial = ab_is_trial();
    if (trial) i2s_request_boot_silence();
#else
    const bool trial = false;
#endif
    peq_init(I2S_TONE_DEFAULT_SAMPLE_RATE_HZ);
    preset_flash_init();
    presets_init();
    debug_set_outputs(presets_logging());
    debug_uart_init();
    usb_device_logf("Pico HPDP UART0 TX GP0 115200 8N1 fw=%s\r\n", FW_GIT_SHA);
    debug_uart_poll();
    usb_device_hid_init();

    // 30 kHz at 150 MHz. Hardware PWM adds no periodic software work.
    const uint led_slice = pwm_gpio_to_slice_num(INDICATOR_GPIO);
    pwm_config led_config = pwm_get_default_config();
    pwm_config_set_wrap(&led_config, 4999u);
    pwm_init(led_slice, &led_config, true);
    pwm_set_gpio_level(INDICATOR_GPIO, 0);
    gpio_set_function(INDICATOR_GPIO, GPIO_FUNC_PWM);

    const tusb_rhport_init_t device_init = {
        .role = TUSB_ROLE_DEVICE,
        .speed = TUSB_SPEED_AUTO,
    };

    if (!tusb_init(0, &device_init)) {
        usb_device_logf("USB initialization failed\r\n");
        while (true) {
            debug_uart_poll();
            tight_loop_contents();
        }
    }

    peq_publish_core0();
    system_monitor_init();
    const bool i2s_started = i2s_tone_init();
    multicore_launch_core1(audio_dsp_core1_task);
    if (i2s_started) {
        usb_device_logf("Pico HPDP DAC USB and I2S tone initialized fw=%s\r\n", FW_GIT_SHA);
    } else {
        usb_device_logf(
            "I2S initialization failed: clk_sys=%" PRIu32
            " Hz expected=%u Hz\r\n",
            clock_get_hz(clk_sys),
            I2S_TONE_SYS_CLOCK_HZ);
    }

    (void)oled_init();
    oled_ui_init();
    buttons_init();

    uint32_t iteration = 0;
    uint32_t previous_dma_blocks = 0;
    uint64_t previous_usb_rx_bytes = 0;
    uint32_t last_logged_applied_rate_hz = 0;
    bool indicator_state = false;
    uint8_t last_led_percent = 0;
    bool last_tone_active = false;
    uint64_t next_report_us = time_us_64() + 1000000;
    repeating_timer_t core0_poll_timer;
    const bool core0_poll_timer_started = add_repeating_timer_ms(
        -CORE0_POLL_INTERVAL_MS, core0_poll_timer_callback, NULL,
        &core0_poll_timer);

    uint32_t loops = 0, waits = 0, idle_us = 0;
    uint32_t usb_us = 0, ui_us = 0;
    uint32_t previous_start = time_us_32();
    uint32_t waited_us = 0;

    while (true) {
        const uint32_t work_started_us = time_us_32();
        // Include interrupt handlers and loop overhead, excluding only the WFI interval.
        system_monitor_record_core0_work(work_started_us - previous_start - waited_us);
        previous_start = work_started_us;
        waited_us = 0;
        ++loops;
        tud_task();
        debug_uart_poll();
        usb_device_cdc_task();
        if (!trial && usb_device_hid_task()) continue;
        usb_us += time_us_32() - work_started_us;
        if (i2s_started) {
            const uint32_t applied_rate_hz = i2s_tone_sample_rate_hz();
            if (applied_rate_hz != last_logged_applied_rate_hz) {
                usb_device_logf(
                    "I2S rate applied=%" PRIu32 " Hz\r\n",
                    applied_rate_hz);
                last_logged_applied_rate_hz = applied_rate_hz;
            }
        }

        const uint64_t now_us = time_us_64();
        if (!trial) {
            buttons_poll(now_us);
            oled_ui_update(now_us, buttons_take_pressed_mask());
            debug_set_outputs(presets_logging());
        }
        peq_publish_core0();
        static uint64_t save_started;
        enum preset_event event = trial ? SAVE_NONE : presets_poll(now_us);
        if (event == SAVE_STARTED) save_started = now_us;
        if (event == SAVE_VERIFIED || event == SAVE_FAILED) {
            usb_device_logf("preset_write=%s elapsed_us=%u pcm_bits=%u\r\n",
                            event == SAVE_VERIFIED ? "verified" : "failed",
                            (unsigned)(now_us - save_started), (unsigned)usb_device_pcm_bits());
        }
        oled_flush_step();
        ui_us += time_us_32() - (uint32_t)now_us;
        if (now_us >= next_report_us &&
            system_monitor_report_ready(iteration + 1u, now_us - next_report_us >= 10000u)) {
            ++iteration;
            usb_device_logf("core0 timer=%u loops=%" PRIu32 " waits=%" PRIu32
                            " idle_us=%" PRIu32 " usb_us=%" PRIu32 " ui_us=%" PRIu32 "\r\n",
                            (unsigned)core0_poll_timer_started, loops, waits, idle_us, usb_us, ui_us);
            loops = waits = idle_us = usb_us = ui_us = 0;

            usb_device_logf("iteration=%" PRIu32
                   " fw=%s perf_v=1"
                   " clk_sys=%" PRIu32 " Hz"
                   " clk_usb=%" PRIu32 " Hz"
                   " clk_peri=%" PRIu32 " Hz"
                   " uptime_ms=%llu"
                   " oled_flush_max_us=%" PRIu32 "\r\n",
                   iteration,
                   FW_GIT_SHA,
                   clock_get_hz(clk_sys),
                   clock_get_hz(clk_usb),
                   clock_get_hz(clk_peri),
                   (unsigned long long)(now_us / 1000),
                   oled_get_flush_max_us());

            usb_device_logf("uart_tx_drops=%" PRIu32 " preset_id=%u preset_flags=%u\r\n",
                            debug_uart_drops(), (unsigned)presets_active(), (unsigned)presets_flags());
            const system_monitor_status_t perf = system_monitor_get_status();
            unsigned bands = 0;
            for (unsigned i = 0; i < PEQ_BAND_COUNT; ++i) {
                peq_band_t band;
                if (peq_get_band(i, &band) && band.enabled) ++bands;
            }
            usb_device_logf("perf=1 cpu0=%u cpu1=%u temp_centi=%d irq_window_us=%u irq_sum_us=%u irq_count=%u"
                            " clips=%u eq=%u bands=%u bass_steps=%u crossfeed=%u width=%u balance=%u limiter=%u\r\n",
                            (unsigned)perf.core0_load_percent, (unsigned)perf.core1_load_percent,
                            (int)perf.temperature_centi_c, (unsigned)perf.irq_peak_us,
                            (unsigned)perf.irq_sum_us, (unsigned)perf.irq_count,
                            (unsigned)peq_clip_count(), (unsigned)peq_get_enabled(), bands,
                            (unsigned)peq_get_bass_steps(), (unsigned)peq_get_crossfeed(),
                            (unsigned)peq_get_width(), (unsigned)peq_get_balance(),
                            (unsigned)limiter_get_enabled());
            const direct_stats_t check = direct_stats();
            usb_device_logf("direct=%u direct_run=%u dsp_compare=1 checked=%u nonzero=%u mismatch_l=%u mismatch_r=%u\r\n",
                            direct_status(), (unsigned)check.run, (unsigned)check.frames,
                            (unsigned)check.nonzero, (unsigned)check.left_errors, (unsigned)check.right_errors);
            const usb_cdc_stats_t cdc_stats = usb_device_cdc_stats();
            usb_device_logf("cdc_rx_lines=%" PRIu32
                   " cdc_tx_bytes=%" PRIu32
                   " cdc_tx_pending=%u"
                   " cdc_tx_queue_drops=%" PRIu32 "\r\n",
                   cdc_stats.rx_lines,
                   cdc_stats.tx_bytes,
                   (unsigned)cdc_stats.tx_pending_bytes,
                   cdc_stats.tx_queue_drops);

            const usb_audio_stats_t usb_stats = usb_audio_take_stats();
            const uint64_t usb_rx_bytes_per_second =
                usb_stats.rx_bytes_total - previous_usb_rx_bytes;
            previous_usb_rx_bytes = usb_stats.rx_bytes_total;
            usb_device_logf(
                "usb_rx_bytes/s=%llu pcm_bits=%u"
                " usb_frames_total=%llu"
                " usb_unexpected_pkt_sizes=%" PRIu32
                " overruns=%" PRIu32
                " feedback_ppm=%" PRId32
                " usb_gap_max_us=%" PRIu32
                " usb_gaps_over_2ms=%" PRIu32
                " usb_last_unexpected_size=%u"
                " usb_unexpected_by_size=<48:%" PRIu32
                ",48:%" PRIu32
                ",49-287:%" PRIu32
                ",288:%" PRIu32
                ",>288:%" PRIu32 ">\r\n",
                (unsigned long long)usb_rx_bytes_per_second,
                (unsigned)usb_device_pcm_bits(),
                (unsigned long long)usb_stats.frames_total,
                usb_stats.unexpected_pkt_sizes,
                usb_stats.overruns,
                usb_stats.feedback_ppm,
                usb_stats.gap_max_us,
                usb_stats.gaps_over_2ms,
                (unsigned)usb_stats.last_unexpected_size,
                usb_stats.unexpected_by_size[0],
                usb_stats.unexpected_by_size[1],
                usb_stats.unexpected_by_size[2],
                usb_stats.unexpected_by_size[3],
                usb_stats.unexpected_by_size[4]);

            if (i2s_started) {
                const i2s_tone_stats_t stats = i2s_tone_take_stats();
                const uint32_t blocks_per_second =
                    stats.dma_blocks - previous_dma_blocks;
                previous_dma_blocks = stats.dma_blocks;
#ifdef DAC_AB
                ab_check_health(tud_mounted(), blocks_per_second, stats.dma_late);
#endif
                last_tone_active = stats.tone_active;
                usb_device_logf(
                    "i2s_rate=%" PRIu32 " Hz"
                    " rate_hz=%" PRIu32
                    " i2s_div_q8=%" PRIu32
                    " dither_high_blocks=%" PRIu32
                    " dma_blocks=%" PRIu32
                    "/s max_irq_us=%" PRIu32 " txstall=%" PRIu32
                    " dma_late=%" PRIu32 " dsp_config_swaps=%" PRIu32
                    " fifo_words=%u tone_active=%u"
                    " ring_fill_min=%" PRIu32
                    " ring_fill_max=%" PRIu32
                    " underruns=%" PRIu32
                    " preamp_tenths_db=%d state=%s\r\n",
                    stats.rate_hz,
                    stats.rate_hz,
                    stats.i2s_div_q8,
                    stats.dither_high_blocks,
                    blocks_per_second,
                    stats.max_irq_duration_us,
                    stats.txstall_events,
                    stats.dma_late, peq_config_swaps(),
                    stats.tx_fifo_level,
                    stats.tone_active ? 1u : 0u,
                    stats.ring_fill_min,
                    stats.ring_fill_max,
                    stats.underruns,
                    (int)peq_get_preamp(),
                    stats.state == I2S_TONE_STATE_RUN ? "RUN" : "PREFILL");
            }

            indicator_state = !indicator_state;
            next_report_us += 1000000;
        }

        const uint8_t led_percent = indicator_state ? oled_ui_led_percent() : 0;
        if (led_percent != last_led_percent) {
            pwm_set_gpio_level(INDICATOR_GPIO, (uint16_t)(led_percent * 50u));
            last_led_percent = led_percent;
        }
        if (core0_poll_timer_started) {
            // Keep an IRQ pending if it arrives between the queue check and WFI.
            // The 1 ms timer also wakes us for buttons and deferred control work.
            const uint32_t mask = save_and_disable_interrupts();
            if (!tud_task_event_ready()) {
                const uint32_t before = time_us_32();
                __dsb();
                __wfi();
                waited_us = time_us_32() - before;
            }
            restore_interrupts(mask);
            if (waited_us) {
                ++waits;
                idle_us += waited_us;
            }
        } else {
            tight_loop_contents();
        }
    }
}
