#ifndef OLED_UI_H_
#define OLED_UI_H_

#include <stdint.h>

#define OLED_UI_MIN_INTERVAL_US 50000u

void oled_ui_init(void);
uint8_t oled_ui_led_percent(void);
void oled_ui_update(uint64_t now_us, uint8_t button_press_events);

#endif
