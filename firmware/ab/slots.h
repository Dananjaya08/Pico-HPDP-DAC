// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// Flash offsets. Metadata occupies a separate erase sector immediately
// before each ROM launch window. The top 64 KiB belong to presets.
enum { AB_FIRST=0x100000, AB_WINDOW=0x200000, AB_MAX=256*1024,
       AB_SECTOR=4096, AB_PAGE=256, AB_NONE=2, AB_ENTER=0x48445055,
       AB_TRIAL=0x54525930, AB_ACCEPT=0x41434b30, AB_NORMAL=0x52554e30 };
static inline uint32_t ab_base(unsigned slot) { return AB_FIRST + slot * AB_WINDOW; }
static inline uint32_t ab_meta(unsigned slot) { return ab_base(slot) - AB_SECTOR; }

typedef struct {
    char magic[8];
    uint32_t size, crc;
    char git[12];
    uint32_t header_crc;
} ab_package;
_Static_assert(sizeof(ab_package)==32, "Package format");
typedef struct {
    ab_package pkg;
    uint32_t generation, slot, crc;
} ab_record;
typedef struct { unsigned good, trial; uint32_t generation; } ab_choice;

static inline uint32_t ab_crc(const void *p, unsigned len)
{
    const uint8_t *bytes = p;
    uint32_t c = UINT32_MAX;
    while (len--) {
        c ^= *bytes++;
        for (int i=0;i<8;i++) c = (c>>1) ^ ((0u-(c&1u)) & 0xedb88320u);
    }
    return ~c;
}

static inline bool ab_valid(const ab_package *p)
{
    return !memcmp(p->magic,"HPDPAB01",8) && p->size >= 4096 &&
           p->size <= AB_MAX && !(p->size & 3u) &&
           p->header_crc == ab_crc(p,28);
}

static inline bool ab_blank(const uint8_t *p)
{
    for (unsigned i=0;i<AB_PAGE;i++) if (p[i]!=255) return false;
    return true;
}

// A torn attempt is treated as spent. Confirmation repeats the complete
// record and is accepted only if it matches the validated manifest.
static inline ab_choice ab_scan(const uint8_t *flash)
{
    ab_choice result = {AB_NONE, AB_NONE, 0};
    uint32_t newest = 0;
    for (unsigned i=0;i<2;i++) {
        const uint8_t *m = flash+ab_meta(i);
        ab_record rec;
        memcpy(&rec,m,sizeof rec);
        if (rec.slot!=i || !rec.generation || rec.crc!=ab_crc(&rec,sizeof rec-4) ||
            !ab_valid(&rec.pkg) || rec.pkg.crc!=ab_crc(flash+ab_base(i),rec.pkg.size)) continue;
        if (!memcmp(m,m+AB_PAGE,sizeof rec) && !memcmp(m,m+2*AB_PAGE,sizeof rec)) {
            if (rec.generation>result.generation) {
                result.good=i;
                result.generation=rec.generation;
            }
        } else if (ab_blank(m+AB_PAGE) && ab_blank(m+2*AB_PAGE) && rec.generation>newest) {
            result.trial=i;
            newest=rec.generation;
        }
    }
    if (newest<=result.generation) result.trial=AB_NONE;
    return result;
}

// All writes take fixed offsets derived from the selected slot. No host
// packet supplies a flash address. Backend also verifies readback.
bool ab_erase(uint32_t offset, unsigned size);
bool ab_program(uint32_t offset, const uint8_t *data, unsigned size);

static inline bool ab_install(ab_choice current, const ab_package *p, const uint8_t *image)
{
    if (!ab_valid(p) || p->crc != ab_crc(image,p->size) || current.generation==UINT32_MAX)
        return false;
    const unsigned slot = current.good==0 ? 1 : 0;
    const uint32_t m = ab_meta(slot), base=ab_base(slot);
    if (!ab_erase(m,AB_SECTOR)) return false;
    static uint8_t tail[AB_SECTOR];
    for (unsigned i=0;i<p->size;i+=AB_SECTOR) {
        const uint8_t *data = image+i;
        if (p->size-i < AB_SECTOR) {
            memset(tail,255,sizeof tail);
            memcpy(tail,data,p->size-i);
            data=tail;
        }
        if (!ab_erase(base+i,AB_SECTOR) || !ab_program(base+i,data,AB_SECTOR)) return false;
    }
    ab_record rec = {*p,current.generation+1,slot,0};
    rec.crc=ab_crc(&rec,sizeof rec-4);
    uint8_t page[AB_PAGE];
    memset(page,255,sizeof page);
    memcpy(page,&rec,sizeof rec);
    return ab_program(m,page,sizeof page);
}
