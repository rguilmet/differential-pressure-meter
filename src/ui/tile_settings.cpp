#include "dpm_ui_internal.h"
#include "../../user_config.h"
#include "../dpm_math/dpm_math.h"
#include "../settings_manager/settings_manager.h"

#include <Field_Instrument_Core.h>
#include <diag/fic_log_ctrl.h>
#include <stdio.h>

static lv_obj_t *s_btn_presets[DPM_PRESET_COUNT] = {NULL};
static lv_obj_t *s_lbl_u1 = NULL;
static lv_obj_t *s_lbl_u2 = NULL;
static lv_obj_t *s_lbl_temp_u = NULL;
static lv_obj_t *s_lbl_ema = NULL;
static lv_obj_t *s_lbl_srate = NULL;
static lv_obj_t *s_lbl_sdpmode = NULL;
static lv_obj_t *s_lbl_pzero = NULL;

static lv_obj_t *s_sld_bri = NULL;
static lv_obj_t *s_lbl_bri = NULL;
static lv_obj_t *s_lbl_dim = NULL;
static lv_obj_t *s_lbl_bclick = NULL;
static lv_obj_t *s_lbl_balarm = NULL;
static lv_obj_t *s_lbl_bat_info = NULL;

// Manual RTC editor state
static bool     s_rtc_edit_inited = false;
static uint16_t s_ed_y = 2026;
static uint8_t  s_ed_mo = 12, s_ed_d = 7, s_ed_h = 12, s_ed_mi = 0;
static lv_obj_t *s_lbl_rtc_now = NULL;
static lv_obj_t *s_lbl_rtc_ed = NULL;
static lv_obj_t *s_lbl_tz = NULL;
static lv_obj_t *s_lbl_dst = NULL;

static lv_obj_t *s_btn_wifi = NULL;
static lv_obj_t *s_lbl_wifi_btn = NULL;
static lv_obj_t *s_lbl_wifi_info = NULL;
static lv_obj_t *s_lbl_sys = NULL;

static const float    kEmaSteps[7]   = { 0.0f, 0.3f, 0.5f, 1.0f, 1.5f, 3.0f, 5.0f };
static const uint8_t  kSRateSteps[3] = { 10U, 20U, 50U };
static const uint16_t kDimSteps[4]   = { 0U, 60U, 180U, 300U };
static const char    *kSdpNames[3]   = { "DP AVG", "DP INS", "MF AVG" };

static void preset_cb(lv_event_t *e)
{
    uint8_t idx = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    dpm_beep(DPM_BEEP_CLICK);
    dpm_request_apply_preset(idx);
}

static void cycle_u1_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    g_dpm_settings.pressure_unit = (uint8_t)((g_dpm_settings.pressure_unit + 1U) % DPM_UNIT_COUNT);
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

static void cycle_u2_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    g_dpm_settings.secondary_unit = (uint8_t)((g_dpm_settings.secondary_unit + 1U) % DPM_UNIT_COUNT);
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

static void toggle_temp_u_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    g_dpm_settings.temp_unit_f = !g_dpm_settings.temp_unit_f;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

static void cycle_ema_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    int next = 0;
    for (int i = 0; i < 7; i++) {
        if (kEmaSteps[i] > g_dpm_settings.ema_tau_s + 0.05f) {
            next = i;
            break;
        }
    }
    g_dpm_settings.ema_tau_s = kEmaSteps[next];
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

static void cycle_srate_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    uint8_t cur = g_dpm_settings.sample_rate_hz;
    uint8_t nxt = kSRateSteps[0];
    for (int i = 0; i < 3; i++) {
        if (kSRateSteps[i] == cur) { nxt = kSRateSteps[(i + 1) % 3]; break; }
    }
    g_dpm_settings.sample_rate_hz = nxt;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

static void cycle_sdpmode_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_CLICK);
    uint8_t nxt = (uint8_t)((g_dpm_settings.sdp_mode + 1U) % 3U);
    dpm_request_sdp_mode_change(nxt);
}

