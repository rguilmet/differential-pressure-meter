#include "dpm_ui_internal.h"
#include "../../user_config.h"

#include <stdio.h>

static uint8_t   s_subtab = 0U;  // 0 = LUX (VEML7700), 1 = SPECTRUM (AS7341)
static lv_obj_t *s_btn_tab_lux = NULL;
static lv_obj_t *s_btn_tab_spec = NULL;
static lv_obj_t *s_btn_lhold = NULL;
static lv_obj_t *s_pane_lux = NULL;
static lv_obj_t *s_pane_spec = NULL;

// VEML7700 widgets
static lv_obj_t *s_lbl_lux_status = NULL;
static lv_obj_t *s_lbl_lux_val = NULL;
static lv_obj_t *s_lbl_lux_fc = NULL;
static lv_obj_t *s_lbl_lux_rel = NULL;
static lv_obj_t *s_lbl_lux_min = NULL;
static lv_obj_t *s_lbl_lux_avg = NULL;
static lv_obj_t *s_lbl_lux_max = NULL;
static lv_obj_t *s_lbl_lux_meta = NULL;
static lv_obj_t *s_btn_rel = NULL;
static lv_obj_t *s_lux_chart = NULL;
static lv_chart_series_t *s_lux_ser = NULL;
static uint32_t  s_last_lux_cnt = 0U;

// AS7341 widgets (8 visible + Clear + NIR = 10 vertical bars)
static lv_obj_t *s_lbl_spec_status = NULL;
static lv_obj_t *s_spec_bars[10] = {NULL};
static lv_obj_t *s_spec_vals[10] = {NULL};
static lv_obj_t *s_lbl_spec_cct = NULL;
static lv_obj_t *s_lbl_spec_flk = NULL;
static lv_obj_t *s_lbl_spec_meta = NULL;
static lv_obj_t *s_btn_as_led = NULL;
static lv_obj_t *s_lbl_as_led = NULL;

static const char *kBandNames[10] = {
    "415", "445", "480", "515", "555", "590", "630", "680", "CLR", "NIR"
};
static const uint32_t kBandColors[10] = {
    0x7C3AED, 0x3B82F6, 0x06B6D4, 0x10B981,
    0x84CC16, 0xFACC15, 0xF97316, 0xEF4444,
    0xE2E8F0, 0x94A3B8
};

static void apply_subtab(uint8_t idx)
{
    s_subtab = idx;
    dpm_ui_set_bg_color(s_btn_tab_lux, (idx == 0U) ? DPM_COL_BTN_ACTIVE : DPM_COL_BTN);
    dpm_ui_set_bg_color(s_btn_tab_spec, (idx == 1U) ? DPM_COL_BTN_ACTIVE : DPM_COL_BTN);
    if (idx == 0U) {
        lv_obj_set_hidden(s_pane_lux, false);
        lv_obj_set_hidden(s_pane_spec, true);
    } else {
        lv_obj_set_hidden(s_pane_lux, true);
        lv_obj_set_hidden(s_pane_spec, false);
    }
}

static void tab_lux_cb(lv_event_t *e)    { (void)e; dpm_beep(DPM_BEEP_CLICK); apply_subtab(0U); }
static void tab_spec_cb(lv_event_t *e)   { (void)e; dpm_beep(DPM_BEEP_CLICK); apply_subtab(1U); }
static void lhold_cb(lv_event_t *e)      { (void)e; dpm_beep(DPM_BEEP_CLICK); dpm_request_toggle_light_hold(); }
static void lrst_cb(lv_event_t *e)       { (void)e; dpm_beep(DPM_BEEP_CLICK); dpm_request_light_stats_reset(); }
static void lrel_cb(lv_event_t *e)       { (void)e; dpm_beep(DPM_BEEP_CLICK); dpm_request_light_rel_toggle(); }
static void rescan_cb(lv_event_t *e)     { (void)e; dpm_beep(DPM_BEEP_CLICK); dpm_request_i2c_rescan(); }

static void as_led_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_CLICK);
    dpm_request_as7341_led(!g_dpm_settings.as7341_led_enabled);
}

