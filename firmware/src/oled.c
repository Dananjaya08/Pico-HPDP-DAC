#include "oled.h"

#include <string.h>

#include "hardware/gpio.h"
#include "hardware/i2c.h"
#include "pico/time.h"
#include "usb_device.h"

#define OLED_I2C_PORT i2c1
#define OLED_SCAN_START_ADDR 0x08u
#define OLED_SCAN_END_ADDR 0x77u
#define OLED_PROBE_TIMEOUT_US 2000u
#define OLED_CMD_TIMEOUT_US 5000u
#define OLED_DATA_TIMEOUT_US 15000u

static uint8_t framebuffer[OLED_WIDTH * OLED_PAGES];
static uint8_t page_packet[1u + OLED_WIDTH];
static uint8_t dirty_pages = 0;
static uint8_t next_flush_page = 0;
static bool oled_present = false;
static uint32_t flush_max_us = 0;

/* Printable ASCII from Adafruit GFX src/glcdfont.c, revision
 * 2f0b8dfb1ac8f1d8efefe6eca3d9b04dd8df4cf3 (BSD-2-Clause).
 * Copyright (c) 2012 Adafruit Industries. All rights reserved.
 * See ../third_party/adafruit-gfx/LICENSE.txt for terms and disclaimer. */
static const uint8_t font5x7[][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, /* U+0020 */
    {0x00, 0x00, 0x5F, 0x00, 0x00}, /* U+0021 */
    {0x00, 0x07, 0x00, 0x07, 0x00}, /* U+0022 */
    {0x14, 0x7F, 0x14, 0x7F, 0x14}, /* U+0023 */
    {0x24, 0x2A, 0x7F, 0x2A, 0x12}, /* U+0024 */
    {0x23, 0x13, 0x08, 0x64, 0x62}, /* U+0025 */
    {0x36, 0x49, 0x56, 0x20, 0x50}, /* U+0026 */
    {0x00, 0x08, 0x07, 0x03, 0x00}, /* U+0027 */
    {0x00, 0x1C, 0x22, 0x41, 0x00}, /* U+0028 */
    {0x00, 0x41, 0x22, 0x1C, 0x00}, /* U+0029 */
    {0x2A, 0x1C, 0x7F, 0x1C, 0x2A}, /* U+002A */
    {0x08, 0x08, 0x3E, 0x08, 0x08}, /* U+002B */
    {0x00, 0x80, 0x70, 0x30, 0x00}, /* U+002C */
    {0x08, 0x08, 0x08, 0x08, 0x08}, /* U+002D */
    {0x00, 0x00, 0x60, 0x60, 0x00}, /* U+002E */
    {0x20, 0x10, 0x08, 0x04, 0x02}, /* U+002F */
    {0x3E, 0x51, 0x49, 0x45, 0x3E}, /* U+0030 */
    {0x00, 0x42, 0x7F, 0x40, 0x00}, /* U+0031 */
    {0x72, 0x49, 0x49, 0x49, 0x46}, /* U+0032 */
    {0x21, 0x41, 0x49, 0x4D, 0x33}, /* U+0033 */
    {0x18, 0x14, 0x12, 0x7F, 0x10}, /* U+0034 */
    {0x27, 0x45, 0x45, 0x45, 0x39}, /* U+0035 */
    {0x3C, 0x4A, 0x49, 0x49, 0x31}, /* U+0036 */
    {0x41, 0x21, 0x11, 0x09, 0x07}, /* U+0037 */
    {0x36, 0x49, 0x49, 0x49, 0x36}, /* U+0038 */
    {0x46, 0x49, 0x49, 0x29, 0x1E}, /* U+0039 */
    {0x00, 0x00, 0x14, 0x00, 0x00}, /* U+003A */
    {0x00, 0x40, 0x34, 0x00, 0x00}, /* U+003B */
    {0x00, 0x08, 0x14, 0x22, 0x41}, /* U+003C */
    {0x14, 0x14, 0x14, 0x14, 0x14}, /* U+003D */
    {0x00, 0x41, 0x22, 0x14, 0x08}, /* U+003E */
    {0x02, 0x01, 0x59, 0x09, 0x06}, /* U+003F */
    {0x3E, 0x41, 0x5D, 0x59, 0x4E}, /* U+0040 */
    {0x7C, 0x12, 0x11, 0x12, 0x7C}, /* U+0041 */
    {0x7F, 0x49, 0x49, 0x49, 0x36}, /* U+0042 */
    {0x3E, 0x41, 0x41, 0x41, 0x22}, /* U+0043 */
    {0x7F, 0x41, 0x41, 0x41, 0x3E}, /* U+0044 */
    {0x7F, 0x49, 0x49, 0x49, 0x41}, /* U+0045 */
    {0x7F, 0x09, 0x09, 0x09, 0x01}, /* U+0046 */
    {0x3E, 0x41, 0x41, 0x51, 0x73}, /* U+0047 */
    {0x7F, 0x08, 0x08, 0x08, 0x7F}, /* U+0048 */
    {0x00, 0x41, 0x7F, 0x41, 0x00}, /* U+0049 */
    {0x20, 0x40, 0x41, 0x3F, 0x01}, /* U+004A */
    {0x7F, 0x08, 0x14, 0x22, 0x41}, /* U+004B */
    {0x7F, 0x40, 0x40, 0x40, 0x40}, /* U+004C */
    {0x7F, 0x02, 0x1C, 0x02, 0x7F}, /* U+004D */
    {0x7F, 0x04, 0x08, 0x10, 0x7F}, /* U+004E */
    {0x3E, 0x41, 0x41, 0x41, 0x3E}, /* U+004F */
    {0x7F, 0x09, 0x09, 0x09, 0x06}, /* U+0050 */
    {0x3E, 0x41, 0x51, 0x21, 0x5E}, /* U+0051 */
    {0x7F, 0x09, 0x19, 0x29, 0x46}, /* U+0052 */
    {0x26, 0x49, 0x49, 0x49, 0x32}, /* U+0053 */
    {0x03, 0x01, 0x7F, 0x01, 0x03}, /* U+0054 */
    {0x3F, 0x40, 0x40, 0x40, 0x3F}, /* U+0055 */
    {0x1F, 0x20, 0x40, 0x20, 0x1F}, /* U+0056 */
    {0x3F, 0x40, 0x38, 0x40, 0x3F}, /* U+0057 */
    {0x63, 0x14, 0x08, 0x14, 0x63}, /* U+0058 */
    {0x03, 0x04, 0x78, 0x04, 0x03}, /* U+0059 */
    {0x61, 0x59, 0x49, 0x4D, 0x43}, /* U+005A */
    {0x00, 0x7F, 0x41, 0x41, 0x41}, /* U+005B */
    {0x02, 0x04, 0x08, 0x10, 0x20}, /* U+005C */
    {0x00, 0x41, 0x41, 0x41, 0x7F}, /* U+005D */
    {0x04, 0x02, 0x01, 0x02, 0x04}, /* U+005E */
    {0x40, 0x40, 0x40, 0x40, 0x40}, /* U+005F */
    {0x00, 0x03, 0x07, 0x08, 0x00}, /* U+0060 */
    {0x20, 0x54, 0x54, 0x78, 0x40}, /* U+0061 */
    {0x7F, 0x28, 0x44, 0x44, 0x38}, /* U+0062 */
    {0x38, 0x44, 0x44, 0x44, 0x28}, /* U+0063 */
    {0x38, 0x44, 0x44, 0x28, 0x7F}, /* U+0064 */
    {0x38, 0x54, 0x54, 0x54, 0x18}, /* U+0065 */
    {0x00, 0x08, 0x7E, 0x09, 0x02}, /* U+0066 */
    {0x18, 0xA4, 0xA4, 0x9C, 0x78}, /* U+0067 */
    {0x7F, 0x08, 0x04, 0x04, 0x78}, /* U+0068 */
    {0x00, 0x44, 0x7D, 0x40, 0x00}, /* U+0069 */
    {0x20, 0x40, 0x40, 0x3D, 0x00}, /* U+006A */
    {0x7F, 0x10, 0x28, 0x44, 0x00}, /* U+006B */
    {0x00, 0x41, 0x7F, 0x40, 0x00}, /* U+006C */
    {0x7C, 0x04, 0x78, 0x04, 0x78}, /* U+006D */
    {0x7C, 0x08, 0x04, 0x04, 0x78}, /* U+006E */
    {0x38, 0x44, 0x44, 0x44, 0x38}, /* U+006F */
    {0xFC, 0x18, 0x24, 0x24, 0x18}, /* U+0070 */
    {0x18, 0x24, 0x24, 0x18, 0xFC}, /* U+0071 */
    {0x7C, 0x08, 0x04, 0x04, 0x08}, /* U+0072 */
    {0x48, 0x54, 0x54, 0x54, 0x24}, /* U+0073 */
    {0x04, 0x04, 0x3F, 0x44, 0x24}, /* U+0074 */
    {0x3C, 0x40, 0x40, 0x20, 0x7C}, /* U+0075 */
    {0x1C, 0x20, 0x40, 0x20, 0x1C}, /* U+0076 */
    {0x3C, 0x40, 0x30, 0x40, 0x3C}, /* U+0077 */
    {0x44, 0x28, 0x10, 0x28, 0x44}, /* U+0078 */
    {0x4C, 0x90, 0x90, 0x90, 0x7C}, /* U+0079 */
    {0x44, 0x64, 0x54, 0x4C, 0x44}, /* U+007A */
    {0x00, 0x08, 0x36, 0x41, 0x00}, /* U+007B */
    {0x00, 0x00, 0x77, 0x00, 0x00}, /* U+007C */
    {0x00, 0x41, 0x36, 0x08, 0x00}, /* U+007D */
    {0x02, 0x01, 0x02, 0x04, 0x02}, /* U+007E */
};
_Static_assert(sizeof font5x7 == 95u * 5u, "Printable ASCII font size");

