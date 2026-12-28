// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// Core 0 only. The marker guards against accidental use, not untrusted hosts.
enum { HID_BOOTSEL = 0x20, BOOT_ACK_TIMEOUT_US = 750000, BOOT_DRAIN_US = 100000 };
typedef struct {
    enum { BOOT_IDLE, BOOT_WAIT_ACK, BOOT_CONFIRMED, BOOT_DRAIN } phase;
    uint8_t seq, mask;
    uint32_t since;
} remote_boot_t;

static inline bool boot_request_valid(const uint8_t in[64])
{
    static const uint8_t marker[60] = "BOOTSEL";
#ifdef DAC_AB
    if (in[3] == 2) {
        static const uint8_t update[60] = "DACUPDATE";
        return in[0] == 1 && in[1] == HID_BOOTSEL && !memcmp(in+4,update,sizeof update);
    }
#endif
    return in[0] == 1 && in[1] == HID_BOOTSEL && in[3] <= 1 &&
           memcmp(in + 4, marker, sizeof marker) == 0;
}

static inline void boot_cancel_pending(remote_boot_t *b)
{
    if (b->phase == BOOT_WAIT_ACK) b->phase = BOOT_IDLE;
}

static inline void boot_expire(remote_boot_t *b, uint32_t now)
{
    if (b->phase == BOOT_WAIT_ACK && now - b->since >= BOOT_ACK_TIMEOUT_US)
        b->phase = BOOT_IDLE;
}

static inline void boot_ack(remote_boot_t *b, const uint8_t *report, unsigned len, uint32_t now)
{
    boot_expire(b, now);
    if (b->phase == BOOT_WAIT_ACK && len == 64 && report[0] == 1 &&
        report[1] == (HID_BOOTSEL | 0x80) && report[2] == b->seq &&
        report[3] == 0 && report[4] == b->mask)
        b->phase = BOOT_CONFIRMED;
}
