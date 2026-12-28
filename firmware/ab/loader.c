// SPDX-License-Identifier: GPL-3.0-only
#include "slots.h"
#include "pico/stdlib.h"
#include "pico/bootrom.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "hardware/structs/watchdog.h"
#include "tusb.h"

_Static_assert(PICO_FLASH_SIZE_BYTES==0x1000000, "16 MiB board only");
static const uint8_t *const flash=(const uint8_t *)XIP_BASE;
static ab_choice current;
static uint8_t image[AB_MAX] __attribute__((aligned(4)));
static ab_package package;
static unsigned received;
static bool receiving, pending, rebooting;
static uint8_t response[64];

static bool writable(uint32_t off, unsigned len)
{
    for (unsigned i=0;i<2;i++) {
        if (i==current.good) continue;
        if (off>=ab_meta(i) && off<ab_base(i)+AB_MAX && len<=ab_base(i)+AB_MAX-off)
            return true;
    }
    return false;
}

bool ab_erase(uint32_t off, unsigned len)
{
    if (!writable(off,len)) return false;
    uint32_t irq=save_and_disable_interrupts();
    flash_range_erase(off,len);
    restore_interrupts(irq);
    for (unsigned i=0;i<len;i++) if (flash[off+i]!=255) return false;
    return true;
}

bool ab_program(uint32_t off, const uint8_t *data, unsigned len)
{
    if (!writable(off,len)) return false;
    uint32_t irq=save_and_disable_interrupts();
    flash_range_program(off,data,len);
    restore_interrupts(irq);
    return !memcmp(flash+off,data,len);
}

static void mark(unsigned slot, unsigned page)
{
    uint8_t copy[AB_PAGE];
    memcpy(copy,flash+ab_meta(slot),sizeof copy);
    if (!ab_program(ab_meta(slot)+page*AB_PAGE,copy,sizeof copy)) {
        watchdog_reboot(0,0,0);
        while (true) tight_loop_contents();
    }
}

static void launch(unsigned slot, bool trial)
{
    if (slot>=2) return;
    const uint32_t m=ab_meta(slot);
    ab_record record;
    memcpy(&record,flash+m,sizeof record);
    if (trial) {
        // Spend the one trial before jumping, including on cold power loss.
        mark(slot,1);
        watchdog_enable(8000,false);
    }
    watchdog_hw->scratch[0]=(trial?AB_TRIAL:AB_NORMAL)+slot;
    watchdog_hw->scratch[1]=record.crc;
    watchdog_hw->scratch[2]=record.pkg.crc;
    // Reuse the upload buffer as the ROM's aligned work area on boot.
    rom_chain_image(image,4096,XIP_BASE+ab_base(slot),AB_MAX);
    watchdog_hw->scratch[0]=0;
    if (trial) {
        watchdog_reboot(0,0,0);
        while (true) tight_loop_contents();
    }
}

static const tusb_desc_device_t desc={
    .bLength=sizeof(tusb_desc_device_t), .bDescriptorType=TUSB_DESC_DEVICE,
    .bcdUSB=0x0200, .bMaxPacketSize0=64, .idVendor=0xcafe, .idProduct=0xdacd,
    .bcdDevice=0x0100, .iProduct=1, .bNumConfigurations=1
};
static const uint8_t hid[]={TUD_HID_REPORT_DESC_GENERIC_INOUT(64)};
static const uint8_t config[]={
    TUD_CONFIG_DESCRIPTOR(1,1,0,TUD_CONFIG_DESC_LEN+TUD_HID_INOUT_DESC_LEN,0,100),
    TUD_HID_INOUT_DESCRIPTOR(0,0,HID_ITF_PROTOCOL_NONE,sizeof hid,1,0x81,64,1)
};
const uint8_t *tud_descriptor_device_cb(void) { return (const uint8_t *)&desc; }
const uint8_t *tud_descriptor_configuration_cb(uint8_t i) { (void)i; return config; }
const uint8_t *tud_hid_descriptor_report_cb(uint8_t i) { (void)i; return hid; }
const uint16_t *tud_descriptor_string_cb(uint8_t i,uint16_t lang)
{
    (void)lang;
    static const uint16_t languages[]={0x0304,0x0409};
    static const char name[]="Pico HPDP DAC Updater";
    static uint16_t str[sizeof name];
    if (!i) return languages;
    if (i!=1) return NULL;
    str[0]=0x0300+sizeof str;
    for (unsigned j=1;j<sizeof name;j++) str[j]=name[j-1];
    return str;
}
uint16_t tud_hid_get_report_cb(uint8_t i,uint8_t id,hid_report_type_t type,uint8_t *buf,uint16_t n)
{
    (void)i; (void)id; (void)type; (void)buf; (void)n;
    return 0;
}

