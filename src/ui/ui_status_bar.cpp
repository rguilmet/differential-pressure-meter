#include "dpm_ui_internal.h"
#include "../dpm_math/dpm_math.h"

#include <stdio.h>

static lv_obj_t *s_lbl_time   = NULL;
static lv_obj_t *s_btn_preset = NULL;
static lv_obj_t *s_lbl_preset = NULL;
static lv_obj_t *s_dot_p      = NULL;
static lv_obj_t *s_dot_l      = NULL;
static lv_obj_t *s_dot_s      = NULL;
static lv_obj_t *s_lbl_wifi   = NULL;
static lv_obj_t *s_rem_pill   = NULL;
static lv_obj_t *s_lbl_rem    = NULL;
static lv_obj_t *s_lbl_rec    = NULL;
static lv_obj_t *s_lbl_bat    = NULL;

static void preset_pill_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_CLICK);
    uint8_t next = (uint8_t)((g_dpm_settings.preset + 1U) % DPM_PRESET_COUNT);
    dpm_request_apply_preset(next);
}

static lv_obj_t *make_sensor_badge(lv_obj_t *parent, const char *ch, int32_t x)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_set_pos(b, x, 7);
    lv_obj_set_size(b, 22, 30);
    lv_obj_set_style_radius(b, 5, 0);
    lv_obj_set_style_bg_color(b, DPM_COL_TRACK, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, DPM_COL_DIM, 0);
    lv_obj_set_style_pad_all(b, 0, 0);
    lv_obj_set_scrollbar_mode(b, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(b, false);

    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, ch);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(l, DPM_COL_TEXT, 0);
    lv_obj_center(l);
    return b;
}

