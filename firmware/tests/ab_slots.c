// SPDX-License-Identifier: GPL-3.0-only
#include "../ab/slots.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static uint8_t memory[0x1000000], payload[AB_MAX];
static int failure=-1, writes;
static unsigned allowed;

static bool modify(uint32_t offset, const uint8_t *src, unsigned size)
{
    assert(offset>=ab_meta(allowed) && offset+size<=ab_base(allowed)+AB_MAX);
    bool interrupted = writes++ == failure;
    unsigned n = interrupted ? 13 : size;
    if (src) {
        for (unsigned i=0;i<n;i++) {
            assert(memory[offset+i]==255);
            memory[offset+i]=src[i];
        }
    } else memset(memory+offset,255,n);
    return !interrupted;
}

bool ab_erase(uint32_t offset, unsigned size) { return modify(offset,NULL,size); }
bool ab_program(uint32_t offset, const uint8_t *data, unsigned size) {
    return modify(offset,data,size);
}

static void stage(ab_package *pkg,unsigned slot)
{
    allowed=slot;
    writes=0;
    assert(ab_install(ab_scan(memory),pkg,payload));
    assert(ab_scan(memory).trial==slot);
}

static void mark(unsigned slot,unsigned page)
{
    assert(ab_program(ab_meta(slot)+page*AB_PAGE,memory+ab_meta(slot),AB_PAGE));
}

int main(int argc,char **argv)
{
    assert(argc==2);
    FILE *file=fopen(argv[1],"rb");
    assert(file);
    ab_package pkg;
    assert(fread(&pkg,sizeof pkg,1,file)==1 && ab_valid(&pkg));
    assert(fread(payload,pkg.size,1,file)==1 && fgetc(file)==EOF);
    fclose(file);
    memset(memory,255,sizeof memory);
    memset(memory,0x5a,0x10000);
    memset(memory+0xff0000,0x33,0x10000);
    assert(ab_scan(memory).good==AB_NONE);
    payload[0]^=1;
    assert(!ab_install(ab_scan(memory),&pkg,payload) && !writes);
    payload[0]^=1;
    ab_package invalid=pkg;
    invalid.size=AB_MAX+4;
    invalid.header_crc=ab_crc(&invalid,28);
    assert(!ab_valid(&invalid));
    invalid=pkg;
    invalid.magic[1]^=1;
    invalid.header_crc=ab_crc(&invalid,28);
    assert(!ab_valid(&invalid));
    stage(&pkg,0);
    int operations=writes;
    mark(0,1);
    assert(ab_scan(memory).good==AB_NONE && ab_scan(memory).trial==AB_NONE);
    mark(0,2);
    assert(ab_scan(memory).good==0);
    // Simulate torn writes to all sectors and to the manifest.
    allowed=1;
    for(int i=0;i<operations;i++) {
        writes=0;failure=i;
        assert(!ab_install(ab_scan(memory),&pkg,payload));
        assert(ab_scan(memory).good==0 && ab_scan(memory).trial==AB_NONE);
    }
    failure=-1;
    stage(&pkg,1);
    mark(1,1);
    assert(ab_scan(memory).good==0 && ab_scan(memory).trial==AB_NONE);
    failure=writes;
    assert(!ab_program(ab_meta(1)+2*AB_PAGE,memory+ab_meta(1),AB_PAGE));
    assert(ab_scan(memory).good==0 && ab_scan(memory).trial==AB_NONE);
    failure=-1;
    stage(&pkg,1);mark(1,1);mark(1,2);
    assert(ab_scan(memory).good==1);
    memory[ab_base(1)+150]^=1;
    assert(ab_scan(memory).good==0);
    memory[ab_base(1)+150]^=1;
    stage(&pkg,0);mark(0,1);mark(0,2);
    assert(ab_scan(memory).good==0 && ab_scan(memory).generation==3);
    for(unsigned i=0;i<0x10000;i++)
        assert(memory[i]==0x5a && memory[0xff0000+i]==0x33);
    printf("PASS A/B/A, %d interrupted writes, bad trial, torn confirmation, CRC, fallback and reserved areas\n",operations);
}
