#include "dpm_ui_internal.h"
#include "../../user_config.h"
#include "../dpm_math/dpm_math.h"

#include <stdio.h>

static lv_obj_t *s_lbl_stats_body = NULL;
static lv_obj_t *s_lbl_sensor_id = NULL;
static lv_obj_t *s_btn_alarm_en = NULL;
static lv_obj_t *s_lbl_alarm_en = NULL;
static lv_obj_t *s_lbl_alarm_lo = NULL;
static lv_obj_t *s_lbl_alarm_hi = NULL;
static lv_obj_t *s_lbl_alarm_st = NULL;
static lv_obj_t *s_lbl_flow_val = NULL;
static lv_obj_t *s_lbl_flow_cfg = NULL;
static lv_obj_t *s_lbl_flow_unit = NULL;

static void btn_rst_stats_cb(lv_event_t *e)  { (void)e; dpm_beep(DPM_BEEP_CLICK); dpm_request_stats_reset(); }
static void btn_clr_zero_cb(lv_event_t *e)   { (void)e; dpm_beep(DPM_BEEP_CLICK); dpm_request_clear_tare(); }

static void btn_alarm_toggle_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    g_dpm_settings.alarm_enabled = !g_dpm_settings.alarm_enabled;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

static void step_alarm_lo_cb(lv_event_t *e)
{
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    float v = g_dpm_settings.alarm_low_pa + (float)delta;
    if (v < -500.0f) v = -500.0f;
    if (v > g_dpm_settings.alarm_high_pa - 1.0f) v = g_dpm_settings.alarm_high_pa - 1.0f;
    g_dpm_settings.alarm_low_pa = v;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

static void step_alarm_hi_cb(lv_event_t *e)
{
    int delta = (int)(intptr_t)lv_event_get_user_data(e);
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    float v = g_dpm_settings.alarm_high_pa + (float)delta;
    if (v > 500.0f) v = 500.0f;
    if (v < g_dpm_settings.alarm_low_pa + 1.0f) v = g_dpm_settings.alarm_low_pa + 1.0f;
    g_dpm_settings.alarm_high_pa = v;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

static void btn_flow_unit_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    g_dpm_settings.flow_metric = !g_dpm_settings.flow_metric;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

static void step_k_cb(lv_event_t *e)
{
    int delta_pct = (int)(intptr_t)lv_event_get_user_data(e);
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    float k = g_dpm_settings.pitot_k_factor + ((float)delta_pct * 0.01f);
    if (k < 0.50f) k = 0.50f;
    if (k > 1.50f) k = 1.50f;
    g_dpm_settings.pitot_k_factor = k;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

static void set_duct_preset_cb(lv_event_t *e)
{
    int area_x10 = (int)(intptr_t)lv_event_get_user_data(e);
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    g_dpm_settings.duct_area_cm2 = (float)area_x10 * 0.1f;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

void tile_stats_create(lv_obj_t *parent)
{
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(parent, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(parent, 10, 0);
    lv_obj_set_style_pad_row(parent, 10, 0);
    lv_obj_set_scroll_dir(parent, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(parent, LV_SCROLLBAR_MODE_AUTO);

    // Card 1: Session Statistics
    lv_obj_t *c1 = dpm_ui_make_card(parent, 456, 250, 10);
    dpm_ui_make_section_title(c1, "SESSION ANALYTICS (WELFORD 64-BIT)");

    s_lbl_stats_body = lv_label_create(c1);
    lv_obj_set_pos(s_lbl_stats_body, 0, 26);
    lv_obj_set_style_text_font(s_lbl_stats_body, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_stats_body, DPM_COL_TEXT, 0);
    lv_obj_set_style_text_line_space(s_lbl_stats_body, 5, 0);
    lv_label_set_text(s_lbl_stats_body, "No samples yet.");

    s_lbl_sensor_id = lv_label_create(c1);
    lv_obj_set_pos(s_lbl_sensor_id, 0, 152);
    lv_obj_set_width(s_lbl_sensor_id, 434);
    lv_label_set_long_mode(s_lbl_sensor_id, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(s_lbl_sensor_id, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_sensor_id, DPM_COL_MUTED, 0);
    lv_label_set_text(s_lbl_sensor_id, "SDP810: --");

    lv_obj_t *b_rst = dpm_ui_make_btn(c1, "RESET STATS", 206, 46, DPM_COL_BTN,
                                      &lv_font_montserrat_16, btn_rst_stats_cb, NULL, NULL);
    lv_obj_align(b_rst, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_t *b_cz = dpm_ui_make_btn(c1, "CLEAR ZERO", 206, 46, DPM_COL_BTN,
                                     &lv_font_montserrat_16, btn_clr_zero_cb, NULL, NULL);
    lv_obj_align(b_cz, LV_ALIGN_BOTTOM_RIGHT, 0, 0);

    // Card 2: Alarm Thresholds
    lv_obj_t *c2 = dpm_ui_make_card(parent, 456, 198, 10);
    dpm_ui_make_section_title(c2, "ALARM THRESHOLDS (PA)");

    s_lbl_alarm_st = lv_label_create(c2);
    lv_obj_align(s_lbl_alarm_st, LV_ALIGN_TOP_RIGHT, 0, 0);
    lv_obj_set_style_text_font(s_lbl_alarm_st, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_alarm_st, DPM_COL_MUTED, 0);
    lv_label_set_text(s_lbl_alarm_st, "OFF");

    s_btn_alarm_en = dpm_ui_make_btn(c2, "ALARM: OFF", 164, 44, DPM_COL_BTN,
                                     &lv_font_montserrat_16, btn_alarm_toggle_cb, NULL, &s_lbl_alarm_en);
    lv_obj_set_pos(s_btn_alarm_en, 0, 28);

    // Low threshold row (y = 82..126)
    lv_obj_t *b_lm5 = dpm_ui_make_btn(c2, "-10", 52, 42, DPM_COL_BTN, &lv_font_montserrat_16, step_alarm_lo_cb, (void *)(intptr_t)-10, NULL);
    lv_obj_set_pos(b_lm5, 0, 82);
    lv_obj_t *b_lm1 = dpm_ui_make_btn(c2, "-1", 44, 42, DPM_COL_BTN, &lv_font_montserrat_16, step_alarm_lo_cb, (void *)(intptr_t)-1, NULL);
    lv_obj_set_pos(b_lm1, 56, 82);
    s_lbl_alarm_lo = lv_label_create(c2);
    lv_obj_set_pos(s_lbl_alarm_lo, 106, 94);
    lv_obj_set_width(s_lbl_alarm_lo, 224);
    lv_label_set_long_mode(s_lbl_alarm_lo, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(s_lbl_alarm_lo, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_alarm_lo, DPM_COL_TEXT, 0);
    lv_label_set_text(s_lbl_alarm_lo, "LOW: -35 Pa");
    lv_obj_t *b_lp1 = dpm_ui_make_btn(c2, "+1", 44, 42, DPM_COL_BTN, &lv_font_montserrat_16, step_alarm_lo_cb, (void *)(intptr_t)1, NULL);
    lv_obj_set_pos(b_lp1, 334, 82);
    lv_obj_t *b_lp5 = dpm_ui_make_btn(c2, "+10", 52, 42, DPM_COL_BTN, &lv_font_montserrat_16, step_alarm_lo_cb, (void *)(intptr_t)10, NULL);
    lv_obj_set_pos(b_lp5, 382, 82);

    // High threshold row (y = 132..176)
    lv_obj_t *b_hm5 = dpm_ui_make_btn(c2, "-10", 52, 42, DPM_COL_BTN, &lv_font_montserrat_16, step_alarm_hi_cb, (void *)(intptr_t)-10, NULL);
    lv_obj_set_pos(b_hm5, 0, 132);
    lv_obj_t *b_hm1 = dpm_ui_make_btn(c2, "-1", 44, 42, DPM_COL_BTN, &lv_font_montserrat_16, step_alarm_hi_cb, (void *)(intptr_t)-1, NULL);
    lv_obj_set_pos(b_hm1, 56, 132);
    s_lbl_alarm_hi = lv_label_create(c2);
    lv_obj_set_pos(s_lbl_alarm_hi, 106, 144);
    lv_obj_set_width(s_lbl_alarm_hi, 224);
    lv_label_set_long_mode(s_lbl_alarm_hi, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(s_lbl_alarm_hi, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_alarm_hi, DPM_COL_TEXT, 0);
    lv_label_set_text(s_lbl_alarm_hi, "HIGH: -10 Pa");
    lv_obj_t *b_hp1 = dpm_ui_make_btn(c2, "+1", 44, 42, DPM_COL_BTN, &lv_font_montserrat_16, step_alarm_hi_cb, (void *)(intptr_t)1, NULL);
    lv_obj_set_pos(b_hp1, 334, 132);
    lv_obj_t *b_hp5 = dpm_ui_make_btn(c2, "+10", 52, 42, DPM_COL_BTN, &lv_font_montserrat_16, step_alarm_hi_cb, (void *)(intptr_t)10, NULL);
    lv_obj_set_pos(b_hp5, 382, 132);

    // Card 3: Pitot Air Velocity & Duct Flow
    lv_obj_t *c3 = dpm_ui_make_card(parent, 456, 250, 10);
    dpm_ui_make_section_title(c3, "PITOT VELOCITY & FLOW");

    lv_obj_t *b_fu = dpm_ui_make_btn(c3, "IMP FPM/CFM", 160, 40, DPM_COL_BTN,
                                     &lv_font_montserrat_16, btn_flow_unit_cb, NULL, &s_lbl_flow_unit);
    lv_obj_align(b_fu, LV_ALIGN_TOP_RIGHT, 0, -2);

    s_lbl_flow_val = lv_label_create(c3);
    lv_obj_set_pos(s_lbl_flow_val, 0, 42);
    lv_obj_set_style_text_font(s_lbl_flow_val, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(s_lbl_flow_val, DPM_COL_TEXT, 0);
    lv_label_set_text(s_lbl_flow_val, "0 FPM | 0.0 CFM");

    s_lbl_flow_cfg = lv_label_create(c3);
    lv_obj_set_pos(s_lbl_flow_cfg, 0, 88);
    lv_obj_set_style_text_font(s_lbl_flow_cfg, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_flow_cfg, DPM_COL_MUTED, 0);
    lv_label_set_text(s_lbl_flow_cfg, "K=1.00  Area=182.4 cm2  rho=1.20");

    // Horizontally scrollable round-duct quick presets
    lv_obj_t *drow = lv_obj_create(c3);
    lv_obj_set_pos(drow, 0, 118);
    lv_obj_set_size(drow, 434, 52);
    lv_obj_set_style_bg_opa(drow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(drow, 0, 0);
    lv_obj_set_style_pad_all(drow, 2, 0);
    lv_obj_set_style_pad_column(drow, 8, 0);
    lv_obj_set_flex_flow(drow, LV_FLEX_FLOW_ROW);
    lv_obj_set_scroll_dir(drow, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(drow, LV_SCROLLBAR_MODE_AUTO);

    const char *dnames[5] = { "4\" rd", "6\" rd", "8\" rd", "10\" rd", "12\" rd" };
    const int dareas_x10[5] = { 811, 1824, 3243, 5067, 7297 };
    for (int i = 0; i < 5; i++) {
        dpm_ui_make_btn(drow, dnames[i], 96, 44, DPM_COL_BTN, &lv_font_montserrat_16,
                        set_duct_preset_cb, (void *)(intptr_t)dareas_x10[i], NULL);
    }
    fic_ui_attach_scroll_indicators(drow, DPM_COL_ACCENT, DPM_COL_DIM);

    // K-factor adjustment row
    lv_obj_t *bk_m  = dpm_ui_make_btn(c3, "K-.05", 102, 46, DPM_COL_BTN, &lv_font_montserrat_16, step_k_cb, (void *)(intptr_t)-5, NULL);
    lv_obj_set_pos(bk_m, 0, 178);
    lv_obj_t *bk_m1 = dpm_ui_make_btn(c3, "K-.01", 102, 46, DPM_COL_BTN, &lv_font_montserrat_16, step_k_cb, (void *)(intptr_t)-1, NULL);
    lv_obj_set_pos(bk_m1, 110, 178);
    lv_obj_t *bk_p1 = dpm_ui_make_btn(c3, "K+.01", 102, 46, DPM_COL_BTN, &lv_font_montserrat_16, step_k_cb, (void *)(intptr_t)1, NULL);
    lv_obj_set_pos(bk_p1, 220, 178);
    lv_obj_t *bk_p  = dpm_ui_make_btn(c3, "K+.05", 102, 46, DPM_COL_BTN, &lv_font_montserrat_16, step_k_cb, (void *)(intptr_t)5, NULL);
    lv_obj_set_pos(bk_p, 330, 178);
}

void tile_stats_update(const DpmSnapshot_t *snap)
{
    const DpmPressureData_t *p = &snap->pressure;
    const uint8_t u = g_dpm_settings.pressure_unit;
    const char *ul = dpm_math_unit_label(u);

    char b_inst[20], b_mean[20], b_sd[20], b_rms[20], b_min[20], b_max[20], b_pp[20];
    dpm_math_format_pressure(b_inst, sizeof(b_inst), p->tared_pa, u, true, false);
    dpm_math_format_pressure(b_mean, sizeof(b_mean), p->mean_pa, u, true, false);
    dpm_math_format_pressure(b_sd,   sizeof(b_sd),   p->stddev_pa, u, false, false);
    dpm_math_format_pressure(b_rms,  sizeof(b_rms),  p->rms_pa, u, false, false);
    dpm_math_format_pressure(b_min,  sizeof(b_min),  p->min_pa, u, true, false);
    dpm_math_format_pressure(b_max,  sizeof(b_max),  p->max_pa, u, true, false);
    dpm_math_format_pressure(b_pp,   sizeof(b_pp),   p->peak_to_peak_pa, u, false, false);

    uint32_t elap_s = (p->session_start_ms > 0 && snap->uptime_ms >= p->session_start_ms)
                    ? ((snap->uptime_ms - p->session_start_ms) / 1000U) : 0U;

    char body[320];
    snprintf(body, sizeof(body),
             "INST: %s  MEAN: %s %s\n"
             "MIN: %s   MAX: %s   P-P: %s\n"
             "STDDEV: %s   RMS: %s %s\n"
             "N=%lu   CLIP=%lu   T=%02lu:%02lu\n"
             "ZERO: %+.2f Pa   ERRS: %lu",
             b_inst, b_mean, ul,
             b_min, b_max, b_pp,
             b_sd, b_rms, ul,
             (unsigned long)p->sample_count, (unsigned long)p->clip_count,
             (unsigned long)(elap_s / 60U), (unsigned long)(elap_s % 60U),
             (double)g_dpm_settings.zero_offset_pa, (unsigned long)p->read_errors);
    dpm_ui_set_label_text(s_lbl_stats_body, body);

    char idb[96];
    if (p->online) {
        snprintf(idb, sizeof(idb), "SDP810 SN=%s  Scale=%d LSB/Pa",
                 p->serial_hex, (int)p->scale_factor);
    } else {
        snprintf(idb, sizeof(idb), "SDP810 OFFLINE (I2C0 0x25)");
    }
    dpm_ui_set_label_text(s_lbl_sensor_id, idb);

    // Alarm card
    dpm_ui_set_label_text(s_lbl_alarm_en, g_dpm_settings.alarm_enabled ? "ALARM: ON" : "ALARM: OFF");
    dpm_ui_set_bg_color(s_btn_alarm_en, g_dpm_settings.alarm_enabled ? DPM_COL_BTN_ACTIVE : DPM_COL_BTN);

    char ab[64];
    snprintf(ab, sizeof(ab), "LO: %.0f Pa (%.2f in)",
             (double)g_dpm_settings.alarm_low_pa,
             (double)(g_dpm_settings.alarm_low_pa / DPM_PA_PER_INH2O));
    dpm_ui_set_label_text(s_lbl_alarm_lo, ab);

    snprintf(ab, sizeof(ab), "HI: %.0f Pa (%.2f in)",
             (double)g_dpm_settings.alarm_high_pa,
             (double)(g_dpm_settings.alarm_high_pa / DPM_PA_PER_INH2O));
    dpm_ui_set_label_text(s_lbl_alarm_hi, ab);

    if (!g_dpm_settings.alarm_enabled) {
        dpm_ui_set_label_text(s_lbl_alarm_st, "MUTED");
        dpm_ui_set_text_color(s_lbl_alarm_st, DPM_COL_MUTED);
    } else if (p->clipped) {
        dpm_ui_set_label_text(s_lbl_alarm_st, "OVER-RANGE!");
        dpm_ui_set_text_color(s_lbl_alarm_st, DPM_COL_RED);
    } else if (p->alarm_state != 0) {
        dpm_ui_set_label_text(s_lbl_alarm_st, (p->alarm_state < 0) ? "LOW TRIP" : "HIGH TRIP");
        dpm_ui_set_text_color(s_lbl_alarm_st, DPM_COL_RED);
    } else {
        dpm_ui_set_label_text(s_lbl_alarm_st, "NORMAL");
        dpm_ui_set_text_color(s_lbl_alarm_st, DPM_COL_GREEN);
    }

    // Pitot flow card
    char fb[96];
    if (g_dpm_settings.flow_metric) {
        dpm_ui_set_label_text(s_lbl_flow_unit, "MET m/s, m3/h");
        snprintf(fb, sizeof(fb), "%.2f m/s | %.1f m3/h",
                 (double)p->vel_mps, (double)p->flow_m3h);
    } else {
        dpm_ui_set_label_text(s_lbl_flow_unit, "IMP FPM/CFM");
        float fpm = p->vel_mps * 196.8504f;
        snprintf(fb, sizeof(fb), "%.0f FPM | %.1f CFM",
                 (double)fpm, (double)p->flow_cfm);
    }
    dpm_ui_set_label_text(s_lbl_flow_val, fb);

    float rho = dpm_math_air_density_kgm3(p->valid ? p->temp_c : 20.0f, DPM_STD_ATM_PA);
    snprintf(fb, sizeof(fb), "K=%.2f  Area=%.1f cm2  rho=%.3f kg/m3",
             (double)g_dpm_settings.pitot_k_factor,
             (double)g_dpm_settings.duct_area_cm2,
             (double)rho);
    dpm_ui_set_label_text(s_lbl_flow_cfg, fb);
}
