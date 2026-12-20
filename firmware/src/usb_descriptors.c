#include <string.h>

#include "tusb.h"
#include "usb_descriptors.h"
#include "usb_ids.h"

#define USB_CONFIG_TOTAL_LEN \
    (TUD_CONFIG_DESC_LEN + UAC2_PLAYBACK_DESC_LEN + TUD_CDC_DESC_LEN + TUD_HID_INOUT_DESC_LEN + TUD_HID_DESC_LEN)

enum {
    STRING_INDEX_LANGUAGE = 0,
    STRING_INDEX_MANUFACTURER,
    STRING_INDEX_PRODUCT,
    STRING_INDEX_SERIAL,
    STRING_INDEX_CDC,
    STRING_INDEX_HID,
};

static uint8_t const hid_report_descriptor[] = {
    0x06, 0x00, 0xFF,       /* Usage Page (Vendor 0xFF00) */
    0x09, 0x01,             /* Usage (1) */
    0xA1, 0x01,             /* Collection (Application) */
    0x15, 0x00,             /* Logical Minimum (0) */
    0x26, 0xFF, 0x00,       /* Logical Maximum (255) */
    0x75, 0x08,             /* Report Size (8 bits) */
    0x95, 0x40,             /* Report Count (64 bytes) */
    0x09, 0x02,
    0x81, 0x02,             /* Input (Data, Variable, Absolute) */
    0x09, 0x03,
    0x91, 0x02,             /* Output (Data, Variable, Absolute) */
    0xC0                    /* End Collection */
};

static uint8_t const consumer_report_descriptor[] = {
    TUD_HID_REPORT_DESC_CONSUMER()
};

static tusb_desc_device_t const device_descriptor = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID_DEV,
    .idProduct = USB_PID_DEV,
    .bcdDevice = 0x0101,
    .iManufacturer = STRING_INDEX_MANUFACTURER,
    .iProduct = STRING_INDEX_PRODUCT,
    .iSerialNumber = STRING_INDEX_SERIAL,
    .bNumConfigurations = 1,
};

static uint8_t const configuration_descriptor[] = {
    TUD_CONFIG_DESCRIPTOR(
        1,
        ITF_NUM_TOTAL,
        0,
        USB_CONFIG_TOTAL_LEN,
        0x00,
        100),
    UAC2_PLAYBACK_DESCRIPTOR(),
    TUD_CDC_DESCRIPTOR(
        ITF_NUM_CDC,
        STRING_INDEX_CDC,
        0x83,
        8,
        0x04,
        0x84,
        64),
    TUD_HID_INOUT_DESCRIPTOR(
        ITF_NUM_HID,
        STRING_INDEX_HID,
        HID_ITF_PROTOCOL_NONE,
        sizeof(hid_report_descriptor),
        0x02,
        0x82,
        64,
        1),
    TUD_HID_DESCRIPTOR(
        ITF_NUM_CONSUMER, 0, HID_ITF_PROTOCOL_NONE,
        sizeof(consumer_report_descriptor), 0x85, 2, 4),
};

_Static_assert(
    sizeof(configuration_descriptor) == USB_CONFIG_TOTAL_LEN,
    "USB configuration descriptor length mismatch");

static char const * const string_descriptors[] = {
    "",
    "Pico DAC",
    "Pico DAC USB audio development",
    "PICO-DAC-LOCAL",
    "Pico DAC CDC",
    "Pico DAC PEQ HID",
};

static uint16_t string_descriptor_buffer[32];

uint8_t const *tud_descriptor_device_cb(void)
{
    return (uint8_t const *)&device_descriptor;
}

uint8_t const *tud_descriptor_configuration_cb(uint8_t index)
{
    return index == 0 ? configuration_descriptor : NULL;
}

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    (void)langid;

    size_t char_count;
    if (index == STRING_INDEX_LANGUAGE) {
        string_descriptor_buffer[1] = 0x0409;
        char_count = 1;
    } else {
        if (index >= sizeof(string_descriptors) / sizeof(string_descriptors[0])) {
            return NULL;
        }

        const char *string = string_descriptors[index];
        char_count = strlen(string);
        if (char_count > (sizeof(string_descriptor_buffer) / sizeof(string_descriptor_buffer[0])) - 1) {
            char_count = (sizeof(string_descriptor_buffer) / sizeof(string_descriptor_buffer[0])) - 1;
        }

        for (size_t i = 0; i < char_count; ++i) {
            string_descriptor_buffer[i + 1] = (uint8_t)string[i];
        }
    }

    string_descriptor_buffer[0] =
        (uint16_t)((TUSB_DESC_STRING << 8) | (2 * char_count + 2));
    return string_descriptor_buffer;
}

uint8_t const *tud_hid_descriptor_report_cb(uint8_t instance)
{
    if (instance == 0u) return hid_report_descriptor;
    return instance == 1u ? consumer_report_descriptor : NULL;
}
