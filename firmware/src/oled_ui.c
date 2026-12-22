#include "oled_ui.h"

#include <stdio.h>
#include <string.h>

#include "buttons.h"
#include "oled.h"
#include "peq.h"
#include "direct.h"
#include "presets.h"
#include "usb_device.h"

typedef enum {
    EDIT_BAND = 0,
    EDIT_TYPE,
    EDIT_FREQUENCY,
    EDIT_GAIN,
    EDIT_Q,
    EDIT_ENABLE,
    EDIT_PREAMP,
    EDIT_BALANCE,
    EDIT_FIELD_COUNT
} edit_field_t;

static uint8_t selected_band;
static edit_field_t edit_field;
static bool dirty;
static uint64_t last_render_us;

static float frequency_step(float frequency_hz)
{
    if (frequency_hz < 100.0f) return 1.0f;
    if (frequency_hz < 1000.0f) return 5.0f;
    if (frequency_hz < 10000.0f) return 50.0f;
    return 100.0f;
}

static void adjust_selected(int direction)
{
    peq_band_t band;
    if (!peq_get_band(selected_band, &band)) {
        return;
    }

    switch (edit_field) {
    case EDIT_BAND:
        selected_band = (uint8_t)(
            ((int)selected_band + direction + (int)PEQ_BAND_COUNT) %
            (int)PEQ_BAND_COUNT);
        dirty = true;
        return;
    case EDIT_TYPE:
        band.type = (peq_filter_type_t)(
            ((int)band.type + direction + 7) % 7);
        break;
    case EDIT_FREQUENCY: {
        const float max_frequency = (float)44100u * 0.489f;
        band.frequency_hz += frequency_step(band.frequency_hz) * (float)direction;
        if (band.frequency_hz < 20.0f) band.frequency_hz = 20.0f;
        if (band.frequency_hz > max_frequency) band.frequency_hz = max_frequency;
        break;
    }
    case EDIT_GAIN:
        if (band.type != PEQ_FILTER_PEAK &&
            band.type != PEQ_FILTER_LOW_SHELF &&
            band.type != PEQ_FILTER_HIGH_SHELF) {
            return;
        }
        band.gain_db += 0.5f * (float)direction;
        if (band.gain_db < -12.0f) band.gain_db = -12.0f;
        if (band.gain_db > 12.0f) band.gain_db = 12.0f;
        break;
    case EDIT_Q:
        band.q += 0.1f * (float)direction;
        if (band.q < 0.3f) band.q = 0.3f;
        if (band.q > 10.0f) band.q = 10.0f;
        break;
    case EDIT_BALANCE:
        if (peq_set_balance(peq_get_balance() + direction)) dirty = true;
        return;
    case EDIT_PREAMP:
        if (peq_set_preamp(peq_get_preamp() + direction)) dirty = true;
        return;
    case EDIT_ENABLE:
        band.enabled = !band.enabled;
        break;
    default:
        return;
    }

    (void)peq_set_band(selected_band, &band);
    dirty = true;
}

static bool editing;
static bool lights_open, asleep, ok_pending;
static uint64_t ok_start;
static uint8_t light_row, led_level, display_level;
static const uint8_t led_duty[] = {0, 2, 20, 100};
static const uint8_t contrast[] = {0x01, 0x15, 0x50, 0xCF};

uint8_t oled_ui_led_percent(void)
{
    return led_duty[led_level];
}

static void handle_lights(uint8_t events)
{
    if (events & (1u << BTN_BACK)) {
        lights_open = false;
    } else if (events & (1u << BTN_UP)) {
        light_row = (light_row + 2u) % 3u;
    } else if (events & (1u << BTN_DOWN)) {
        light_row = (light_row + 1u) % 3u;
    } else if (events & (1u << BTN_OK)) {
        if (light_row == 0) {
            led_level = (led_level + 3u) % 4u;
        } else if (light_row == 1) {
            const uint8_t next = (display_level + 3u) % 4u;
            if (oled_set_contrast(contrast[next])) display_level = next;
        } else if (oled_set_power(false)) {
            asleep = true;
            lights_open = false;
        }
    }
    presets_set_lights(led_level, display_level);
    dirty = true;
}

