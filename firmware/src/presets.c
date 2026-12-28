// SPDX-License-Identifier: GPL-3.0-only
#include "presets.h"
#include "peq.h"
#include "limiter.h"
#include <math.h>
#include <stdatomic.h>
#include <string.h>

// Little-endian v1. One page per slot with capacity for 15 bands.
typedef struct {
    float hz;
    int16_t gain100;
    uint16_t q1000;
    uint8_t type, enabled, reserved[2];
} band_t;
typedef struct {
    uint8_t count, enabled, width, feed, bass, balance, limiter, reserved;
    int16_t preamp;
    uint16_t pad;
    band_t bands[15];
} sound_t;
typedef struct {
    char name[17];
    uint8_t reserved[47];
    sound_t sound;
} slot_t;
typedef struct {
    uint32_t crc, magic, version, sequence;
    uint8_t active, led, display, disabled_logs, reserved[236];
    slot_t users[USER_COUNT];
} bank_t;
_Static_assert(sizeof(slot_t) == 256 && sizeof(bank_t) == 2816, "Preset layout changed");
_Static_assert(PEQ_BAND_COUNT == 10, "Migrate v1 banks before adding more bands");
#define MAGIC 0x31504448u

static bank_t bank;
static sound_t original;
static unsigned sector;
static uint8_t revision, storage;
static uint64_t due;
static bool blocked;
// Only Core 0 edits bank. The worker owns snapshot from READY through completion.
enum writer_state { IDLE, READY, VERIFIED, FAILED };
static atomic_uint writer;
static bank_t snapshot;
static unsigned destination;
static bool changed;
_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "Audio worker needs lock-free status");
static const char *const names[FACTORY_COUNT] = {
    "Flat", "Bass Boost", "Vocal", "Treble Boost", "V-Shape", "Warm", "Acoustic", "Gaming"
};
// Peak gains in dB, from 31.25 Hz to 16 kHz. Reserve preamp headroom.
static const int8_t curves[FACTORY_COUNT][PEQ_BAND_COUNT] = {
    {0}, {3,4,3,1,0,0,0,0,0,0}, {-2,-2,-1,0,1,2,2,1,0,0},
    {0,0,0,0,0,0,1,2,3,2}, {3,3,2,0,-1,-2,-1,1,3,2},
    {1,2,2,1,0,0,0,-1,-2,-2}, {0,0,1,0,-1,1,2,1,1,0},
    {-3,-2,-1,0,0,1,3,2,1,0}
};

static uint32_t checksum(const bank_t *b)
{
    const uint8_t *p = (const uint8_t *)b;
    uint32_t crc = ~0u;
    for (unsigned i = 4; i < sizeof *b; ++i) {
        crc ^= p[i];
        for (unsigned j = 0; j < 8; ++j)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
    }
    return ~crc;
}

static bool valid_name(const char *s)
{
    if (!s || !*s || *s == ' ') return false;
    for (unsigned i = 0; i <= NAME_LEN; ++i) {
        if (!s[i]) return true;
        if (s[i] < 32 || s[i] > 126) return false;
    }
    return false;
}

static bool valid_bank(const bank_t *b)
{
    if (b->magic != MAGIC || b->version != 1 || b->crc != checksum(b) ||
        b->active >= PRESET_COUNT || b->led > 3 || b->display > 3) return false;
    for (unsigned j = 0; j < USER_COUNT; ++j) {
        const slot_t *slot = &b->users[j];
        if (!slot->name[0]) {
            if (b->active == j + FACTORY_COUNT) return false;
            continue;
        }
        const sound_t *s = &slot->sound;
        if (!valid_name(slot->name) || s->count != PEQ_BAND_COUNT ||
            s->enabled > 1 || s->limiter > 1 || s->feed > 30 || s->width > 150 ||
            s->balance > 200 || s->bass > 12 || s->preamp < -240 || s->preamp > 120) return false;
        for (unsigned i = 0; i < s->count; ++i) {
            const band_t *p = &s->bands[i];
            if (!(p->hz >= 20 && p->hz < 44100.0f * 0.49f) ||
                p->type > PEQ_FILTER_ALL_PASS || p->enabled > 1 ||
                p->gain100 < -1200 || p->gain100 > 1200 ||
                p->q1000 < 300 || p->q1000 > 10000) return false;
        }
    }
    return true;
}

static void capture(sound_t *s)
{
    *s = (sound_t){.count=PEQ_BAND_COUNT, .enabled=peq_get_enabled(),
        .width=peq_get_width(), .feed=peq_get_crossfeed(), .bass=peq_get_bass_steps(),
        .balance=peq_get_balance(), .preamp=peq_get_preamp(), .limiter=limiter_get_enabled()};
    for (unsigned i=0; i<PEQ_BAND_COUNT; ++i) {
        peq_band_t b;
        peq_get_band(i, &b);
        s->bands[i] = (band_t){b.frequency_hz, lroundf(b.gain_db*100),
                               lroundf(b.q*1000), b.type, b.enabled, {0}};
    }
}