static bool oled_write_cmd(uint8_t cmd)
{
    const uint8_t buf[2] = {0x00u, cmd};
    const int written = i2c_write_timeout_us(
        OLED_I2C_PORT, OLED_I2C_ADDR, buf, sizeof(buf), false, OLED_CMD_TIMEOUT_US);
    return written == (int)sizeof(buf);
}

static bool oled_scan_bus_and_probe_oled(void)
{
    bool found_oled = false;
    uint32_t found_count = 0;

    usb_device_logf("I2C1 scan (0x%02X-0x%02X, SDA=GP%u, SCL=GP%u):",
           OLED_SCAN_START_ADDR,
           OLED_SCAN_END_ADDR,
           OLED_I2C_SDA_GPIO,
           OLED_I2C_SCL_GPIO);

    for (uint8_t addr = OLED_SCAN_START_ADDR; addr <= OLED_SCAN_END_ADDR; ++addr) {
        uint8_t rx = 0;
        const int rc = i2c_read_timeout_us(
            OLED_I2C_PORT, addr, &rx, 1u, false, OLED_PROBE_TIMEOUT_US);
        if (rc >= 0) {
            usb_device_logf(" 0x%02X", addr);
            ++found_count;
            if (addr == OLED_I2C_ADDR) {
                found_oled = true;
            }
        }
    }

    if (found_count == 0u) {
        usb_device_logf(" none");
    }
    usb_device_logf("\r\n");

    return found_oled;
}