static void draw_lights(void)
{
    static const char *const led_names[] = {"OFF", "DIM", "MEDIUM", "FULL"};
    static const char *const screen_names[] = {"NIGHT", "DIM", "MEDIUM", "NORMAL"};
    oled_draw_text(2, 1, "LIGHTS", 1, false);
    oled_fill_rect(0, 11, 128, 1, true);
    oled_draw_text(2, 15, "Board LED", 1, light_row == 0);
    oled_draw_text(80, 15, led_names[led_level], 1, false);
    oled_draw_text(2, 27, "OLED level", 1, light_row == 1);
    oled_draw_text(80, 27, screen_names[display_level], 1, false);
    oled_draw_text(2, 39, "Screen off", 1, light_row == 2);
    oled_draw_text(2, 54, "OK CHANGE  BACK HOME", 1, false);
}
static const char *notice;
static uint64_t notice_until;
static button_id_t media_button = BTN_COUNT;
static uint64_t media_start;
#define MEDIA_HOLD_US 800000u

// Home only. Defer the volume tap until release so skipping never changes volume.
static void handle_media_keys(uint64_t now_us, uint8_t events)
{
    if (events) {
        media_button = BTN_COUNT;
        if (button_is_pressed(BTN_OK) || button_is_pressed(BTN_BACK)) return;
        if (events == (1u << BTN_UP) && !button_is_pressed(BTN_DOWN))
            media_button = BTN_UP;
        else if (events == (1u << BTN_DOWN) && !button_is_pressed(BTN_UP))
            media_button = BTN_DOWN;
        media_start = now_us;
        return;
    }
    if (media_button == BTN_COUNT) return;
    const bool held = now_us - media_start >= MEDIA_HOLD_US;
    if (!held && button_is_pressed(media_button)) return;

    const bool up = media_button == BTN_UP;
    media_button = BTN_COUNT;
    const media_key_t key = held ? (up ? MEDIA_NEXT : MEDIA_PREVIOUS)
                                 : (up ? MEDIA_VOLUME_UP : MEDIA_VOLUME_DOWN);
    const char *label = held ? (up ? "NEXT TRACK" : "PREV TRACK")
                             : (up ? "HOST VOL +" : "HOST VOL -");
    notice = usb_device_media_key(key) ? label : "USB BUSY";
    notice_until = now_us + 750000u;
    dirty = true;
}

static void handle_button_events(uint8_t events)
{
    const bool up = (events & (1u << BTN_UP)) != 0;
    const bool down = (events & (1u << BTN_DOWN)) != 0;
    if (events & (1u << BTN_BACK)) {
        if (editing) editing = false;
        else peq_set_enabled(!peq_get_enabled());
        notice = NULL;
    } else if (events & (1u << BTN_OK)) {
        edit_field = editing ? (edit_field_t)((edit_field + 1u) % EDIT_FIELD_COUNT)
                             : EDIT_BAND;
        peq_band_t band;
        if (edit_field == EDIT_GAIN && peq_get_band(selected_band, &band) &&
            band.type > PEQ_FILTER_HIGH_SHELF) edit_field = EDIT_Q;
        editing = true;
        notice = NULL;
    } else if (editing && up != down) {
        adjust_selected(up ? 1 : -1);
    }
    dirty = true;
}

static void draw_preamp(int x, int y, bool highlight)
{
    char line[18];
    const int pre = peq_get_preamp();
    const int mag = pre < 0 ? -pre : pre;
    snprintf(line, sizeof(line), "PRE %c%d.%d dB", pre < 0 ? '-' : '+', mag / 10, mag % 10);
    oled_draw_text(x, y, line, 1, highlight);
}

