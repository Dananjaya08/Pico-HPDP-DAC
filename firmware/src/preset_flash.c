// SPDX-License-Identifier: GPL-3.0-only
#include "presets.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "pico/stdlib.h"
#include <string.h>

#define STORE_BASE (PICO_FLASH_SIZE_BYTES - 16u * FLASH_SECTOR_SIZE)
_Static_assert(PICO_FLASH_SIZE_BYTES == 16u * 1024 * 1024, "Check preset partition for this board");
extern char __flash_binary_end;

const void *preset_read_sector(unsigned index)
{
    return (const void *)(XIP_BASE + STORE_BASE + index * FLASH_SECTOR_SIZE);
}

bool preset_write_sector(unsigned index, const void *data, unsigned size)
{
    if (index >= 16 || size > FLASH_SECTOR_SIZE || size % FLASH_PAGE_SIZE ||
        (uintptr_t)&__flash_binary_end > XIP_BASE + STORE_BASE) return false;
    const uint32_t offset = STORE_BASE + index * FLASH_SECTOR_SIZE;
    // copy_to_ram keeps Core 1 code, vectors and constants in SRAM. Only
    // Core 0 reads this partition. Never call while USB audio is active.
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(offset, FLASH_SECTOR_SIZE);
    flash_range_program(offset, data, size);
    restore_interrupts(irq);
    return memcmp(preset_read_sector(index), data, size) == 0;
}
