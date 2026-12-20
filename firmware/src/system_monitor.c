#include "system_monitor.h"

#include "hardware/adc.h"
#include "pico/time.h"

#define MONITOR_UPDATE_INTERVAL_US 2000000u
#define ADC_FULL_SCALE 4096.0f
#define ADC_REFERENCE_VOLTS 3.3f

/* Each counter has a single writer, so aligned 32-bit accesses are atomic. */
static volatile uint32_t core0_work_us;
static volatile uint32_t core1_work_us;
static volatile uint32_t core1_irq_us;
static uint32_t previous_core0_work_us;
static uint32_t previous_core1_work_us;
static uint32_t previous_core1_irq_us;
static uint32_t previous_update_us;
static system_monitor_status_t status;

static uint8_t percent_from_work(uint32_t work_us, uint32_t elapsed_us)
{
    if (elapsed_us == 0u) return 0u;
    uint32_t percent = (uint32_t)(((uint64_t)work_us * 100u) / elapsed_us);
    if (percent > 100u) percent = 100u;
    return (uint8_t)percent;
}

static int16_t read_temperature_centi_c(void)
{
    const float voltage = ((float)adc_read() * ADC_REFERENCE_VOLTS) / ADC_FULL_SCALE;
    const float temperature_c = 27.0f - (voltage - 0.706f) / 0.001721f;
    float centi_c = temperature_c * 100.0f;
    if (centi_c > 32767.0f) centi_c = 32767.0f;
    if (centi_c < -32768.0f) centi_c = -32768.0f;
    return (int16_t)centi_c;
}

void system_monitor_init(void)
{
    adc_init();
    adc_set_temp_sensor_enabled(true);
    adc_select_input(4u);
    (void)adc_read();
    previous_update_us = time_us_32();
    previous_core0_work_us = core0_work_us;
    previous_core1_work_us = core1_work_us;
    previous_core1_irq_us = core1_irq_us;
    status.temperature_centi_c = read_temperature_centi_c();
}

void system_monitor_record_core0_work(uint32_t duration_us)
{
    core0_work_us += duration_us;
}

void system_monitor_record_core1_work(uint32_t duration_us)
{
    core1_work_us += duration_us;
}

void system_monitor_record_core1_irq(uint32_t duration_us)
{
    core1_irq_us += duration_us;
}

uint32_t system_monitor_core1_irq_total_us(void)
{
    return core1_irq_us;
}

void system_monitor_update(void)
{
    const uint32_t now_us = time_us_32();
    const uint32_t elapsed_us = now_us - previous_update_us;
    if (elapsed_us < MONITOR_UPDATE_INTERVAL_US) return;

    const uint32_t core0_now = core0_work_us;
    const uint32_t core1_now = core1_work_us;
    const uint32_t core1_irq_now = core1_irq_us;
    status.core0_load_percent = percent_from_work(
        core0_now - previous_core0_work_us, elapsed_us);
    status.core1_load_percent = percent_from_work(
        (core1_now - previous_core1_work_us) +
            (core1_irq_now - previous_core1_irq_us),
        elapsed_us);
    status.temperature_centi_c = read_temperature_centi_c();

    previous_core0_work_us = core0_now;
    previous_core1_work_us = core1_now;
    previous_core1_irq_us = core1_irq_now;
    previous_update_us = now_us;
}

system_monitor_status_t system_monitor_get_status(void)
{
    return status;
}