static void draw_home(uint8_t bits, uint32_t rate)
{
    oled_draw_text(2, 1, bits ? "USB STREAM" : "USB IDLE", 1, false);
    if (bits) oled_draw_text(86, 1, bits == 16 ? "16 BIT" : "24 BIT", 1, true);
    oled_fill_rect(0, 11, 128, 1, true);

    char label[16];
    if (!notice) {
        snprintf(label, sizeof(label), "%u.%u kHz", (unsigned)(rate / 1000u),
                 (unsigned)(rate / 100u % 10u));
    }
    const char *title = notice ? notice : label;
    const int x = 64 - (int)strlen(title) * 6;
    oled_draw_text(x, 17, title, 2, false);
    unsigned mode = direct_status();
    if (mode) {
        oled_draw_text(2, 38, mode == 3 ? "DIRECT  /  DSP OFF" : "SWITCHING...", 1, true);
    } else {
        oled_draw_text(2, 38, peq_get_enabled() ? "PEQ ON" : "BYPASS", 1, true);
        draw_preamp(49, 38, false);
    }
    oled_fill_rect(0, 49, 128, 1, true);
    const uint8_t flags = presets_flags();
    char footer[22];
    snprintf(footer, sizeof footer, "%c%s", flags & PRESET_EDITED ? '*' : ' ',
             presets_name(presets_active()));
    oled_draw_text(0, 54, footer, 1, false);
    if (flags & PRESET_ERROR) oled_draw_text(104,54,"ERR",1,true);
    else if (flags & PRESET_PENDING) oled_draw_text(104,54,"...",1,true);
}

static void draw_balance(void)
{
    const int value = peq_get_balance() - 100;
    char label[12] = "CENTER";
    if (value) snprintf(label, sizeof(label), "%c %d%%", value < 0 ? 'L' : 'R',
                        value < 0 ? -value : value);
    oled_draw_text(1, 1, "CHANNEL BALANCE", 1, false);
    oled_draw_text(28, 14, label, 2, false);
    oled_fill_rect(12, 37, 101, 1, true);
    oled_fill_rect(62, 34, 1, 7, true);
    oled_fill_rect(60 + value / 2, 33, 5, 9, true);
    oled_draw_text(1, 44, "DOWN LEFT    UP RIGHT", 1, false);
    oled_draw_text(1, 55, "OK NEXT    BACK HOME", 1, false);
}

static void draw_editor(const peq_band_t *band)
{
    static const char *const types[] = {"PK", "LS", "HS", "LP", "HP", "BP", "AP"};
    char line[18];
    snprintf(line, sizeof(line), "BAND %02u", (unsigned)selected_band + 1u);
    oled_draw_text(1, 1, line, 1, edit_field == EDIT_BAND);
    oled_draw_text(54, 1, band->enabled ? " ON " : "OFF ", 1, edit_field == EDIT_ENABLE);
    oled_draw_text(91, 1, peq_get_enabled() ? "ACTIVE" : "BYPASS", 1, false);
    oled_fill_rect(0, 11, 128, 1, true);
    oled_draw_text(1, 15, types[band->type], 2, edit_field == EDIT_TYPE);
    snprintf(line, sizeof(line), "%u Hz", (unsigned)(band->frequency_hz + 0.5f));
    oled_draw_text(45, 19, line, 1, edit_field == EDIT_FREQUENCY);
    const int gain = (int)(band->gain_db * 10 + (band->gain_db < 0 ? -0.5f : 0.5f));
    const int mag = gain < 0 ? -gain : gain;
    snprintf(line, sizeof(line), "%c%d.%d dB", gain < 0 ? '-' : '+', mag / 10, mag % 10);
    oled_draw_text(1, 32, band->type <= PEQ_FILTER_HIGH_SHELF ? line : "GAIN N/A",
                   1, edit_field == EDIT_GAIN);
    const unsigned q = (unsigned)(band->q * 100 + 0.5f);
    snprintf(line, sizeof(line), "Q %u.%02u", q / 100, q % 100);
    oled_draw_text(72, 32, line, 1, edit_field == EDIT_Q);
    draw_preamp(1, 43, edit_field == EDIT_PREAMP);
    if (edit_field == EDIT_PREAMP) oled_draw_text(82, 43, "OK BAL", 1, false);
    oled_draw_text(1, 55, "OK NEXT    BACK HOME", 1, false);
}