void ui_status_bar_create(lv_obj_t *parent)
{
    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_set_pos(bar, 0, 0);
    lv_obj_set_size(bar, 480, DPM_STATUS_BAR_H);
    lv_obj_set_style_bg_color(bar, DPM_COL_BAR, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(bar, DPM_COL_CARD_BORDER, 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_radius(bar, 0, 0);
    lv_obj_set_style_pad_all(bar, 0, 0);
    lv_obj_set_scrollbar_mode(bar, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(bar, false);

    s_lbl_time = lv_label_create(bar);
    lv_obj_set_pos(s_lbl_time, 6, 9);
    lv_obj_set_width(s_lbl_time, 118);
    lv_label_set_long_mode(s_lbl_time, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(s_lbl_time, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_lbl_time, DPM_COL_TEXT, 0);
    lv_label_set_text(s_lbl_time, "--:--:--");

    s_btn_preset = dpm_ui_make_btn(bar, "STOVE", 78, 34,
                                   DPM_COL_BTN_ACTIVE, &lv_font_montserrat_16,
                                   preset_pill_cb, NULL, &s_lbl_preset);
    lv_obj_set_pos(s_btn_preset, 126, 5);
    lv_obj_set_style_border_color(s_btn_preset, DPM_COL_ACCENT, 0);

    // Sensor presence indicators: P=SDP810, L=VEML7700, S=AS7341
    s_dot_p = make_sensor_badge(bar, "P", 210);
    s_dot_l = make_sensor_badge(bar, "L", 236);
    s_dot_s = make_sensor_badge(bar, "S", 262);

    s_lbl_wifi = lv_label_create(bar);
    lv_obj_set_pos(s_lbl_wifi, 290, 13);
    lv_obj_set_style_text_font(s_lbl_wifi, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_wifi, DPM_COL_DIM, 0);
    lv_label_set_text(s_lbl_wifi, "WI");

    // Compact magenta REM pill in Wi-Fi slot when remote HTTP control is armed
    s_rem_pill = lv_obj_create(bar);
    lv_obj_set_pos(s_rem_pill, 284, 9);
    lv_obj_set_size(s_rem_pill, 40, 26);
    lv_obj_set_style_radius(s_rem_pill, 5, 0);
    lv_obj_set_style_bg_color(s_rem_pill, lv_color_hex(0x4A1259), 0);
    lv_obj_set_style_bg_opa(s_rem_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_rem_pill, lv_color_hex(0xE040FB), 0);
    lv_obj_set_style_border_width(s_rem_pill, 1, 0);
    lv_obj_set_style_pad_all(s_rem_pill, 0, 0);
    lv_obj_set_scrollable(s_rem_pill, false);
    lv_obj_set_hidden(s_rem_pill, true);
    s_lbl_rem = lv_label_create(s_rem_pill);
    lv_label_set_text(s_lbl_rem, "REM");
    lv_obj_set_style_text_font(s_lbl_rem, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_rem, lv_color_hex(0xE040FB), 0);
    lv_obj_center(s_lbl_rem);

    s_lbl_rec = lv_label_create(bar);
    lv_obj_set_pos(s_lbl_rec, 328, 13);
    lv_obj_set_style_text_font(s_lbl_rec, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_rec, DPM_COL_DIM, 0);
    lv_label_set_text(s_lbl_rec, "REC");

    s_lbl_bat = lv_label_create(bar);
    lv_obj_align(s_lbl_bat, LV_ALIGN_RIGHT_MID, -6, 0);
    lv_obj_set_style_text_font(s_lbl_bat, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_bat, DPM_COL_GREEN_BRIGHT, 0);
    lv_label_set_text(s_lbl_bat, "---% -.--V");
}

static void update_badge(lv_obj_t *badge, bool online, lv_color_t on_col)
{
    dpm_ui_set_bg_color(badge, online ? on_col : DPM_COL_TRACK);
    dpm_ui_set_border_color(badge, online ? DPM_COL_TEXT : DPM_COL_DIM);
}

void ui_status_bar_update(const DpmSnapshot_t *snap)
{
    char buf[32];
    if (snap->rtc_online && snap->rtc_time_valid) {
        snprintf(buf, sizeof(buf), "%02u:%02u:%02u",
                 (unsigned)snap->rtc_local.hour,
                 (unsigned)snap->rtc_local.minute,
                 (unsigned)snap->rtc_local.second);
        dpm_ui_set_text_color(s_lbl_time, DPM_COL_TEXT);
    } else if (snap->rtc_online) {
        snprintf(buf, sizeof(buf), "%02u:%02u?",
                 (unsigned)snap->rtc_local.hour,
                 (unsigned)snap->rtc_local.minute);
        dpm_ui_set_text_color(s_lbl_time, DPM_COL_AMBER);
    } else {
        uint32_t s = snap->uptime_ms / 1000U;
        snprintf(buf, sizeof(buf), "%02lu:%02lu",
                 (unsigned long)((s / 60U) % 100U), (unsigned long)(s % 60U));
        dpm_ui_set_text_color(s_lbl_time, DPM_COL_MUTED);
    }
    dpm_ui_set_label_text(s_lbl_time, buf);

    const DpmPresetSpec_t *ps = dpm_math_get_preset(g_dpm_settings.preset);
    dpm_ui_set_label_text(s_lbl_preset, ps->short_name);

    update_badge(s_dot_p, snap->pressure.online, DPM_COL_GREEN_DARK);
    update_badge(s_dot_l, snap->veml.online, DPM_COL_AMBER_DARK);
    update_badge(s_dot_s, snap->as7341.online, DPM_COL_PURPLE);

    if (snap->remote_cmd_armed) {
        const bool flash = (snap->remote_cmd_rx_ms != 0U) && ((snap->uptime_ms - snap->remote_cmd_rx_ms) < 400U);
        lv_obj_set_hidden(s_lbl_wifi, true);
        lv_obj_set_hidden(s_rem_pill, false);
        dpm_ui_set_bg_color(s_rem_pill, flash ? lv_color_hex(0xE040FB) : lv_color_hex(0x4A1259));
        dpm_ui_set_border_color(s_rem_pill, flash ? DPM_COL_TEXT : lv_color_hex(0xE040FB));
        dpm_ui_set_text_color(s_lbl_rem, flash ? DPM_COL_TEXT : lv_color_hex(0xF5B7FF));
    } else {
        lv_obj_set_hidden(s_rem_pill, true);
        lv_obj_set_hidden(s_lbl_wifi, false);
        if (snap->wifi_active) {
            dpm_ui_set_label_text(s_lbl_wifi, snap->wifi_softap ? "AP" : "WI");
            dpm_ui_set_text_color(s_lbl_wifi, DPM_COL_ACCENT);
        } else if (snap->wifi_starting) {
            dpm_ui_set_label_text(s_lbl_wifi, "W..");
            dpm_ui_set_text_color(s_lbl_wifi, DPM_COL_AMBER);
        } else {
            dpm_ui_set_label_text(s_lbl_wifi, "WI");
            dpm_ui_set_text_color(s_lbl_wifi, DPM_COL_DIM);
        }
    }

    if (snap->log_active) {
        bool blink = ((snap->uptime_ms / 500U) & 1U) == 0U;
        dpm_ui_set_label_text(s_lbl_rec, blink ? "*REC" : " REC");
        dpm_ui_set_text_color(s_lbl_rec, DPM_COL_RED);
    } else {
        dpm_ui_set_label_text(s_lbl_rec, "REC");
        dpm_ui_set_text_color(s_lbl_rec, DPM_COL_DIM);
    }

    if (snap->battery.usb_likely) {
        snprintf(buf, sizeof(buf), "USB %.2fV", (double)snap->battery.voltage_v);
        dpm_ui_set_text_color(s_lbl_bat, DPM_COL_ACCENT);
    } else {
        snprintf(buf, sizeof(buf), "%u%% %.2fV",
                 (unsigned)snap->battery.pct, (double)snap->battery.voltage_v);
        if (snap->battery.crit_warn) {
            dpm_ui_set_text_color(s_lbl_bat, DPM_COL_RED);
        } else if (snap->battery.low_warn) {
            dpm_ui_set_text_color(s_lbl_bat, DPM_COL_AMBER);
        } else {
            dpm_ui_set_text_color(s_lbl_bat, DPM_COL_GREEN_BRIGHT);
        }
    }
    dpm_ui_set_label_text(s_lbl_bat, buf);
}
