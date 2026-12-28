// Simulated OLED, buttons and USB media key sink. Link mock_flash.c and DSP/preset sources.
#include "oled_ui.h"
#include "oled.h"
#include "buttons.h"
#include "peq.h"
#include "direct.h"
#include "presets.h"
#include "usb_device.h"
// Keep test assertions and the setup calls inside them in optimized builds.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <string.h>
#include <stdio.h>

static bool on=true, menu, editor, busy;
static uint8_t held;
static unsigned next_count, prev_count, media_attempts;
static media_key_t last_key;
static char notification[16];
static unsigned volume, contrast, displayed_bits;
static uint8_t input_bits;
static bool balance_screen, root, info, revision, tracks;
static uint64_t now;
bool oled_is_present(void){return true;}
bool oled_set_contrast(uint8_t c){contrast=c;return true;}
bool oled_set_power(bool b){on=b;return true;}
void oled_clear(void){root=info=revision=tracks=menu=editor=balance_screen=false;displayed_bits=0;}
void oled_fill_rect(int x,int y,int w,int h,bool b){}
void oled_draw_text(int x,int y,const char *s,uint8_t scale,bool inv){
    assert(y>=0 && y+8*scale<=64);
    if(!strcmp(s,"MENU")) root=true;
    if(!strcmp(s,"TRACKS")) tracks=true;
    if(!strncmp(s,"FW v",4)) info=true;
    if(!strncmp(s,"Git ",4)) revision=true;
    if(scale==2) snprintf(notification,sizeof notification,"%s",s);
    if(!strcmp(s,"16 BIT")) displayed_bits=16;
    if(!strcmp(s,"24 BIT")) displayed_bits=24;
    if(!strcmp(s,"CHANNEL BALANCE")) balance_screen=true;
    if(!strcmp(s,"LIGHTS")) menu=true;
    if(!strncmp(s,"BAND ",5)) editor=true;
}
bool button_is_pressed(button_id_t id){return (held & (1u<<id)) != 0;}
bool usb_device_media_key(media_key_t key){
    ++media_attempts;
    if(busy) return false;
    last_key=key;
    if(key==MEDIA_NEXT) ++next_count;
    else if(key==MEDIA_PREVIOUS) ++prev_count;
    else ++volume;
    return true;
}
uint8_t usb_device_pcm_bits(void){return input_bits;}
static void press(button_id_t id, unsigned duration){
    held=1u<<id;
    oled_ui_update(now+=60000,1u<<id);
    oled_ui_update(now+=duration,0);
    held=0;
    oled_ui_update(now+=60000,0);
}
#define TAP(id) press(id,60000)
int main(void){
    peq_init(48000);
    presets_init();
    oled_ui_init();
    const uint8_t formats[] = {24,16,0,16,24};
    for (unsigned i=0; i<sizeof(formats); ++i) {
        input_bits=formats[i];
        oled_ui_update(now+=60000,0);
        assert(displayed_bits==input_bits);
    }
    assert(oled_ui_led_percent()==2);
    press(BTN_OK,900000);
    assert(root && !editor && !menu);
    TAP(BTN_UP);
    TAP(BTN_OK);
    assert(info && revision);
    TAP(BTN_BACK);
    TAP(BTN_UP);
    TAP(BTN_OK);
    assert(presets_logging()==LOG_BOTH);
    TAP(BTN_OK);
    assert(presets_logging()==LOG_UART);
    TAP(BTN_DOWN);
    TAP(BTN_OK);
    assert(!presets_logging());
    TAP(BTN_OK);
    TAP(BTN_UP);
    TAP(BTN_OK);
    assert(presets_logging()==LOG_BOTH);
    TAP(BTN_BACK);
    TAP(BTN_DOWN);
    TAP(BTN_OK);
    assert(info && revision);
    TAP(BTN_BACK);
    assert(root);
    TAP(BTN_DOWN);
    TAP(BTN_DOWN);
    TAP(BTN_OK);
    assert(editor);
    for (int i=0;i<7;++i) TAP(BTN_OK);
    assert(balance_screen && peq_get_balance()==100);
    TAP(BTN_DOWN);
    assert(peq_get_balance()==99 && !volume);
    TAP(BTN_UP);
    assert(peq_get_balance()==100 && !volume);
    TAP(BTN_OK);
    TAP(BTN_UP);
    assert(peq_get_swap() && !volume);
    TAP(BTN_DOWN);
    assert(!peq_get_swap() && !volume);
    TAP(BTN_BACK);
    assert(root && !editor);
    for(int i=0;i<3;i++) TAP(BTN_DOWN);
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
    press(BTN_UP,1200000);
    assert(on && !menu && !volume && !media_attempts);
    TAP(BTN_UP);
    assert(volume==1 && last_key==MEDIA_VOLUME_UP);
    TAP(BTN_DOWN);
    assert(volume==2 && last_key==MEDIA_VOLUME_DOWN);
    held=1u<<BTN_UP;
    oled_ui_update(now+=60000,held);
    oled_ui_update(now+=799999,0);
    assert(media_attempts==2);
    oled_ui_update(++now,0);
    assert(next_count==1 && volume==2);
    oled_ui_update(now+=1500000,0);
    held=0;
    oled_ui_update(now+=60000,0);
    assert(media_attempts==3);
    press(BTN_DOWN,900000);
    assert(prev_count==1 && volume==2 && !strcmp(notification,"PREV TRACK"));
    TAP(BTN_OK);
    for(int i=0;i<3;i++) TAP(BTN_DOWN);
    TAP(BTN_OK);
    assert(tracks);
    press(BTN_UP,1500000);
    TAP(BTN_DOWN);
    assert(next_count==2 && prev_count==2 && volume==2);
    TAP(BTN_BACK);
    TAP(BTN_BACK);
    busy=true;
    TAP(BTN_UP);
    assert(!strcmp(notification,"USB BUSY") && next_count==2);
    busy=false;
    held=(1u<<BTN_UP)|(1u<<BTN_DOWN);
    oled_ui_update(now+=60000,held);
    oled_ui_update(now+=900000,0);
    held=0;
    oled_ui_update(now+=60000,0);
    assert(media_attempts==7);
    TAP(BTN_OK);
    TAP(BTN_UP);
    TAP(BTN_UP);
    TAP(BTN_UP);
    TAP(BTN_OK);
    assert(menu);
    TAP(BTN_UP);
    TAP(BTN_OK);
    assert(!on);
    press(BTN_OK,900000);
    assert(on && !editor && !menu && peq_get_enabled());
    assert(oled_ui_led_percent()==0);
    TAP(BTN_OK); TAP(BTN_OK);
    TAP(BTN_DOWN);
    TAP(BTN_OK);
    assert(presets_active()==1 && peq_get_enabled());
    peq_set_balance(90);
    TAP(BTN_OK); TAP(BTN_OK);
    for(int i=0;i<7;i++) TAP(BTN_DOWN);
    TAP(BTN_OK);
    assert(presets_active()==8 && !strcmp(presets_name(8),"Custom 01"));
    TAP(BTN_OK); TAP(BTN_OK);
    TAP(BTN_DOWN);
    TAP(BTN_OK);
    TAP(BTN_BACK);
    TAP(BTN_BACK);
    assert(presets_active()==8 && root);
    TAP(BTN_BACK);
    press(BTN_BACK,850000);
    assert(!peq_get_enabled());
    assert(media_attempts==7);
    TAP(BTN_OK);
    TAP(BTN_DOWN); TAP(BTN_DOWN);
    TAP(BTN_OK);
    assert(!direct_status());
    TAP(BTN_BACK);
    assert(root && !direct_status());
    TAP(BTN_OK);
    TAP(BTN_OK);
    assert(direct_status()==1);
    TAP(BTN_OK);
    TAP(BTN_DOWN); TAP(BTN_DOWN);
    TAP(BTN_OK);
    TAP(BTN_OK);
    assert(!direct_status() && presets_active()==8 && !peq_get_enabled());
    puts("Menu, Info, PEQ, volume, tracks, lights, presets, Direct and wake passed");
}