static bool browsing, back_pending, confirm;
static uint64_t back_start;
static unsigned cursor;
enum { DIRECT_ROW = PRESET_COUNT + USER_COUNT };
static bool direct_target;
static uint8_t menu_revision;

static unsigned menu_id(void)
{
    return cursor < PRESET_COUNT ? cursor : cursor - PRESET_COUNT + FACTORY_COUNT;
}

static void preset_keys(uint64_t now, uint8_t events)
{
    const bool save = cursor >= PRESET_COUNT;
    const unsigned id = menu_id();
    const char *name = presets_name(id);
    dirty = true;
    if (events & (1u << BTN_BACK)) {
        if (confirm) confirm=false;
        else browsing=false;
    } else if (!confirm && (events & ((1u << BTN_UP) | (1u << BTN_DOWN)))) {
        const unsigned total = DIRECT_ROW + 1;
        const unsigned delta = events & (1u << BTN_DOWN) ? 1 : total-1;
        do { cursor=(cursor+delta)%total; }
        while (cursor<PRESET_COUNT && !*presets_name(cursor));
    } else if (events & (1u << BTN_OK)) {
        if (cursor == DIRECT_ROW) {
            if (!confirm) {
                direct_target = !(direct_status() & 1u);
                confirm = true;
            } else {
                direct_request(direct_target);
                browsing = confirm = false;
                notice = NULL;
            }
            return;
        }
        if (menu_revision != presets_revision()) {
            menu_revision=presets_revision();
            confirm=false;
            return;
        }
        if (!confirm && (save ? !!*name : !!(presets_flags() & PRESET_EDITED))) {
            confirm=true;
            return;
        }
        char generated[17];
        if (save && !*name) {
            snprintf(generated,sizeof generated,"Custom %02u",id-FACTORY_COUNT+1);
            name=generated;
        }
        const bool ok=presets_action(save ? PRESET_SAVE : PRESET_LOAD,id,name);
        notice=ok ? (save ? "QUEUED" : "LOADED") : "FAILED";
        notice_until=now+900000;
        browsing=confirm=false;
    }
}

static void draw_browser(void)
{
    if (cursor == DIRECT_ROW) {
        bool target = confirm ? direct_target : !(direct_status() & 1u);
        oled_draw_text(1,1,"DIRECT MODE",1,true);
        oled_draw_text(1,18,target ? "Bypass all DSP?" : "Restore DSP?",1,false);
        oled_draw_text(1,34,confirm ? "Lower host volume!" : "UP/DOWN  Browse",1,false);
        oled_draw_text(1,54,confirm ? "OK YES   BACK CANCEL" : "OK SELECT  BACK HOME",1,false);
        return;
    }
    const unsigned id = menu_id();
    const bool save = cursor>=PRESET_COUNT;
    char title[22];
    snprintf(title,sizeof title,"%s  %s %02u",save?"SAVE":"LOAD",
             id<FACTORY_COUNT?"FACTORY":"USER",id<FACTORY_COUNT?id+1:id-FACTORY_COUNT+1);
    oled_draw_text(1,1,title,1,true);
    oled_fill_rect(0,12,128,1,true);
    const char *name=presets_name(id);
    oled_draw_text(3,19,*name?name:"[Empty slot]",1,false);
    oled_draw_text(1,35,confirm?(save?"Overwrite slot?":"Discard edits?"):"UP/DOWN  Browse",1,false);
    oled_draw_text(1,54,confirm?"OK YES   BACK CANCEL":"OK SELECT  BACK HOME",1,false);
}