void tud_umount_cb(void) { receiving=false; pending=false; }
void tud_hid_set_report_cb(uint8_t i,uint8_t id,hid_report_type_t type,const uint8_t *buf,uint16_t n)
{
    if (i || id || type!=HID_REPORT_TYPE_OUTPUT || n!=64 || pending || rebooting || buf[0]!=0xab) return;
    uint8_t cmd=buf[1], len=buf[3];
    uint32_t offset;
    memcpy(&offset,buf+4,4);
    memset(response,0,sizeof response);
    response[0]=0xab; response[1]=cmd; response[2]=buf[2]; response[3]=1;
    pending=true;
    switch(cmd) {
    case 1:
        memcpy(response+8,"HPDPAB01",8);
        response[16]=current.good;
        break;
    case 2:
        receiving=false;
        if (len!=sizeof package || offset) return;
        memcpy(&package,buf+8,sizeof package);
        if (!ab_valid(&package)) return;
        received=0;
        receiving=true;
        break;
    case 3:
        if (!receiving || !len || len>56 || offset!=received || len>package.size-received) return;
        memcpy(image+received,buf+8,len);
        received+=len;
        break;
    case 4:
        if (!receiving || offset!=package.size || received!=offset || len) return;
        receiving=false;
        if (!ab_install(current,&package,image)) return;
        rebooting=true;
        break;
    case 5:
        if (current.good>=2 || len || offset) return;
        rebooting=true;
        break;
    default: return;
    }
    response[3]=0;
    memcpy(response+4,&received,4);
}

int main(void)
{
    uint32_t reason=watchdog_hw->scratch[0];
    watchdog_hw->scratch[0]=0;
    watchdog_disable();
    gpio_init(13);
    gpio_pull_up(13);
    sleep_ms(5);
    current=ab_scan(flash);
    for (unsigned slot=0;slot<2;slot++) {
        if (reason!=AB_ACCEPT+slot || current.good==slot) continue;
        const uint8_t *m=flash+ab_meta(slot);
        ab_record rec;
        memcpy(&rec,m,sizeof rec);
        if (rec.crc==watchdog_hw->scratch[1] && rec.slot==slot &&
            rec.crc==ab_crc(&rec,sizeof rec-4) && ab_valid(&rec.pkg) &&
            rec.pkg.crc==ab_crc(flash+ab_base(slot),rec.pkg.size) &&
            !memcmp(m,m+AB_PAGE,sizeof rec) && ab_blank(m+2*AB_PAGE)) {
            mark(slot,2);
            current=ab_scan(flash);
        }
    }
    if (reason!=AB_ENTER && gpio_get(13)) {
        launch(current.trial,true);
        launch(current.good,false);
    }
    const tusb_rhport_init_t init={.role=TUSB_ROLE_DEVICE,.speed=TUSB_SPEED_AUTO};
    tusb_init(0,&init);
    for (;;) {
        tud_task();
        if (pending && tud_hid_ready() && tud_hid_report(0,response,64)) pending=false;
        if (rebooting) {
            uint32_t start=time_us_32();
            while (time_us_32()-start<200000u) tud_task();
            tud_disconnect();
            sleep_ms(200);
            watchdog_reboot(0,0,0);
            while (true) tight_loop_contents();
        }
    }
}