static void recall(unsigned id)
{
    if (id < FACTORY_COUNT) {
        static const int16_t trims[] = {0,-70,-40,-50,-60,-40,-40,-50};
        original = (sound_t){.count=PEQ_BAND_COUNT, .enabled=1, .width=100,
                            .balance=100, .limiter=1, .preamp=trims[id]};
        for (unsigned i=0; i<PEQ_BAND_COUNT; ++i)
            original.bands[i] = (band_t){31.25f*(1u<<i), curves[id][i]*100,
                                        1000, PEQ_FILTER_PEAK, 1, {0}};
    } else original = bank.users[id-FACTORY_COUNT].sound;
    for (unsigned i=0; i<PEQ_BAND_COUNT; ++i) {
        const band_t *p = &original.bands[i];
        const peq_band_t b = {p->type,p->hz,p->gain100/100.0f,p->q1000/1000.0f,p->enabled};
        peq_set_band(i,&b);
    }
    peq_set_preamp(original.preamp);
    peq_set_width(original.width);
    peq_set_balance(original.balance);
    peq_set_bass_steps(original.bass);
    peq_set_crossfeed(original.feed);
    peq_set_enabled(original.enabled);
    limiter_set_enabled(original.limiter);
    bank.active = id;
}

void presets_init(void)
{
    memset(&bank,0,sizeof bank);
    bank.magic=MAGIC;
    bank.version=1;
    bank.led=1;
    bank.display=3;
    sector = 15;
    blocked = false;
    bool found = false;
    for (unsigned i=0; i<16; ++i) {
        const bank_t *b = preset_read_sector(i);
        if (b->magic == MAGIC && b->version != 1 && b->version != UINT32_MAX) blocked = true;
        if (valid_bank(b) && (!found || (int32_t)(b->sequence-bank.sequence)>0)) {
            sector=i;
            bank=*b;
            found=true;
        }
    }
    atomic_init(&writer, IDLE);
    changed=false;
    revision=0;
    storage=blocked ? PRESET_ERROR : 0;
    due=0;
    recall(bank.active);
}

static void queue_write(void)
{
    storage = blocked ? PRESET_ERROR : PRESET_PENDING;
    changed = !blocked;
    due = 0;
}

enum preset_event presets_poll(uint64_t now)
{
    if (storage != PRESET_PENDING) return SAVE_NONE;
    if (changed && !due) due = now + 1000000u;
    unsigned state = atomic_load_explicit(&writer, memory_order_acquire);
    if (state == READY) return SAVE_NONE;
    if (state == VERIFIED || state == FAILED) {
        atomic_store_explicit(&writer, IDLE, memory_order_relaxed);
        if (state == VERIFIED) sector = destination;
        // An edit during erase/program needs its own bank, even after a failure.
        if (!changed) storage = state == VERIFIED ? 0 : PRESET_ERROR;
        return state == VERIFIED ? SAVE_VERIFIED : SAVE_FAILED;
    }
    if (!changed || now < due) return SAVE_NONE;
    destination = (sector + 1u) % 16;
    ++bank.sequence;
    snapshot = bank;
    changed = false;
    atomic_store_explicit(&writer, READY, memory_order_release);
    return SAVE_STARTED;
}

void presets_worker_core1(void)
{
    if (atomic_load_explicit(&writer, memory_order_acquire) != READY) return;
    snapshot.crc = checksum(&snapshot);
    bool ok = preset_write_sector(destination, &snapshot, sizeof snapshot);
    atomic_store_explicit(&writer, ok ? VERIFIED : FAILED, memory_order_release);
}

uint8_t presets_active(void) { return bank.active; }
uint8_t presets_revision(void) { return revision; }
const char *presets_name(unsigned id)
{
    if (id>=PRESET_COUNT) return "";
    return id<FACTORY_COUNT ? names[id] : bank.users[id-FACTORY_COUNT].name;
}

uint8_t presets_flags(void)
{
    sound_t live;
    capture(&live);
    return storage | (memcmp(&original,&live,sizeof live) ? PRESET_EDITED : 0);
}

bool presets_action(unsigned op, unsigned id, const char *name)
{
    if (id>=PRESET_COUNT) return false;
    if (op == PRESET_LOAD) {
        if (!*presets_name(id)) return false;
        if (id!=bank.active || storage==PRESET_ERROR) queue_write();
        recall(id);
    } else {
        if (id<FACTORY_COUNT || blocked) return false;
        slot_t *slot=&bank.users[id-FACTORY_COUNT];
        if (op==PRESET_DELETE) {
            if (!slot->name[0]) return false;
            *slot=(slot_t){0};
            if (id==bank.active) recall(0);
        } else {
            if (op!=PRESET_SAVE && op!=PRESET_RENAME) return false;
            if (op==PRESET_RENAME && !slot->name[0]) return false;
            if (!valid_name(name)) return false;
            if (name!=slot->name) {
                memset(slot->name,0,sizeof slot->name);
                memcpy(slot->name,name,strlen(name));
            }
            if (op==PRESET_SAVE) {
                capture(&original);
                slot->sound=original;
                bank.active=id;
            }
        }
        queue_write();
    }
    ++revision;
    return true;
}

// Version 1 reserved this zero-filled byte. Old banks keep both outputs.
uint8_t presets_logging(void)
{
    return LOG_BOTH & ~bank.disabled_logs;
}

void presets_set_logging(uint8_t mask)
{
    if (mask > LOG_BOTH || mask == presets_logging()) return;
    bank.disabled_logs = LOG_BOTH ^ mask;
    queue_write();
}

void presets_lights(uint8_t *led,uint8_t *display)
{
    *led=bank.led;
    *display=bank.display;
}

void presets_set_lights(uint8_t led,uint8_t display)
{
    if (led>3 || display>3 || (led==bank.led && display==bank.display)) return;
    bank.led=led;
    bank.display=display;
    queue_write();
}
