// SPDX-License-Identifier: GPL-3.0-only
#include "presets.h"
#include "pico/stdlib.h"
#include "hardware/flash.h"
#include "hardware/structs/scb.h"
#if !PICO_COPY_TO_RAM
#error Live preset writes require both cores, interrupt vectors and constants in SRAM
#endif
#include <string.h>

#define STORE_BASE (PICO_FLASH_SIZE_BYTES - 16u * FLASH_SECTOR_SIZE)
_Static_assert(PICO_FLASH_SIZE_BYTES == 16u * 1024 * 1024, "Check preset partition for this board");
extern char __flash_binary_end;

static bool core0_vectors_safe;

static bool vectors_in_sram(void)
{
    const uintptr_t table = scb_hw->vtor;
    return table >= SRAM_BASE && table < SRAM_END;
}

// Capture Core 0's banked VTOR before launching Core 1.
void preset_flash_init(void)
{
    core0_vectors_safe = vectors_in_sram();
}

const void *preset_read_sector(unsigned index)
{
    return (const void *)(XIP_BASE + STORE_BASE + index * FLASH_SECTOR_SIZE);
}

bool preset_write_sector(unsigned index, const void *data, unsigned size)
{
    if (!core0_vectors_safe || !vectors_in_sram() || get_core_num() != 1) return false;
    if (index >= 16 || size > FLASH_SECTOR_SIZE || size % FLASH_PAGE_SIZE ||
        (uintptr_t)&__flash_binary_end > XIP_BASE + STORE_BASE - FLASH_SECTOR_SIZE) return false;
    const uint32_t offset = STORE_BASE + index * FLASH_SECTOR_SIZE;
    // Only the worker accesses flash after boot. Keep DMA IRQs enabled during
    // the ROM calls. Core 0 continues servicing USB from SRAM throughout.
    flash_range_erase(offset, FLASH_SECTOR_SIZE);
    flash_range_program(offset, data, size);
    return memcmp(preset_read_sector(index), data, size) == 0;
}