void oled_ui_init(void)
{
    media_button = BTN_COUNT;
    lights_open = asleep = ok_pending = false;
    browsing = back_pending = confirm = false;
    presets_lights(&led_level, &display_level);
    if (display_level != 3) oled_set_contrast(contrast[display_level]);
    selected_band = 0u;
    edit_field = EDIT_BAND;
    editing = false;
    notice = NULL;
    dirty = true;
    last_render_us = 0u;
}

void oled_ui_update(uint64_t now_us, uint8_t events)
{
    if (asleep) {
        // Consume the wake press, including a held OK, without a control action.
        if (!events || !oled_set_power(true)) return;
        asleep = false;
        dirty = true;
        events = 0;
    }
    if (!editing && !lights_open && !browsing) handle_media_keys(now_us, events);
    if (!editing && !lights_open && !browsing && oled_is_present()) {
        if (events & (1u << BTN_BACK)) {
            back_pending=true;
            back_start=now_us;
            events &= (uint8_t)~(1u << BTN_BACK);
        }
        if (back_pending) {
            if (events) back_pending=false;
            else if (now_us-back_start>=800000u) {
                browsing=dirty=true;
                back_pending=ok_pending=confirm=false;
                cursor=(direct_status() & 1u) ? DIRECT_ROW : presets_active();
                menu_revision=presets_revision();
            } else if (!button_is_pressed(BTN_BACK)) {
                back_pending=false;
                events=1u << BTN_BACK;
            }
        }
    }
    if (browsing) {
        if (events) preset_keys(now_us,events);
    } else if (lights_open) {
        if (events) handle_lights(events);
        if (asleep) return;
    } else {
        // An OK tap opens the editor. Holding it opens Lights.
        if (!editing && oled_is_present() && (events & (1u << BTN_OK))) {
            ok_start = now_us;
            ok_pending = true;
            events &= (uint8_t)~(1u << BTN_OK);
        }
        if (ok_pending) {
            if (events) {
                ok_pending = false;
            } else if (now_us - ok_start >= 800000u) {
                ok_pending = false;
                lights_open = true;
                light_row = 0;
                notice = NULL;
                dirty = true;
            } else if (!button_is_pressed(BTN_OK)) {
                ok_pending = false;
                events = 1u << BTN_OK;
            }
        }
        if (events) handle_button_events(events);
    }
    if (!oled_is_present() || now_us - last_render_us < OLED_UI_MIN_INTERVAL_US) return;
    last_render_us = now_us;
    if (notice && now_us >= notice_until) {
        notice = NULL;
        dirty = true;
    }

    // Pick up live app edits without redrawing unchanged screens.
    static unsigned last_mode;
    if (last_mode != direct_status()) {
        last_mode = direct_status();
        dirty = true;
    }
    static int16_t pre;
    static bool enabled;
    static uint8_t bits, balance, flags, revision;
    const uint8_t current_flags=presets_flags();
    if (flags!=current_flags || revision!=presets_revision()) dirty=true;
    flags=current_flags;
    revision=presets_revision();
    static uint32_t rate;
    static peq_band_t previous;
    peq_band_t band;
    if (!peq_get_band(selected_band, &band)) return;
    if ((editing && edit_field == EDIT_BALANCE && balance != peq_get_balance()) ||
        pre != peq_get_preamp() || enabled != peq_get_enabled() ||
        bits != usb_device_pcm_bits() || rate != peq_get_sample_rate() ||
        (editing && (previous.type != band.type || previous.enabled != band.enabled ||
                     previous.frequency_hz != band.frequency_hz ||
                     previous.gain_db != band.gain_db || previous.q != band.q))) dirty = true;
    if (!dirty) return;

    previous = band;
    balance = peq_get_balance();
    pre = peq_get_preamp();
    enabled = peq_get_enabled();
    bits = usb_device_pcm_bits();
    rate = peq_get_sample_rate();
    oled_clear();
    if (browsing) draw_browser();
    else if (lights_open) draw_lights();
    else if (editing && edit_field == EDIT_BALANCE) draw_balance();
    else if (editing) draw_editor(&band);
    else draw_home(bits, rate);
    dirty = false;
}