void tile_light_create(lv_obj_t *parent)
{
    lv_obj_set_scrollbar_mode(parent, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(parent, false);

    // Subtab header bar (y = 6..52)
    s_btn_tab_lux = dpm_ui_make_btn(parent, "LUX", 116, 46, DPM_COL_BTN_ACTIVE,
                                    &lv_font_montserrat_24, tab_lux_cb, NULL, NULL);
    lv_obj_set_pos(s_btn_tab_lux, 12, 6);

    s_btn_tab_spec = dpm_ui_make_btn(parent, "SPEC", 116, 46, DPM_COL_BTN,
                                     &lv_font_montserrat_24, tab_spec_cb, NULL, NULL);
    lv_obj_set_pos(s_btn_tab_spec, 136, 6);

    s_btn_lhold = dpm_ui_make_btn(parent, "HOLD", 108, 46, DPM_COL_BTN,
                                  &lv_font_montserrat_24, lhold_cb, NULL, NULL);
    lv_obj_set_pos(s_btn_lhold, 260, 6);

    lv_obj_t *brst = dpm_ui_make_btn(parent, "RST", 92, 46, DPM_COL_BTN,
                                     &lv_font_montserrat_24, lrst_cb, NULL, NULL);
    lv_obj_set_pos(brst, 376, 6);

    // ----- Subtab A: VEML7700 Ambient Lux -----
    s_pane_lux = lv_obj_create(parent);
    lv_obj_set_pos(s_pane_lux, 0, 56);
    lv_obj_set_size(s_pane_lux, 480, DPM_CONTENT_H - 56);
    lv_obj_set_style_bg_opa(s_pane_lux, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_pane_lux, 0, 0);
    lv_obj_set_style_pad_all(s_pane_lux, 0, 0);
    lv_obj_set_scrollbar_mode(s_pane_lux, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(s_pane_lux, false);

    lv_obj_t *lcard = dpm_ui_make_card(s_pane_lux, 456, 146, 10);
    lv_obj_set_pos(lcard, 12, 2);

    s_lbl_lux_status = lv_label_create(lcard);
    lv_obj_set_style_text_font(s_lbl_lux_status, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_lux_status, DPM_COL_AMBER, 0);
    lv_label_set_text(s_lbl_lux_status, "VEML7700 (0x10)");

    s_lbl_lux_val = lv_label_create(lcard);
    lv_obj_align(s_lbl_lux_val, LV_ALIGN_CENTER, -24, -2);
    lv_obj_set_style_text_font(s_lbl_lux_val, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_lbl_lux_val, DPM_COL_TEXT, 0);
    lv_label_set_text(s_lbl_lux_val, "---.-");

    lv_obj_t *lu = lv_label_create(lcard);
    lv_obj_align(lu, LV_ALIGN_RIGHT_MID, -8, -2);
    lv_obj_set_style_text_font(lu, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(lu, DPM_COL_AMBER, 0);
    lv_label_set_text(lu, "lux");

    s_lbl_lux_fc = lv_label_create(lcard);
    lv_obj_align(s_lbl_lux_fc, LV_ALIGN_BOTTOM_LEFT, 4, -1);
    lv_obj_set_style_text_font(s_lbl_lux_fc, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_lbl_lux_fc, DPM_COL_MUTED, 0);
    lv_label_set_text(s_lbl_lux_fc, "--.- fc");

    s_lbl_lux_rel = lv_label_create(lcard);
    lv_obj_align(s_lbl_lux_rel, LV_ALIGN_BOTTOM_RIGHT, -4, -1);
    lv_obj_set_style_text_font(s_lbl_lux_rel, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_lux_rel, DPM_COL_ACCENT, 0);
    lv_label_set_text(s_lbl_lux_rel, "");

    // MIN / AVG / MAX lux strip (y = 154..216)
    const char *lt[3] = { "MIN LUX", "AVG LUX", "MAX LUX" };
    lv_obj_t **lp[3] = { &s_lbl_lux_min, &s_lbl_lux_avg, &s_lbl_lux_max };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *mc = dpm_ui_make_card(s_pane_lux, 148, 62, 6);
        lv_obj_set_pos(mc, 12 + i * 154, 154);
        lv_obj_t *t = lv_label_create(mc);
        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 0);
        lv_obj_set_style_text_font(t, &lv_font_montserrat_16, 0);
        lv_obj_set_style_text_color(t, DPM_COL_MUTED, 0);
        lv_label_set_text(t, lt[i]);
        *lp[i] = lv_label_create(mc);
        lv_obj_align(*lp[i], LV_ALIGN_BOTTOM_MID, 0, -2);
        lv_obj_set_style_text_font(*lp[i], &lv_font_montserrat_24, 0);
        lv_obj_set_style_text_color(*lp[i], DPM_COL_TEXT, 0);
        lv_label_set_text(*lp[i], "--");
    }

    // Lux trend sparkline (y = 222..354)
    lv_obj_t *lcc = dpm_ui_make_card(s_pane_lux, 456, 132, 6);
    lv_obj_set_pos(lcc, 12, 222);
    s_lux_chart = lv_chart_create(lcc);
    lv_obj_set_size(s_lux_chart, 440, 118);
    lv_obj_center(s_lux_chart);
    lv_chart_set_type(s_lux_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(s_lux_chart, 60);
    lv_chart_set_axis_range(s_lux_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 1000);
    lv_obj_set_style_bg_color(s_lux_chart, DPM_COL_BG, 0);
    lv_obj_set_style_border_width(s_lux_chart, 0, 0);
    lv_obj_set_style_size(s_lux_chart, 0, 0, LV_PART_INDICATOR);
    s_lux_ser = lv_chart_add_series(s_lux_chart, DPM_COL_AMBER, LV_CHART_AXIS_PRIMARY_Y);

    // Metadata + large bottom buttons
    lv_obj_t *mcard = dpm_ui_make_card(s_pane_lux, 456, 58, 8);
    lv_obj_set_pos(mcard, 12, 360);
    s_lbl_lux_meta = lv_label_create(mcard);
    lv_obj_set_style_text_font(s_lbl_lux_meta, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_lux_meta, DPM_COL_MUTED, 0);
    lv_label_set_text(s_lbl_lux_meta, "ALS: --  WHT: --  Gain: --  IT: --");

    s_btn_rel = dpm_ui_make_btn(s_pane_lux, "SET REL REF", 220, 48, DPM_COL_BTN,
                                &lv_font_montserrat_16, lrel_cb, NULL, NULL);
    lv_obj_set_pos(s_btn_rel, 12, 424);
    lv_obj_t *b_rs1 = dpm_ui_make_btn(s_pane_lux, "RESCAN I2C", 220, 48, DPM_COL_BTN,
                                      &lv_font_montserrat_16, rescan_cb, NULL, NULL);
    lv_obj_set_pos(b_rs1, 248, 424);

    // ----- Subtab B: AS7341 11-Channel Spectral -----
    s_pane_spec = lv_obj_create(parent);
    lv_obj_set_pos(s_pane_spec, 0, 56);
    lv_obj_set_size(s_pane_spec, 480, DPM_CONTENT_H - 56);
    lv_obj_set_style_bg_opa(s_pane_spec, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_pane_spec, 0, 0);
    lv_obj_set_style_pad_all(s_pane_spec, 0, 0);
    lv_obj_set_scrollbar_mode(s_pane_spec, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(s_pane_spec, false);

    lv_obj_t *scard = dpm_ui_make_card(s_pane_spec, 456, 274, 8);
    lv_obj_set_pos(scard, 12, 2);

    s_lbl_spec_status = lv_label_create(scard);
    lv_obj_set_style_text_font(s_lbl_spec_status, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_spec_status, DPM_COL_ACCENT, 0);
    lv_label_set_text(s_lbl_spec_status, "AS7341 SPECTRAL (0x39)");

    for (int i = 0; i < 10; i++) {
        int32_t x = 4 + i * 43;
        s_spec_vals[i] = lv_label_create(scard);
        lv_obj_set_pos(s_spec_vals[i], x - 2, 26);
        lv_obj_set_width(s_spec_vals[i], 42);
        lv_obj_set_style_text_align(s_spec_vals[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(s_spec_vals[i], &lv_font_montserrat_16, 0);
        lv_obj_set_style_text_color(s_spec_vals[i], DPM_COL_MUTED, 0);
        lv_label_set_text(s_spec_vals[i], "0");

        lv_obj_t *bar = lv_bar_create(scard);
        lv_obj_set_pos(bar, x + 6, 48);
        lv_obj_set_size(bar, 26, 182);
        lv_bar_set_range(bar, 0, 1000);
        lv_bar_set_value(bar, 0, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(bar, DPM_COL_TRACK, LV_PART_MAIN);
        lv_obj_set_style_bg_color(bar, lv_color_hex(kBandColors[i]), LV_PART_INDICATOR);
        lv_obj_set_style_radius(bar, 4, LV_PART_MAIN);
        lv_obj_set_style_radius(bar, 4, LV_PART_INDICATOR);
        s_spec_bars[i] = bar;

        lv_obj_t *nl = lv_label_create(scard);
        lv_obj_set_pos(nl, x - 2, 236);
        lv_obj_set_width(nl, 42);
        lv_obj_set_style_text_align(nl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(nl, &lv_font_montserrat_16, 0);
        lv_obj_set_style_text_color(nl, lv_color_hex(kBandColors[i]), 0);
        lv_label_set_text(nl, kBandNames[i]);
    }

    // CCT + Flicker summary cards (y = 282..354)
    lv_obj_t *cct_c = dpm_ui_make_card(s_pane_spec, 222, 72, 8);
    lv_obj_set_pos(cct_c, 12, 282);
    lv_obj_t *ct = lv_label_create(cct_c);
    lv_obj_set_style_text_font(ct, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(ct, DPM_COL_MUTED, 0);
    lv_label_set_text(ct, "CCT (EST)");
    s_lbl_spec_cct = lv_label_create(cct_c);
    lv_obj_align(s_lbl_spec_cct, LV_ALIGN_BOTTOM_LEFT, 0, -2);
    lv_obj_set_style_text_font(s_lbl_spec_cct, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_lbl_spec_cct, DPM_COL_TEXT, 0);
    lv_label_set_text(s_lbl_spec_cct, "---- K");

    lv_obj_t *flk_c = dpm_ui_make_card(s_pane_spec, 222, 72, 8);
    lv_obj_set_pos(flk_c, 246, 282);
    lv_obj_t *ft = lv_label_create(flk_c);
    lv_obj_set_style_text_font(ft, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(ft, DPM_COL_MUTED, 0);
    lv_label_set_text(ft, "FLICKER");
    s_lbl_spec_flk = lv_label_create(flk_c);
    lv_obj_align(s_lbl_spec_flk, LV_ALIGN_BOTTOM_LEFT, 0, -2);
    lv_obj_set_style_text_font(s_lbl_spec_flk, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_lbl_spec_flk, DPM_COL_GREEN, 0);
    lv_label_set_text(s_lbl_spec_flk, "NONE");

    lv_obj_t *sm = dpm_ui_make_card(s_pane_spec, 456, 56, 8);
    lv_obj_set_pos(sm, 12, 360);
    s_lbl_spec_meta = lv_label_create(sm);
    lv_obj_set_style_text_font(s_lbl_spec_meta, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_spec_meta, DPM_COL_MUTED, 0);
    lv_label_set_text(s_lbl_spec_meta, "Gain: --x  ATIME: --  ASTEP: ---");

    s_btn_as_led = dpm_ui_make_btn(s_pane_spec, "LED: OFF", 220, 48, DPM_COL_BTN,
                                   &lv_font_montserrat_16, as_led_cb, NULL, &s_lbl_as_led);
    lv_obj_set_pos(s_btn_as_led, 12, 424);
    lv_obj_t *b_rs2 = dpm_ui_make_btn(s_pane_spec, "RESCAN I2C", 220, 48, DPM_COL_BTN,
                                      &lv_font_montserrat_16, rescan_cb, NULL, NULL);
    lv_obj_set_pos(b_rs2, 248, 424);

    apply_subtab(0U);
}

static void fmt_lux(char *buf, size_t sz, float lux)
{
    if (lux >= 10000.0f) snprintf(buf, sz, "%.0f", (double)lux);
    else if (lux >= 100.0f) snprintf(buf, sz, "%.1f", (double)lux);
    else if (lux >= 10.0f) snprintf(buf, sz, "%.2f", (double)lux);
    else snprintf(buf, sz, "%.3f", (double)lux);
}

void tile_light_update(const DpmSnapshot_t *snap)
{
    dpm_ui_set_bg_color(s_btn_lhold, snap->light_hold_active ? DPM_COL_AMBER_DARK : DPM_COL_BTN);

    char buf[96];
    if (s_subtab == 0U) {
        const DpmVemlData_t *v = &snap->veml;
        if (!v->online) {
            dpm_ui_set_label_text(s_lbl_lux_status, "VEML7700 OFFLINE (0x10) - RESCAN");
            dpm_ui_set_text_color(s_lbl_lux_status, DPM_COL_AMBER);
            dpm_ui_set_label_text(s_lbl_lux_val, "---.-");
            dpm_ui_set_text_color(s_lbl_lux_val, DPM_COL_DIM);
            dpm_ui_set_label_text(s_lbl_lux_fc, "--.- fc");
            dpm_ui_set_label_text(s_lbl_lux_rel, "");
            dpm_ui_set_label_text(s_lbl_lux_min, "--");
            dpm_ui_set_label_text(s_lbl_lux_avg, "--");
            dpm_ui_set_label_text(s_lbl_lux_max, "--");
            dpm_ui_set_label_text(s_lbl_lux_meta, "Plug VEML7700 on bottom I2C0 header...");
        } else if (v->valid) {
            dpm_ui_set_label_text(s_lbl_lux_status, v->saturated
                ? "VEML7700 ONLINE [SATURATED]"
                : (snap->light_hold_active ? "VEML7700 ONLINE [HOLD]" : "VEML7700 ONLINE (AUTO)"));
            dpm_ui_set_text_color(s_lbl_lux_status, v->saturated ? DPM_COL_RED : DPM_COL_GREEN);

            fmt_lux(buf, sizeof(buf), v->lux);
            dpm_ui_set_label_text(s_lbl_lux_val, buf);
            dpm_ui_set_text_color(s_lbl_lux_val, snap->light_hold_active ? DPM_COL_AMBER : DPM_COL_TEXT);

            snprintf(buf, sizeof(buf), "%.2f fc", (double)v->fc);
            dpm_ui_set_label_text(s_lbl_lux_fc, buf);

            if (v->rel_active && v->rel_ref_lux > 0.001f) {
                float pct = (v->lux / v->rel_ref_lux) * 100.0f;
                snprintf(buf, sizeof(buf), "REL %.1f%%", (double)pct);
                dpm_ui_set_label_text(s_lbl_lux_rel, buf);
                dpm_ui_set_bg_color(s_btn_rel, DPM_COL_BTN_ACTIVE);
            } else {
                dpm_ui_set_label_text(s_lbl_lux_rel, "");
                dpm_ui_set_bg_color(s_btn_rel, DPM_COL_BTN);
            }

            fmt_lux(buf, sizeof(buf), v->min_lux); dpm_ui_set_label_text(s_lbl_lux_min, buf);
            fmt_lux(buf, sizeof(buf), v->avg_lux); dpm_ui_set_label_text(s_lbl_lux_avg, buf);
            fmt_lux(buf, sizeof(buf), v->max_lux); dpm_ui_set_label_text(s_lbl_lux_max, buf);

            snprintf(buf, sizeof(buf), "ALS:%u  WHT:%u  G:%.2gx  IT:%ums",
                     (unsigned)v->als_raw, (unsigned)v->white_raw,
                     (double)v->gain_val, (unsigned)v->it_ms);
            dpm_ui_set_label_text(s_lbl_lux_meta, buf);

            if (v->sample_count != s_last_lux_cnt) {
                s_last_lux_cnt = v->sample_count;
                float hist[60];
                size_t n = dpm_get_lux_history(hist, 60U);
                if (n > 0U) {
                    float hi = 10.0f;
                    for (size_t i = 0; i < n; i++) if (hist[i] > hi) hi = hist[i];
                    lv_chart_set_axis_range(s_lux_chart, LV_CHART_AXIS_PRIMARY_Y, 0, (int32_t)(hi * 1.15f) + 1);
                    lv_chart_set_all_values(s_lux_chart, s_lux_ser, LV_CHART_POINT_NONE);
                    for (size_t i = 0; i < n; i++) {
                        lv_chart_set_next_value(s_lux_chart, s_lux_ser, (int32_t)hist[i]);
                    }
                    lv_chart_refresh(s_lux_chart);
                }
            }
        }
    } else {
        const DpmAs7341Data_t *a = &snap->as7341;
        dpm_ui_set_label_text(s_lbl_as_led, g_dpm_settings.as7341_led_enabled ? "LED: ON" : "LED: OFF");
        dpm_ui_set_bg_color(s_btn_as_led, g_dpm_settings.as7341_led_enabled ? DPM_COL_AMBER_DARK : DPM_COL_BTN);

        if (!a->online) {
            dpm_ui_set_label_text(s_lbl_spec_status, "AS7341 OFFLINE (0x39) - RESCAN");
            dpm_ui_set_text_color(s_lbl_spec_status, DPM_COL_AMBER);
            for (int i = 0; i < 10; i++) {
                if (lv_bar_get_value(s_spec_bars[i]) != 0) {
                    lv_bar_set_value(s_spec_bars[i], 0, LV_ANIM_OFF);
                }
                dpm_ui_set_label_text(s_spec_vals[i], "-");
            }
            dpm_ui_set_label_text(s_lbl_spec_cct, "---- K");
            dpm_ui_set_label_text(s_lbl_spec_flk, "N/A");
            dpm_ui_set_label_text(s_lbl_spec_meta, "Plug AS7341 on bottom I2C0 header...");
        } else if (a->valid) {
            dpm_ui_set_label_text(s_lbl_spec_status, a->saturated
                ? "AS7341 ONLINE [SATURATED]"
                : "AS7341 ONLINE (nm + CLR/NIR)");
            dpm_ui_set_text_color(s_lbl_spec_status, a->saturated ? DPM_COL_RED : DPM_COL_GREEN);

            uint16_t vals[10];
            uint16_t peak = 1U;
            for (int i = 0; i < 8; i++) {
                vals[i] = a->ch[i];
                if (vals[i] > peak) peak = vals[i];
            }
            vals[8] = a->clear_ch;
            vals[9] = a->nir_ch;
            uint16_t peak_all = peak;
            if (vals[8] > peak_all) peak_all = vals[8];
            if (vals[9] > peak_all) peak_all = vals[9];

            for (int i = 0; i < 10; i++) {
                int32_t scaled = (int32_t)(((uint32_t)vals[i] * 1000U) / peak_all);
                if (lv_bar_get_value(s_spec_bars[i]) != scaled) {
                    lv_bar_set_value(s_spec_bars[i], scaled, LV_ANIM_OFF);
                }
                if (vals[i] >= 1000U) snprintf(buf, sizeof(buf), "%uk", (unsigned)(vals[i] / 1000U));
                else snprintf(buf, sizeof(buf), "%u", (unsigned)vals[i]);
                dpm_ui_set_label_text(s_spec_vals[i], buf);
            }

            if (a->cct_est_k > 0.0f) {
                snprintf(buf, sizeof(buf), "%.0f K", (double)a->cct_est_k);
            } else {
                snprintf(buf, sizeof(buf), "---- K");
            }
            dpm_ui_set_label_text(s_lbl_spec_cct, buf);

            if (a->flicker_hz == 120U) {
                dpm_ui_set_label_text(s_lbl_spec_flk, "120 Hz");
                dpm_ui_set_text_color(s_lbl_spec_flk, DPM_COL_AMBER);
            } else if (a->flicker_hz == 100U) {
                dpm_ui_set_label_text(s_lbl_spec_flk, "100 Hz");
                dpm_ui_set_text_color(s_lbl_spec_flk, DPM_COL_AMBER);
            } else {
                dpm_ui_set_label_text(s_lbl_spec_flk, "NONE");
                dpm_ui_set_text_color(s_lbl_spec_flk, DPM_COL_GREEN);
            }

            snprintf(buf, sizeof(buf), "G:%.1fx  AT:%u  AS:%u  F:%lu",
                     (double)a->gain_x, (unsigned)a->atime, (unsigned)a->astep,
                     (unsigned long)a->sample_count);
            dpm_ui_set_label_text(s_lbl_spec_meta, buf);
        }
    }
}