static void toggle_pzero_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    g_dpm_settings.persist_zero = !g_dpm_settings.persist_zero;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

static void bri_slider_cb(lv_event_t *e)
{
    lv_obj_t *sl = lv_event_get_target_obj(e);
    int32_t v = lv_slider_get_value(sl);
    if (v < 10) v = 10;
    if (v > 100) v = 100;
    dpm_settings_lock(0);
    g_dpm_settings.brightness = (uint8_t)v;
    dpm_settings_unlock();
    dpm_set_backlight_pwm((uint8_t)v);
    dpm_mark_settings_dirty();
}

static void cycle_dim_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    uint16_t cur = g_dpm_settings.dim_timeout_s;
    uint16_t nxt = kDimSteps[0];
    for (int i = 0; i < 4; i++) {
        if (kDimSteps[i] == cur) { nxt = kDimSteps[(i + 1) % 4]; break; }
    }
    g_dpm_settings.dim_timeout_s = nxt;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

static void toggle_bclick_cb(lv_event_t *e)
{
    (void)e;
    dpm_settings_lock(0);
    g_dpm_settings.buzzer_click = !g_dpm_settings.buzzer_click;
    dpm_settings_unlock();
    dpm_beep(DPM_BEEP_CLICK);
    dpm_mark_settings_dirty();
}

static void toggle_balarm_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    g_dpm_settings.buzzer_alarm = !g_dpm_settings.buzzer_alarm;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

static void step_batcal_cb(lv_event_t *e)
{
    int delta_m = (int)(intptr_t)lv_event_get_user_data(e);
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    float f = g_dpm_settings.bat_cal_factor + ((float)delta_m * 0.005f);
    if (f < 0.75f) f = 0.75f;
    if (f > 1.25f) f = 1.25f;
    g_dpm_settings.bat_cal_factor = f;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

static void step_tz_cb(lv_event_t *e)
{
    int delta_min = (int)(intptr_t)lv_event_get_user_data(e);
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    int v = (int)g_dpm_settings.utc_offset_min + delta_min;
    if (v < -720) v = -720;
    if (v > 840) v = 840;
    g_dpm_settings.utc_offset_min = (int16_t)v;
    dpm_settings_unlock();
    fic_log_ctrl_set_tz(dpm_settings_get_effective_utc_offset_min(), g_dpm_settings.timezone_label);
    dpm_mark_settings_dirty();
}

static void toggle_dst_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    g_dpm_settings.dst_enabled = !g_dpm_settings.dst_enabled;
    dpm_settings_unlock();
    fic_log_ctrl_set_tz(dpm_settings_get_effective_utc_offset_min(), g_dpm_settings.timezone_label);
    dpm_mark_settings_dirty();
}

static void rtc_step_cb(lv_event_t *e)
{
    int code = (int)(intptr_t)lv_event_get_user_data(e);
    dpm_beep(DPM_BEEP_CLICK);
    switch (code) {
        case 1:  s_ed_y = (s_ed_y < 2049U) ? (uint16_t)(s_ed_y + 1U) : 2025U; break;
        case 2:  s_ed_mo = (uint8_t)((s_ed_mo % 12U) + 1U); break;
        case 3:  s_ed_d = (uint8_t)((s_ed_d % 31U) + 1U); break;
        case 4:  s_ed_h = (uint8_t)((s_ed_h + 1U) % 24U); break;
        case 5:  s_ed_mi = (uint8_t)((s_ed_mi + 1U) % 60U); break;
        case 6:  s_ed_mi = (uint8_t)((s_ed_mi + 10U) % 60U); break;
        default: break;
    }
}

static void rtc_apply_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_ZERO_OK);
    dpm_request_set_rtc_local(s_ed_y, s_ed_mo, s_ed_d, s_ed_h, s_ed_mi, 0U);
}

static void wifi_cb(lv_event_t *e)   { (void)e; dpm_beep(DPM_BEEP_CLICK); dpm_request_wifi_toggle(); }
static void rescan_cb(lv_event_t *e) { (void)e; dpm_beep(DPM_BEEP_CLICK); dpm_request_i2c_rescan(); }
static void shot_cb(lv_event_t *e)   { (void)e; dpm_beep(DPM_BEEP_CLICK); dpm_request_screenshot(); }

