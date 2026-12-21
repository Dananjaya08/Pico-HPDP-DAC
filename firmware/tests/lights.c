// Host test with simulated buttons and display. Link oled_ui.c and peq.c.
#include "oled_ui.h"
#include "oled.h"
#include "buttons.h"
#include "peq.h"
#include "usb_device.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>

static bool on=true, held, menu, editor;
static unsigned volume, contrast, displayed_bits;
static uint8_t input_bits;
static bool balance_screen;
static uint64_t now;
bool oled_is_present(void){return true;}
bool oled_set_contrast(uint8_t c){contrast=c;return true;}
bool oled_set_power(bool b){on=b;return true;}
void oled_clear(void){menu=editor=balance_screen=false;displayed_bits=0;}
void oled_fill_rect(int x,int y,int w,int h,bool b){}
void oled_draw_text(int x,int y,const char *s,uint8_t scale,bool inv){
    if(!strcmp(s,"16 BIT")) displayed_bits=16;
    if(!strcmp(s,"24 BIT")) displayed_bits=24;
    if(!strcmp(s,"CHANNEL BALANCE")) balance_screen=true;
    if(!strcmp(s,"LIGHTS")) menu=true;
    if(!strncmp(s,"BAND ",5)) editor=true;
}
bool button_is_pressed(button_id_t id){return id==BTN_OK && held;}
bool usb_device_volume_step(bool up){volume++;return true;}
uint8_t usb_device_pcm_bits(void){return input_bits;}
static void press(button_id_t id, unsigned duration){
    held=id==BTN_OK;
    oled_ui_update(now+=60000,1u<<id);
    oled_ui_update(now+=duration,0);
    held=false;
    oled_ui_update(now+=60000,0);
}
#define TAP(id) press(id,60000)
int main(void){
    peq_init(48000);
    oled_ui_init();
    const uint8_t formats[] = {24,16,0,16,24};
    for (unsigned i=0; i<sizeof(formats); ++i) {
        input_bits=formats[i];
        oled_ui_update(now+=60000,0);
        assert(displayed_bits==input_bits);
    }
    assert(oled_ui_led_percent()==2);
    TAP(BTN_OK);
    assert(editor);
    for (int i=0;i<7;++i) TAP(BTN_OK);
    assert(balance_screen && peq_get_balance()==100);
    TAP(BTN_DOWN);
    assert(peq_get_balance()==99 && !volume);
    TAP(BTN_UP);
    assert(peq_get_balance()==100 && !volume);
    TAP(BTN_BACK);
    assert(!editor);
    press(BTN_OK,850000);
    assert(menu);
    TAP(BTN_OK);
    assert(oled_ui_led_percent()==0);
    TAP(BTN_DOWN);
    TAP(BTN_OK);
    assert(contrast==0x50);
    TAP(BTN_DOWN);
    TAP(BTN_OK);
    assert(!on);
    TAP(BTN_UP);
    assert(on && !menu && !volume);
    TAP(BTN_UP);
    assert(volume==1);
    press(BTN_OK,850000);
    TAP(BTN_UP);
    TAP(BTN_OK);
    assert(!on);
    press(BTN_OK,900000);
    assert(on && !editor && !menu && peq_get_enabled());
    assert(oled_ui_led_percent()==0);
    puts("Lights and wake controls passed");
}
