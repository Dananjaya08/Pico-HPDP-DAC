#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "peq.h"
#include "limiter.h"
#include "presets.h"
extern unsigned char flash[16][4096];
extern unsigned writes;
extern bool interrupted;

static void boot(void)
{
    peq_init(96000);
    presets_init();
    peq_publish_core0();
    peq_begin_block();
}

static void flush(void)
{
    presets_poll(1,false);
    presets_poll(1000001,false);
}

int main(void)
{
    memset(flash,255,sizeof flash);
    boot();
    assert(!presets_flags() && !presets_active() && limiter_get_enabled());
    for(unsigned i=0;i<8;i++){
        assert(!presets_action(PRESET_SAVE,i,"Bad"));
        assert(!presets_action(PRESET_DELETE,i,NULL));
        assert(presets_action(PRESET_LOAD,i,NULL));
        assert(!(presets_flags()&PRESET_EDITED));
    }
    assert(!presets_action(PRESET_LOAD,8,NULL));
    assert(!presets_action(PRESET_SAVE,18,"No"));
    assert(!presets_action(PRESET_SAVE,8,"12345678901234567"));
    assert(!presets_action(PRESET_SAVE,8,""));
    assert(!presets_action(PRESET_SAVE,8,"x\n"));
    assert(!presets_action(PRESET_RENAME,9,"No"));
    peq_set_preamp(-87);
    peq_set_balance(124);
    peq_set_crossfeed(17);
    peq_set_width(120);
    peq_set_bass_steps(7);
    peq_set_enabled(false);
    limiter_set_enabled(false);
    peq_band_t b={PEQ_FILTER_LOW_SHELF,82.5f,-3.25f,0.83f,true};
    assert(peq_set_band(9,&b));
    assert(presets_flags()&PRESET_EDITED);
    assert(presets_action(PRESET_SAVE,8,"Test"));
    presets_set_lights(2,1);
    presets_poll(1,false);
    presets_poll(2000000,true);
    presets_poll(3000000,false);
    assert(!writes && presets_flags()==PRESET_PENDING);
    presets_poll(4000000,false);
    assert(writes==1 && !presets_flags());
    peq_set_preamp(50);
    presets_action(PRESET_RENAME,8,"Renamed");
    flush();
    boot();
    assert(!strcmp(presets_name(8),"Renamed") && presets_active()==8);
    assert(!presets_flags() && peq_get_preamp()==-87 && !limiter_get_enabled());
    assert(peq_get_balance()==124 && peq_get_crossfeed()==17 && peq_get_width()==120);
    assert(!peq_get_enabled() && peq_get_bass_steps()==7);
    assert(peq_get_band(9,&b) && b.frequency_hz==82.5f && b.type==PEQ_FILTER_LOW_SHELF);
    uint8_t led,screen;
    presets_lights(&led,&screen);
    assert(led==2 && screen==1);
    flash[1][400]^=1;
    boot();
    assert(!strcmp(presets_name(8),"Test"));
    interrupted=true;
    assert(presets_action(PRESET_DELETE,8,NULL));
    flush();
    assert(presets_flags()&PRESET_ERROR);
    interrupted=false;
    boot();
    assert(presets_active()==8 && !strcmp(presets_name(8),"Test"));
    for(int i=0;i<40;i++){
        assert(presets_action(PRESET_SAVE,8+i%10,"1234567890123456"));
        flush();
        boot();
        assert(presets_active()==8+i%10 && !presets_flags());
    }
    assert(presets_action(PRESET_DELETE,17,NULL));
    flush();
    boot();
    assert(!presets_active() && !*presets_name(17) && limiter_get_enabled());
    puts("Preset round trips, permissions, idle delay, corruption, interrupted save and rotation passed");
}