static lv_obj_t *make_hscroll_row(lv_obj_t *parent, int32_t y, int32_t w, int32_t h)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_pos(row, 0, y);
    lv_obj_set_size(row, w, h);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 2, 0);
    lv_obj_set_style_pad_column(row, 8, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_scroll_dir(row, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(row, LV_SCROLLBAR_MODE_AUTO);
    return row;
}

void tile_settings_create(lv_obj_t *parent)
{
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(parent, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(parent, 10, 0);
    lv_obj_set_style_pad_row(parent, 10, 0);
    lv_obj_set_scroll_dir(parent, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(parent, LV_SCROLLBAR_MODE_AUTO);

    // Card 1: Presets & Measurement Settings
    lv_obj_t *c1 = dpm_ui_make_card(parent, 456, 240, 10);
    dpm_ui_make_section_title(c1, "PRESET & MEASUREMENT");

    lv_obj_t *prow = make_hscroll_row(c1, 24, 434, 50);
    for (uint8_t i = 0; i < DPM_PRESET_COUNT; i++) {
        const DpmPresetSpec_t *ps = dpm_math_get_preset(i);
        s_btn_presets[i] = dpm_ui_make_btn(prow, ps->short_name, 106, 44, DPM_COL_BTN,
                                           &lv_font_montserrat_16, preset_cb, (void *)(uintptr_t)i, NULL);
    }
    fic_ui_attach_scroll_indicators(prow, DPM_COL_ACCENT, DPM_COL_DIM);

    lv_obj_t *b;
    b = dpm_ui_make_btn(c1, "PRI: inH2O", 142, 44, DPM_COL_BTN, &lv_font_montserrat_16, cycle_u1_cb, NULL, &s_lbl_u1);
    lv_obj_set_pos(b, 0, 82);
    b = dpm_ui_make_btn(c1, "SEC: Pa", 142, 44, DPM_COL_BTN, &lv_font_montserrat_16, cycle_u2_cb, NULL, &s_lbl_u2);
    lv_obj_set_pos(b, 146, 82);
    b = dpm_ui_make_btn(c1, "TEMP: F", 142, 44, DPM_COL_BTN, &lv_font_montserrat_16, toggle_temp_u_cb, NULL, &s_lbl_temp_u);
    lv_obj_set_pos(b, 292, 82);

    lv_obj_t *arow = make_hscroll_row(c1, 134, 434, 50);
    dpm_ui_make_btn(arow, "EMA: 1.5s",   126, 44, DPM_COL_BTN, &lv_font_montserrat_16, cycle_ema_cb, NULL, &s_lbl_ema);
    dpm_ui_make_btn(arow, "ACQ: 10Hz",   126, 44, DPM_COL_BTN, &lv_font_montserrat_16, cycle_srate_cb, NULL, &s_lbl_srate);
    dpm_ui_make_btn(arow, "SDP: DP AVG", 142, 44, DPM_COL_BTN, &lv_font_montserrat_16, cycle_sdpmode_cb, NULL, &s_lbl_sdpmode);
    dpm_ui_make_btn(arow, "SAVE 0: OFF", 136, 44, DPM_COL_BTN, &lv_font_montserrat_16, toggle_pzero_cb, NULL, &s_lbl_pzero);
    fic_ui_attach_scroll_indicators(arow, DPM_COL_ACCENT, DPM_COL_DIM);

    lv_obj_t *hint = lv_label_create(c1);
    lv_obj_set_pos(hint, 0, 192);
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(hint, DPM_COL_DIM, 0);
    lv_label_set_text(hint, "Auto-saves settings.json after 5s.");

    // Card 2: Display, Buzzer & 3000 mAh Battery
    lv_obj_t *c2 = dpm_ui_make_card(parent, 456, 212, 10);
    dpm_ui_make_section_title(c2, "DISPLAY, BUZZER & 3000mAh BAT");

    s_lbl_bri = lv_label_create(c2);
    lv_obj_align(s_lbl_bri, LV_ALIGN_TOP_RIGHT, 0, 0);
    lv_obj_set_style_text_font(s_lbl_bri, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_bri, DPM_COL_TEXT, 0);
    lv_label_set_text(s_lbl_bri, "85%");

    s_sld_bri = lv_slider_create(c2);
    lv_obj_set_pos(s_sld_bri, 10, 34);
    lv_obj_set_size(s_sld_bri, 414, 20);
    lv_slider_set_range(s_sld_bri, 10, 100);
    lv_slider_set_value(s_sld_bri, g_dpm_settings.brightness, LV_ANIM_OFF);
    lv_obj_add_event_cb(s_sld_bri, bri_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);

    b = dpm_ui_make_btn(c2, "DIM: OFF", 142, 44, DPM_COL_BTN, &lv_font_montserrat_16, cycle_dim_cb, NULL, &s_lbl_dim);
    lv_obj_set_pos(b, 0, 68);
    b = dpm_ui_make_btn(c2, "CLICK: ON", 142, 44, DPM_COL_BTN, &lv_font_montserrat_16, toggle_bclick_cb, NULL, &s_lbl_bclick);
    lv_obj_set_pos(b, 146, 68);
    b = dpm_ui_make_btn(c2, "ALM BP: ON", 142, 44, DPM_COL_BTN, &lv_font_montserrat_16, toggle_balarm_cb, NULL, &s_lbl_balarm);
    lv_obj_set_pos(b, 292, 68);

    s_lbl_bat_info = lv_label_create(c2);
    lv_obj_set_pos(s_lbl_bat_info, 0, 120);
    lv_obj_set_style_text_font(s_lbl_bat_info, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_bat_info, DPM_COL_MUTED, 0);
    lv_label_set_text(s_lbl_bat_info, "BAT: -.--V (---%)  Est: --.-h");

    b = dpm_ui_make_btn(c2, "CAL -0.005", 210, 44, DPM_COL_BTN, &lv_font_montserrat_16, step_batcal_cb, (void *)(intptr_t)-1, NULL);
    lv_obj_set_pos(b, 0, 146);
    b = dpm_ui_make_btn(c2, "CAL +0.005", 210, 44, DPM_COL_BTN, &lv_font_montserrat_16, step_batcal_cb, (void *)(intptr_t)1, NULL);
    lv_obj_set_pos(b, 224, 146);

    // Card 3: PCF85063 RTC & Timezone
    lv_obj_t *c3 = dpm_ui_make_card(parent, 456, 210, 10);
    dpm_ui_make_section_title(c3, "CLOCK (PCF85063 + COIN CELL)");

    s_lbl_rtc_now = lv_label_create(c3);
    lv_obj_set_pos(s_lbl_rtc_now, 0, 26);
    lv_obj_set_style_text_font(s_lbl_rtc_now, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_rtc_now, DPM_COL_TEXT, 0);
    lv_label_set_text(s_lbl_rtc_now, "NOW: 2026-12-07 00:00:00");

    b = dpm_ui_make_btn(c3, "TZ -1h", 92, 42, DPM_COL_BTN, &lv_font_montserrat_16, step_tz_cb, (void *)(intptr_t)-60, NULL);
    lv_obj_set_pos(b, 0, 56);
    s_lbl_tz = lv_label_create(c3);
    lv_obj_set_pos(s_lbl_tz, 100, 68);
    lv_obj_set_style_text_font(s_lbl_tz, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_tz, DPM_COL_TEXT, 0);
    lv_label_set_text(s_lbl_tz, "UTC-5");
    b = dpm_ui_make_btn(c3, "TZ +1h", 92, 42, DPM_COL_BTN, &lv_font_montserrat_16, step_tz_cb, (void *)(intptr_t)60, NULL);
    lv_obj_set_pos(b, 186, 56);
    b = dpm_ui_make_btn(c3, "DST: OFF", 142, 42, DPM_COL_BTN, &lv_font_montserrat_16, toggle_dst_cb, NULL, &s_lbl_dst);
    lv_obj_set_pos(b, 292, 56);

    s_lbl_rtc_ed = lv_label_create(c3);
    lv_obj_set_pos(s_lbl_rtc_ed, 0, 106);
    lv_obj_set_style_text_font(s_lbl_rtc_ed, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_rtc_ed, DPM_COL_ACCENT, 0);
    lv_label_set_text(s_lbl_rtc_ed, "EDIT: 2026-12-07 12:00:00");

    lv_obj_t *rrow = make_hscroll_row(c3, 134, 434, 52);
    dpm_ui_make_btn(rrow, "Y+",   64, 44, DPM_COL_BTN, &lv_font_montserrat_16, rtc_step_cb, (void *)(intptr_t)1, NULL);
    dpm_ui_make_btn(rrow, "M+",   64, 44, DPM_COL_BTN, &lv_font_montserrat_16, rtc_step_cb, (void *)(intptr_t)2, NULL);
    dpm_ui_make_btn(rrow, "D+",   64, 44, DPM_COL_BTN, &lv_font_montserrat_16, rtc_step_cb, (void *)(intptr_t)3, NULL);
    dpm_ui_make_btn(rrow, "H+",   64, 44, DPM_COL_BTN, &lv_font_montserrat_16, rtc_step_cb, (void *)(intptr_t)4, NULL);
    dpm_ui_make_btn(rrow, "m+1",  72, 44, DPM_COL_BTN, &lv_font_montserrat_16, rtc_step_cb, (void *)(intptr_t)5, NULL);
    dpm_ui_make_btn(rrow, "m+10", 80, 44, DPM_COL_BTN, &lv_font_montserrat_16, rtc_step_cb, (void *)(intptr_t)6, NULL);
    dpm_ui_make_btn(rrow, "APPLY", 112, 44, DPM_COL_BTN_ACTIVE, &lv_font_montserrat_16, rtc_apply_cb, NULL, NULL);
    fic_ui_attach_scroll_indicators(rrow, DPM_COL_ACCENT, DPM_COL_DIM);

    // Card 4: Wi-Fi File Portal & NTP Sync
    lv_obj_t *c4 = dpm_ui_make_card(parent, 456, 140, 10);
    dpm_ui_make_section_title(c4, "WI-FI PORTAL & NTP SYNC");

    s_btn_wifi = dpm_ui_make_btn(c4, "START PORTAL", 168, 48, DPM_COL_GREEN_DARK,
                                 &lv_font_montserrat_16, wifi_cb, NULL, &s_lbl_wifi_btn);
    lv_obj_set_pos(s_btn_wifi, 0, 28);

    s_lbl_wifi_info = lv_label_create(c4);
    lv_obj_set_pos(s_lbl_wifi_info, 178, 28);
    lv_obj_set_width(s_lbl_wifi_info, 256);
    lv_obj_set_style_text_font(s_lbl_wifi_info, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_wifi_info, DPM_COL_MUTED, 0);
    lv_label_set_text(s_lbl_wifi_info, "Portal OFF (standalone).");

    lv_obj_t *wh = lv_label_create(c4);
    lv_obj_set_pos(wh, 0, 92);
    lv_obj_set_style_text_font(wh, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(wh, DPM_COL_DIM, 0);
    lv_label_set_text(wh, "AP: DPM-28B-Portal (CSV + BMP viewer)");

    // Card 5: System Diagnostics, I2C0 Table & Screenshot
    lv_obj_t *c5 = dpm_ui_make_card(parent, 456, 206, 10);
    dpm_ui_make_section_title(c5, "HARDWARE & MEMORY");

    s_lbl_sys = lv_label_create(c5);
    lv_obj_set_pos(s_lbl_sys, 0, 26);
    lv_obj_set_style_text_font(s_lbl_sys, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_sys, DPM_COL_TEXT, 0);
    lv_obj_set_style_text_line_space(s_lbl_sys, 4, 0);
    lv_label_set_text(s_lbl_sys, "Loading diagnostics...");

    b = dpm_ui_make_btn(c5, "RESCAN I2C", 210, 46, DPM_COL_BTN, &lv_font_montserrat_16, rescan_cb, NULL, NULL);
    lv_obj_align(b, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    b = dpm_ui_make_btn(c5, "SCREENSHOT", 210, 46, DPM_COL_BTN_ACTIVE, &lv_font_montserrat_16, shot_cb, NULL, NULL);
    lv_obj_align(b, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
}

void tile_settings_update(const DpmSnapshot_t *snap)
{
    for (uint8_t i = 0; i < DPM_PRESET_COUNT; i++) {
        dpm_ui_set_bg_color(s_btn_presets[i],
            (g_dpm_settings.preset == i) ? DPM_COL_BTN_ACTIVE : DPM_COL_BTN);
    }

    char buf[320];
    snprintf(buf, sizeof(buf), "PRI: %s", dpm_math_unit_label(g_dpm_settings.pressure_unit));
    dpm_ui_set_label_text(s_lbl_u1, buf);
    snprintf(buf, sizeof(buf), "SEC: %s", dpm_math_unit_label(g_dpm_settings.secondary_unit));
    dpm_ui_set_label_text(s_lbl_u2, buf);
    dpm_ui_set_label_text(s_lbl_temp_u, g_dpm_settings.temp_unit_f ? "TEMP: F" : "TEMP: C");
    snprintf(buf, sizeof(buf), "EMA: %.1fs", (double)g_dpm_settings.ema_tau_s);
    dpm_ui_set_label_text(s_lbl_ema, buf);
    snprintf(buf, sizeof(buf), "ACQ: %uHz", (unsigned)g_dpm_settings.sample_rate_hz);
    dpm_ui_set_label_text(s_lbl_srate, buf);
    snprintf(buf, sizeof(buf), "SDP: %s", kSdpNames[g_dpm_settings.sdp_mode % 3U]);
    dpm_ui_set_label_text(s_lbl_sdpmode, buf);
    dpm_ui_set_label_text(s_lbl_pzero, g_dpm_settings.persist_zero ? "SAVE 0: ON" : "SAVE 0: OFF");

    snprintf(buf, sizeof(buf), "%u%%", (unsigned)g_dpm_settings.brightness);
    dpm_ui_set_label_text(s_lbl_bri, buf);
    if (g_dpm_settings.dim_timeout_s == 0U) {
        dpm_ui_set_label_text(s_lbl_dim, "DIM: OFF");
    } else {
        snprintf(buf, sizeof(buf), "DIM: %us", (unsigned)g_dpm_settings.dim_timeout_s);
        dpm_ui_set_label_text(s_lbl_dim, buf);
    }
    dpm_ui_set_label_text(s_lbl_bclick, g_dpm_settings.buzzer_click ? "CLICK: ON" : "CLICK: OFF");
    dpm_ui_set_label_text(s_lbl_balarm, g_dpm_settings.buzzer_alarm ? "ALM BP: ON" : "ALM BP: OFF");

    snprintf(buf, sizeof(buf), "BAT: %.2fV (%u%%)  Est: %.1fh  Cal: %.3f",
             (double)snap->battery.voltage_v, (unsigned)snap->battery.pct,
             (double)snap->battery.est_hours, (double)g_dpm_settings.bat_cal_factor);
    dpm_ui_set_label_text(s_lbl_bat_info, buf);

    if (!s_rtc_edit_inited && snap->rtc_online &&
        snap->rtc_local.year >= 2025U && snap->rtc_local.year <= 2049U) {
        s_ed_y = snap->rtc_local.year;
        s_ed_mo = snap->rtc_local.month;
        s_ed_d = snap->rtc_local.day;
        s_ed_h = snap->rtc_local.hour;
        s_ed_mi = snap->rtc_local.minute;
        s_rtc_edit_inited = true;
    }

    snprintf(buf, sizeof(buf), "NOW: %04u-%02u-%02u %02u:%02u:%02u [%s]",
             (unsigned)snap->rtc_local.year, (unsigned)snap->rtc_local.month,
             (unsigned)snap->rtc_local.day, (unsigned)snap->rtc_local.hour,
             (unsigned)snap->rtc_local.minute, (unsigned)snap->rtc_local.second,
             snap->rtc_time_valid ? "OK" : "SET");
    dpm_ui_set_label_text(s_lbl_rtc_now, buf);
    dpm_ui_set_text_color(s_lbl_rtc_now, snap->rtc_time_valid ? DPM_COL_TEXT : DPM_COL_AMBER);

    snprintf(buf, sizeof(buf), "UTC%+d %s",
             (int)(g_dpm_settings.utc_offset_min / 60),
             g_dpm_settings.timezone_label);
    dpm_ui_set_label_text(s_lbl_tz, buf);
    dpm_ui_set_label_text(s_lbl_dst, g_dpm_settings.dst_enabled ? "DST: ON +1h" : "DST: OFF");

    snprintf(buf, sizeof(buf), "EDIT: %04u-%02u-%02u %02u:%02u:00",
             (unsigned)s_ed_y, (unsigned)s_ed_mo, (unsigned)s_ed_d,
             (unsigned)s_ed_h, (unsigned)s_ed_mi);
    dpm_ui_set_label_text(s_lbl_rtc_ed, buf);

    if (snap->wifi_active) {
        dpm_ui_set_label_text(s_lbl_wifi_btn, "STOP PORTAL");
        dpm_ui_set_bg_color(s_btn_wifi, DPM_COL_RED_DARK);
        snprintf(buf, sizeof(buf), "%s\nhttp://%s/",
                 snap->wifi_softap ? "SoftAP" : "STA",
                 snap->wifi_ip[0] ? snap->wifi_ip : "...");
        dpm_ui_set_text_color(s_lbl_wifi_info, DPM_COL_ACCENT);
    } else if (snap->wifi_starting) {
        dpm_ui_set_label_text(s_lbl_wifi_btn, "STARTING..");
        dpm_ui_set_bg_color(s_btn_wifi, DPM_COL_AMBER_DARK);
        snprintf(buf, sizeof(buf), "Starting Wi-Fi...");
        dpm_ui_set_text_color(s_lbl_wifi_info, DPM_COL_AMBER);
    } else {
        dpm_ui_set_label_text(s_lbl_wifi_btn, "START PORTAL");
        dpm_ui_set_bg_color(s_btn_wifi, DPM_COL_GREEN_DARK);
        snprintf(buf, sizeof(buf), "Portal OFF\nSSID: %s",
                 g_dpm_settings.wifi_ssid[0] ? g_dpm_settings.wifi_ssid : "(SoftAP)");
        dpm_ui_set_text_color(s_lbl_wifi_info, DPM_COL_MUTED);
    }
    dpm_ui_set_label_text(s_lbl_wifi_info, buf);

    snprintf(buf, sizeof(buf),
             "%s  FIC v%s  LVGL v%d.%d.%d\n"
             "I2C0(err=%lu): TCA:%s RTC:%s TP:%s IMU:%s\n"
             "EXT: SDP:%s  VEML:%s  AS73:%s\n"
             "DRAM0:%luKB(blk %luKB) PSRAM:%luKB",
             DPM_FIRMWARE_VERSION, FIC_CORE_VERSION_STR,
             LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH,
             (unsigned long)snap->i2c0_errors,
             snap->tca9554_online ? "OK" : "--",
             snap->rtc_online ? "OK" : "--",
             snap->gt911_online ? "OK" : "--",
             snap->imu.online ? "OK" : "--",
             snap->pressure.online ? "OK" : "--",
             snap->veml.online ? "OK" : "--",
             snap->as7341.online ? "OK" : "--",
             (unsigned long)(snap->dram_free_bytes / 1024U),
             (unsigned long)(snap->dram_largest_bytes / 1024U),
             (unsigned long)(snap->psram_free_bytes / 1024U));
    dpm_ui_set_label_text(s_lbl_sys, buf);
}
