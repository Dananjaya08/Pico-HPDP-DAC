#pragma once
#include <stdbool.h>
#include <stdint.h>

// Core 0 control and peak gain reduction readback.
void limiter_set_enabled(bool enabled);
bool limiter_get_enabled(void);
uint16_t limiter_take_reduction_cdb(void);

// Core 1 owns all signal state. Use normalized float stereo before quantization.
void limiter_reset(uint32_t rate);
void limiter_begin_block(void);
void limiter_process(float *left, float *right);
