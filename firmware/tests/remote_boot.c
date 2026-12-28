// SPDX-License-Identifier: GPL-3.0-only
#include "remote_boot.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>

int main(void)
{
    uint8_t in[64] = {1, HID_BOOTSEL, 99, 0};
    assert(!boot_request_valid(in));
    memcpy(in + 4, "BOOTSEL", 7);
    assert(boot_request_valid(in));
    in[3] = 1;
    assert(boot_request_valid(in));
    in[3] = 2;
    assert(!boot_request_valid(in));
#ifdef DAC_AB
    uint8_t request[64]={1,HID_BOOTSEL,7,2};
    memcpy(request+4,"DACUPDATE",9);
    assert(boot_request_valid(request));
    request[12]^=1;
    assert(!boot_request_valid(request));
#endif
    in[3] = 0;
    for (unsigned i = 0; i < 64; ++i) {
        if (i == 2 || i == 3) continue;
        in[i] ^= 1;
        assert(!boot_request_valid(in));
        in[i] ^= 1;
    }
    uint8_t reply[64] = {1, HID_BOOTSEL | 0x80, 99, 0, 1};
    const uint32_t start = UINT32_MAX - 10;
    remote_boot_t b = {BOOT_WAIT_ACK, 99, 1, start};
    boot_ack(&b, reply, 63, 5);
    assert(b.phase == BOOT_WAIT_ACK);
    for (unsigned i = 0; i < 5; ++i) {
        reply[i] ^= 1;
        boot_ack(&b, reply, 64, 6);
        assert(b.phase == BOOT_WAIT_ACK);
        reply[i] ^= 1;
    }
    boot_ack(&b, reply, 64, start + BOOT_ACK_TIMEOUT_US);
    assert(b.phase == BOOT_IDLE);
    b.phase = BOOT_WAIT_ACK;
    boot_cancel_pending(&b);
    boot_ack(&b, reply, 64, 10);
    assert(b.phase == BOOT_IDLE);
    b.phase = BOOT_WAIT_ACK;
    boot_ack(&b, reply, 64, 10);
    assert(b.phase == BOOT_CONFIRMED);
    puts("BOOTSEL marker, modes, padding, acknowledgement, expiry and cancellation passed");
}