bool oled_init(void)
{
    i2c_init(OLED_I2C_PORT, OLED_I2C_BAUD_HZ);
    gpio_set_function(OLED_I2C_SDA_GPIO, GPIO_FUNC_I2C);
    gpio_set_function(OLED_I2C_SCL_GPIO, GPIO_FUNC_I2C);
    gpio_pull_up(OLED_I2C_SDA_GPIO);
    gpio_pull_up(OLED_I2C_SCL_GPIO);

    oled_present = false;
    flush_max_us = 0;
    next_flush_page = 0;
    memset(framebuffer, 0, sizeof(framebuffer));
    dirty_pages = 0;

    if (!oled_scan_bus_and_probe_oled()) {
        usb_device_logf("WARNING: OLED not found at 0x%02X (I2C1 SDA=GP%u SCL=GP%u); "
               "continuing without OLED\r\n",
               OLED_I2C_ADDR,
               OLED_I2C_SDA_GPIO,
               OLED_I2C_SCL_GPIO);
        return false;
    }

    static const uint8_t init_seq[] = {
        0xAEu,        /* Display OFF */
        0xD5u, 0x80u, /* Clock divide */
        0xA8u, 0x3Fu, /* Multiplex 1/64 */
        0xD3u, 0x00u, /* Display offset */
        0x40u,        /* Start line 0 */
        0x8Du, 0x14u, /* Charge pump ON */
        0x20u, 0x00u, /* Horizontal addressing mode */
        0xA1u,        /* Segment remap: tested orientation */
        0xC8u,        /* COM scan dec: tested orientation */
        0xDAu, 0x12u, /* COM pins */
        0x81u, 0xCFu, /* Contrast */
        0xD9u, 0xF1u, /* Precharge */
        0xDBu, 0x40u, /* VCOMH */
        0xA4u,        /* Resume RAM */
        0xA6u,        /* Normal display */
        0xAFu         /* Display ON */
    };

    for (size_t i = 0; i < sizeof(init_seq); ++i) {
        if (!oled_write_cmd(init_seq[i])) {
            usb_device_logf("WARNING: OLED init failed at cmd[%u]=0x%02X (addr=0x%02X); "
                   "continuing without OLED\r\n",
                   (unsigned)i,
                   init_seq[i],
                   OLED_I2C_ADDR);
            return false;
        }
    }

    oled_present = true;
    dirty_pages = 0xFFu;
    usb_device_logf("OLED SSD1306/SSD1315 initialized at 0x%02X\r\n", OLED_I2C_ADDR);
    return true;
}

