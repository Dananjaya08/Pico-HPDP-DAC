// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>
#include <stdbool.h>

enum { FACTORY_COUNT = 8, USER_COUNT = 10, PRESET_COUNT = 18, NAME_LEN = 16 };
enum { PRESET_PENDING = 1, PRESET_ERROR = 2, PRESET_EDITED = 4 };
enum { PRESET_LOAD = 0x11, PRESET_SAVE, PRESET_RENAME, PRESET_DELETE };

void presets_init(void);
// Core 0 publishes a snapshot and collects the result. Core 1 runs the writer.
enum preset_event { SAVE_NONE, SAVE_STARTED, SAVE_VERIFIED, SAVE_FAILED };
enum preset_event presets_poll(uint64_t now);
void presets_worker_core1(void);
uint8_t presets_active(void);
const char *presets_name(unsigned id);
uint8_t presets_flags(void);
uint8_t presets_revision(void);
bool presets_action(unsigned op, unsigned id, const char *name);
enum { LOG_USB = 1, LOG_UART = 2, LOG_BOTH = LOG_USB | LOG_UART };
uint8_t presets_logging(void);
void presets_set_logging(uint8_t mask);
void presets_lights(uint8_t *led, uint8_t *display);
void presets_set_lights(uint8_t led, uint8_t display);

// Backend uses a ring of 16 independent 4 KiB sectors.
void preset_flash_init(void);
const void *preset_read_sector(unsigned index);
bool preset_write_sector(unsigned index, const void *data, unsigned size);
