// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "slots.h"
#include "tusb.h"
#include "pico/time.h"
#include "hardware/structs/qmi.h"
#include "hardware/structs/watchdog.h"
#include "hardware/watchdog.h"

static inline bool ab_is_trial(void)
{
    return watchdog_hw->scratch[0]-AB_TRIAL<2u;
}

static inline void ab_start(void)
{
    // ROM chain_image maps the app window over XIP_BASE and closes
    // unused apertures. Restore only the last 4 MiB for preset reads.
    qmi_hw->atrans[3]=QMI_ATRANS3_RESET;
    if (ab_is_trial()) watchdog_enable(8000,false);
}

static inline void ab_reset(uint32_t reason)
{
    tud_disconnect();
    sleep_ms(200);
    watchdog_hw->scratch[0]=reason;
    watchdog_reboot(0,0,10);
    while (true) tight_loop_contents();
}

static inline void ab_check_health(bool usb, uint32_t blocks, uint32_t late)
{
    if (!ab_is_trial()) return;
#ifdef HPDP_ROLLBACK_TEST
    // Isolated test image only. Leave the watchdog armed and never confirm.
    (void)blocks; (void)late;
    static const uint8_t marker[64] = "HPDP-UNCONFIRMED-TRIAL";
    if (usb && tud_hid_n_ready(0))
        (void)tud_hid_n_report(0, 0, marker, sizeof marker);
    return;
#else
    static unsigned good;
    good = usb && blocks>=800 && blocks<=2200 && !late ? good+1 : 0;
    if (good>=2) ab_reset(AB_ACCEPT+(watchdog_hw->scratch[0]-AB_TRIAL));
#endif
}