bool oled_set_contrast(uint8_t contrast)
{
    if (!oled_present) return false;
    const uint8_t buf[] = {0x00, 0x81, contrast};
    return i2c_write_timeout_us(OLED_I2C_PORT, OLED_I2C_ADDR, buf, sizeof(buf),
                                false, OLED_CMD_TIMEOUT_US) == (int)sizeof(buf);
}

bool oled_set_power(bool on)
{
    return oled_present && oled_write_cmd(on ? 0xAFu : 0xAEu);
}

bool oled_is_present(void)
{
    return oled_present;
}

void oled_clear(void)
{
    for (uint8_t page = 0; page < OLED_PAGES; ++page) {
        uint8_t *page_ptr = &framebuffer[page * OLED_WIDTH];
        for (uint16_t x = 0; x < OLED_WIDTH; ++x) {
            if (page_ptr[x] != 0u) {
                memset(page_ptr, 0, OLED_WIDTH);
                dirty_pages |= (uint8_t)(1u << page);
                break;
            }
        }
    }
}

void oled_set_pixel(int x, int y, bool on)
{
    if (x < 0 || x >= (int)OLED_WIDTH || y < 0 || y >= (int)OLED_HEIGHT) {
        return;
    }

    const uint8_t page = (uint8_t)((uint32_t)y >> 3u);
    const uint16_t idx = (uint16_t)page * OLED_WIDTH + (uint16_t)x;
    const uint8_t bit = (uint8_t)(1u << ((uint32_t)y & 7u));
    const uint8_t old_val = framebuffer[idx];
    const uint8_t new_val = on ? (uint8_t)(old_val | bit) : (uint8_t)(old_val & (uint8_t)~bit);

    if (new_val != old_val) {
        framebuffer[idx] = new_val;
        dirty_pages |= (uint8_t)(1u << page);
    }
}

