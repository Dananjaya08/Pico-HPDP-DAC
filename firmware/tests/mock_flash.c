#include <assert.h>
#include <string.h>
#include "presets.h"

_Alignas(16) unsigned char flash[16][4096];
unsigned writes;
bool interrupted;
const void *preset_read_sector(unsigned i) { assert(i<16); return flash[i]; }
bool preset_write_sector(unsigned i,const void *p,unsigned size)
{
    assert(i<16 && size<=4096 && size%256==0);
    memset(flash[i],255,4096);
    memcpy(flash[i],p,interrupted?256:size);
    ++writes;
    return !interrupted;
}
