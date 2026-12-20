#ifndef SYSTEM_MONITOR_H_
#define SYSTEM_MONITOR_H_

#include <stdint.h>

typedef struct {
    uint8_t core0_load_percent;
    uint8_t core1_load_percent;
    int16_t temperature_centi_c;
} system_monitor_status_t;

void system_monitor_init(void);
void system_monitor_record_core0_work(uint32_t duration_us);
void system_monitor_record_core1_work(uint32_t duration_us);
void system_monitor_record_core1_irq(uint32_t duration_us);
uint32_t system_monitor_core1_irq_total_us(void);
void system_monitor_update(void);
system_monitor_status_t system_monitor_get_status(void);

#endif
