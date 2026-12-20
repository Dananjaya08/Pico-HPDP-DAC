#include "oled_ui.h"

#include <stdio.h>

#include "buttons.h"
#include "oled.h"
#include "peq.h"

typedef enum {
    EDIT_BAND = 0,
    EDIT_TYPE,
    EDIT_FREQUENCY,
    EDIT_GAIN,
    EDIT_Q,
    EDIT_ENABLE,
    EDIT_PREAMP,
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

static void handle_button_events(uint8_t events)
{
    if ((events & (uint8_t)(1u << BTN_UP)) != 0u) {
        adjust_selected(1);
    }
    if ((events & (uint8_t)(1u << BTN_DOWN)) != 0u) {
        adjust_selected(-1);
    }
    if ((events & (uint8_t)(1u << BTN_OK)) != 0u) {
        edit_field = (edit_field_t)((edit_field + 1u) % EDIT_FIELD_COUNT);
        dirty = true;
    }
    if ((events & (uint8_t)(1u << BTN_BACK)) != 0u) {
        peq_set_enabled(!peq_get_enabled());
        dirty = true;
    }
}

static const char *edit_field_name(void)
{
    static const char *const names[EDIT_FIELD_COUNT] = {
        "BAND", "TYPE", "FREQ", "GAIN", "Q", "ENABLE", "PRE"
    };
    return names[edit_field];
}

static void render(void)
{
    peq_band_t band;
    if (!peq_get_band(selected_band, &band)) {
        return;
    }

    const int gain_tenths = (int)(band.gain_db * 10.0f +
                                  (band.gain_db >= 0.0f ? 0.5f : -0.5f));
    const unsigned abs_gain_tenths =
        (unsigned)(gain_tenths < 0 ? -gain_tenths : gain_tenths);
    const unsigned frequency_hz = (unsigned)(band.frequency_hz + 0.5f);
    const unsigned q_tenths = (unsigned)(band.q * 10.0f + 0.5f);
    static const char *const type_names[] = {
        "PK", "LS", "HS", "LP", "HP", "BP", "AP"
    };
    char line[24];

    oled_clear();

    snprintf(line, sizeof(line), "PEQ:%s B:%02u/10",
             peq_get_enabled() ? "ON" : "BYP", (unsigned)(selected_band + 1u));
    oled_draw_text(0, 2, line, 1u, false);

    const int pre = peq_get_preamp();
    const int magnitude = pre < 0 ? -pre : pre;
    snprintf(line, sizeof(line), "%s PRE:%c%d.%ddB", edit_field_name(),
             pre < 0 ? '-' : '+', magnitude / 10, magnitude % 10);
    oled_draw_text(0, 15, line, 1u, false);

    snprintf(line, sizeof(line), "T:%s F:%uHz", type_names[band.type], frequency_hz);
    oled_draw_text(0, 28, line, 1u, false);

    snprintf(line, sizeof(line), "G:%c%u.%u Q:%u.%u %s",
             gain_tenths < 0 ? '-' : '+', abs_gain_tenths / 10u,
             abs_gain_tenths % 10u, q_tenths / 10u, q_tenths % 10u,
             band.enabled ? "ON" : "OFF");
    oled_draw_text(0, 41, line, 1u, false);
    oled_draw_text(0, 54, "OK=FIELD BACK=BYP", 1u, false);
}

void oled_ui_init(void)
{
    selected_band = 0u;
    edit_field = EDIT_GAIN;
    dirty = true;
    last_render_us = 0u;
}

void oled_ui_update(uint64_t now_us, uint8_t button_press_events)
{
    static int16_t displayed_preamp;
    handle_button_events(button_press_events);
    if (displayed_preamp != peq_get_preamp()) {
        displayed_preamp = peq_get_preamp();
        dirty = true;
    }

    if (!oled_is_present() || !dirty) {
        return;
    }
    if (last_render_us != 0u &&
        (now_us - last_render_us) < OLED_UI_MIN_INTERVAL_US) {
        return;
    }

    render();
    dirty = false;
    last_render_us = now_us;
}