void oled_draw_char(int x, int y, char c, uint8_t scale, bool inv)
{
    if (scale == 0u) {
        return;
    }
    if (c < 0x20 || c > 0x7E) {
        c = '?';
    }

    const uint8_t *glyph = font5x7[(uint8_t)(c - 0x20)];
    for (int col = 0; col < 6; ++col) {
        const uint8_t bits = (col < 5) ? glyph[col] : 0u;
        for (int row = 0; row < 8; ++row) {
            bool on = (bits & (1u << row)) != 0u;
            if (inv) {
                on = !on;
            }
            if (scale == 1u) {
                oled_set_pixel(x + col, y + row, on);
            } else {
                for (uint8_t dx = 0; dx < scale; ++dx) {
                    for (uint8_t dy = 0; dy < scale; ++dy) {
                        oled_set_pixel(
                            x + col * (int)scale + (int)dx,
                            y + row * (int)scale + (int)dy,
                            on);
                    }
                }
            }
        }
    }
}

void oled_draw_text(int x, int y, const char *text, uint8_t scale, bool inv)
{
    if (!text || scale == 0u) {
        return;
    }
    while (*text != '\0') {
        oled_draw_char(x, y, *text++, scale, inv);
        x += 6 * (int)scale;
    }
}

void oled_draw_rect(int x, int y, int w, int h, bool on)
{
    if (w <= 0 || h <= 0) {
        return;
    }

    for (int ix = 0; ix < w; ++ix) {
        oled_set_pixel(x + ix, y, on);
        oled_set_pixel(x + ix, y + h - 1, on);
    }
    for (int iy = 0; iy < h; ++iy) {
        oled_set_pixel(x, y + iy, on);
        oled_set_pixel(x + w - 1, y + iy, on);
    }
}

void oled_fill_rect(int x, int y, int w, int h, bool on)
{
    if (w <= 0 || h <= 0) {
        return;
    }

    for (int iy = 0; iy < h; ++iy) {
        for (int ix = 0; ix < w; ++ix) {
            oled_set_pixel(x + ix, y + iy, on);
        }
    }
}

void oled_flush_step(void)
{
    if (!oled_present || dirty_pages == 0u) {
        return;
    }

    uint8_t page = next_flush_page;
    uint8_t offset = 0;
    for (; offset < OLED_PAGES; ++offset) {
        const uint8_t candidate = (uint8_t)((next_flush_page + offset) % OLED_PAGES);
        if ((dirty_pages & (uint8_t)(1u << candidate)) != 0u) {
            page = candidate;
            break;
        }
    }
    if (offset == OLED_PAGES) {
        return;
    }

    const uint64_t start_us = time_us_64();

    const uint8_t addr_cmds[7] = {
        0x00u,
        0x21u,
        0x00u,
        (uint8_t)(OLED_WIDTH - 1u),
        0x22u,
        page,
        page,
    };
    const int cmd_rc = i2c_write_timeout_us(
        OLED_I2C_PORT,
        OLED_I2C_ADDR,
        addr_cmds,
        sizeof(addr_cmds),
        false,
        OLED_CMD_TIMEOUT_US);

    if (cmd_rc == (int)sizeof(addr_cmds)) {
        page_packet[0] = 0x40u;
        memcpy(&page_packet[1], &framebuffer[page * OLED_WIDTH], OLED_WIDTH);
        const int data_rc = i2c_write_timeout_us(
            OLED_I2C_PORT,
            OLED_I2C_ADDR,
            page_packet,
            sizeof(page_packet),
            false,
            OLED_DATA_TIMEOUT_US);
        if (data_rc == (int)sizeof(page_packet)) {
            dirty_pages &= (uint8_t)~(1u << page);
        } else {
            oled_present = false;
            dirty_pages = 0u;
            usb_device_logf("WARNING: OLED data write failed (rc=%d); disabling OLED flush\r\n", data_rc);
        }
    } else {
        oled_present = false;
        dirty_pages = 0u;
        usb_device_logf("WARNING: OLED cmd write failed (rc=%d); disabling OLED flush\r\n", cmd_rc);
    }

    next_flush_page = (uint8_t)((page + 1u) % OLED_PAGES);

    const uint32_t elapsed_us = (uint32_t)(time_us_64() - start_us);
    if (elapsed_us > flush_max_us) {
        flush_max_us = elapsed_us;
    }
}

uint32_t oled_get_flush_max_us(void)
{
    return flush_max_us;
}
