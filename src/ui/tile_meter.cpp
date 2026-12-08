#include "dpm_ui_internal.h"
#include "../../user_config.h"
#include "../dpm_math/dpm_math.h"

#include <esp_heap_caps.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// Cached gauge state updated by tile_meter_update() and drawn in LV_EVENT_DRAW_MAIN
typedef struct {
    bool   online;
    bool   valid;
    bool   clipped;
    bool   hold;
    float  value_pa;
    float  ema_pa;
    float  min_pa;
    float  max_pa;
    float  range_pa;
    bool   has_target;
    float  target_lo_pa;
    float  target_hi_pa;
    bool   alarm_en;
    float  alarm_lo_pa;
    float  alarm_hi_pa;
    int8_t alarm_state;
} GaugeState_t;

static GaugeState_t s_gs = {};
static GaugeState_t s_drawn_gs = {};
static bool         s_has_drawn_gs = false;

static float        s_tick_cos[21];
static float        s_tick_sin[21];
static bool         s_ticks_inited = false;

static lv_obj_t *s_gauge_canvas = NULL;
static lv_obj_t *s_lbl_preset_hdr = NULL;
static lv_obj_t *s_lbl_state_badge = NULL;
static lv_obj_t *s_lbl_range_hdr = NULL;
static lv_obj_t *s_lbl_scale_min = NULL;
static lv_obj_t *s_lbl_scale_zero = NULL;
static lv_obj_t *s_lbl_scale_max = NULL;

static lv_obj_t *s_lbl_primary_val = NULL;
static lv_obj_t *s_lbl_primary_unit = NULL;
static lv_obj_t *s_lbl_secondary = NULL;
static lv_obj_t *s_lbl_temp = NULL;
static lv_obj_t *s_lbl_tare = NULL;

static lv_obj_t *s_lbl_min = NULL;
static lv_obj_t *s_lbl_avg = NULL;
static lv_obj_t *s_lbl_max = NULL;

static lv_obj_t *s_spark_chart = NULL;
static lv_chart_series_t *s_ser_inst = NULL;
static lv_chart_series_t *s_ser_ema = NULL;
static uint32_t  s_last_spark_pt_ms = 0U;
static size_t    s_last_spark_n = 0U;
static float     s_last_spark_rng = 0.0f;

static lv_obj_t *s_btn_auto = NULL;
static lv_obj_t *s_btn_hold = NULL;
static lv_obj_t *s_btn_rec = NULL;
static lv_obj_t *s_lbl_rec_btn = NULL;

// Map pressure in [-range, +range] to LVGL angle in [150, 390] deg (270 = 12 o'clock zero)
static float pa_to_angle_deg(float pa, float range_pa)
{
    if (range_pa < 0.1f) range_pa = 1.0f;
    float frac = pa / range_pa;
    if (frac < -1.0f) frac = -1.0f;
    if (frac >  1.0f) frac =  1.0f;
    return 270.0f + frac * 120.0f;
}

static bool gauge_needs_redraw(const GaugeState_t *a, const GaugeState_t *b)
{
    if (!s_has_drawn_gs) return true;
    if (a->online != b->online || a->valid != b->valid ||
        a->clipped != b->clipped || a->hold != b->hold ||
        a->has_target != b->has_target || a->alarm_en != b->alarm_en ||
        a->alarm_state != b->alarm_state) {
        return true;
    }
    if (fabsf(a->range_pa - b->range_pa) > 0.05f ||
        fabsf(a->target_lo_pa - b->target_lo_pa) > 0.1f ||
        fabsf(a->target_hi_pa - b->target_hi_pa) > 0.1f ||
        fabsf(a->alarm_lo_pa - b->alarm_lo_pa) > 0.1f ||
        fabsf(a->alarm_hi_pa - b->alarm_hi_pa) > 0.1f) {
        return true;
    }
    if (!a->valid) return false;

    const float deg_per_pa = 120.0f / (a->range_pa > 0.1f ? a->range_pa : 1.0f);
    if (fabsf(a->value_pa - b->value_pa) * deg_per_pa >= 0.25f) return true;
    if (fabsf(a->ema_pa - b->ema_pa) * deg_per_pa >= 0.35f)     return true;
    if (fabsf(a->min_pa - b->min_pa) * deg_per_pa >= 0.35f)     return true;
    if (fabsf(a->max_pa - b->max_pa) * deg_per_pa >= 0.35f)     return true;
    return false;
}

static void gauge_draw_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);

    if (!s_ticks_inited) {
        for (int i = -10; i <= 10; i++) {
            float rad = (270.0f + (float)i * 12.0f) * (float)(M_PI / 180.0);
            s_tick_cos[i + 10] = cosf(rad);
            s_tick_sin[i + 10] = sinf(rad);
        }
        s_ticks_inited = true;
    }

    const int32_t cx = (coords.x1 + coords.x2) / 2;
    const int32_t cy = coords.y1 + 128;
    const uint16_t r_outer = 104;
    const uint16_t r_env   = 86;

    // 1. Base semicircular track (240 deg: 150 -> 390)
    lv_draw_arc_dsc_t arc;
    lv_draw_arc_dsc_init(&arc);
    arc.center.x = cx;
    arc.center.y = cy;
    arc.radius = r_outer;
    arc.width = 14;
    arc.start_angle = 150.0f;
    arc.end_angle = 390.0f;
    arc.color = DPM_COL_TRACK;
    arc.opa = LV_OPA_COVER;
    arc.rounded = 1;
    lv_draw_arc(layer, &arc);

    // 2. Green preset target zone arc
    if (s_gs.has_target && s_gs.range_pa > 0.0f) {
        float a1 = pa_to_angle_deg(s_gs.target_lo_pa, s_gs.range_pa);
        float a2 = pa_to_angle_deg(s_gs.target_hi_pa, s_gs.range_pa);
        if (a2 > a1 + 1.0f) {
            arc.radius = r_outer;
            arc.width = 12;
            arc.start_angle = a1;
            arc.end_angle = a2;
            arc.color = DPM_COL_GREEN;
            arc.opa = LV_OPA_70;
            arc.rounded = 0;
            lv_draw_arc(layer, &arc);
        }
    }

    // 3. Red alarm zone overlays (when alarms enabled)
    if (s_gs.alarm_en && s_gs.range_pa > 0.0f) {
        float alo = pa_to_angle_deg(s_gs.alarm_lo_pa, s_gs.range_pa);
        float ahi = pa_to_angle_deg(s_gs.alarm_hi_pa, s_gs.range_pa);
        arc.radius = r_outer + 3;
        arc.width = 6;
        arc.color = DPM_COL_RED;
        arc.opa = LV_OPA_80;
        arc.rounded = 0;
        if (alo > 151.0f) {
            arc.start_angle = 150.0f;
            arc.end_angle = alo;
            lv_draw_arc(layer, &arc);
        }
        if (ahi < 389.0f) {
            arc.start_angle = ahi;
            arc.end_angle = 390.0f;
            lv_draw_arc(layer, &arc);
        }
    }

    // 4. Live Min / Max envelope arc since last reset
    if (s_gs.valid && s_gs.range_pa > 0.0f) {
        float amin = pa_to_angle_deg(s_gs.min_pa, s_gs.range_pa);
        float amax = pa_to_angle_deg(s_gs.max_pa, s_gs.range_pa);
        if (amax < amin) { float t = amin; amin = amax; amax = t; }
        if (amax - amin < 2.0f) { amin -= 1.0f; amax += 1.0f; }
        arc.radius = r_env;
        arc.width = 7;
        arc.start_angle = amin;
        arc.end_angle = amax;
        arc.color = DPM_COL_BTN_ACTIVE;
        arc.opa = LV_OPA_90;
        arc.rounded = 1;
        lv_draw_arc(layer, &arc);
    }

    // 5. Precomputed major & minor scale ticks
    lv_draw_line_dsc_t ln;
    lv_draw_line_dsc_init(&ln);
    ln.opa = LV_OPA_COVER;
    for (int i = -10; i <= 10; i++) {
        float c = s_tick_cos[i + 10];
        float s = s_tick_sin[i + 10];
        bool is_zero = (i == 0);
        bool is_major = (i % 5 == 0);
        float r0 = is_zero ? 66.0f : (is_major ? 70.0f : 76.0f);
        float r1 = 82.0f;
        ln.p1.x = (lv_value_precise_t)((float)cx + r0 * c);
        ln.p1.y = (lv_value_precise_t)((float)cy + r0 * s);
        ln.p2.x = (lv_value_precise_t)((float)cx + r1 * c);
        ln.p2.y = (lv_value_precise_t)((float)cy + r1 * s);
        ln.width = is_zero ? 3 : (is_major ? 2 : 1);
        ln.color = is_zero ? DPM_COL_TEXT : (is_major ? DPM_COL_MUTED : DPM_COL_DIM);
        lv_draw_line(layer, &ln);
    }

    // 6. EMA indicator tick on outer ring
    if (s_gs.valid && s_gs.range_pa > 0.0f) {
        float ema_deg = pa_to_angle_deg(s_gs.ema_pa, s_gs.range_pa);
        float rad = ema_deg * (float)(M_PI / 180.0);
        ln.p1.x = (lv_value_precise_t)((float)cx + 90.0f * cosf(rad));
        ln.p1.y = (lv_value_precise_t)((float)cy + 90.0f * sinf(rad));
        ln.p2.x = (lv_value_precise_t)((float)cx + 110.0f * cosf(rad));
        ln.p2.y = (lv_value_precise_t)((float)cy + 110.0f * sinf(rad));
        ln.width = 4;
        ln.color = DPM_COL_AMBER;
        ln.round_start = 1;
        ln.round_end = 1;
        lv_draw_line(layer, &ln);
    }

    // 7. Instantaneous pressure needle
    float ndeg = s_gs.valid ? pa_to_angle_deg(s_gs.value_pa, s_gs.range_pa) : 270.0f;
    float nrad = ndeg * (float)(M_PI / 180.0);
    lv_color_t ncol = DPM_COL_DIM;
    if (s_gs.valid) {
        if (s_gs.clipped || s_gs.alarm_state != 0) ncol = DPM_COL_RED;
        else if (s_gs.hold) ncol = DPM_COL_AMBER;
        else ncol = DPM_COL_TEXT;
    }
    ln.p1.x = (lv_value_precise_t)((float)cx - 14.0f * cosf(nrad));
    ln.p1.y = (lv_value_precise_t)((float)cy - 14.0f * sinf(nrad));
    ln.p2.x = (lv_value_precise_t)((float)cx + 94.0f * cosf(nrad));
    ln.p2.y = (lv_value_precise_t)((float)cy + 94.0f * sinf(nrad));
    ln.width = 5;
    ln.color = ncol;
    ln.round_start = 1;
    ln.round_end = 1;
    lv_draw_line(layer, &ln);

    // 8. Center pivot cap
    lv_draw_rect_dsc_t hub;
    lv_draw_rect_dsc_init(&hub);
    hub.radius = LV_RADIUS_CIRCLE;
    hub.bg_color = DPM_COL_ACCENT;
    hub.bg_opa = LV_OPA_COVER;
    hub.border_color = DPM_COL_BG;
    hub.border_width = 2;
    lv_area_t ha = { cx - 9, cy - 9, cx + 9, cy + 9 };
    lv_draw_rect(layer, &hub, &ha);
}

static void btn_rng_dec_cb(lv_event_t *e) { (void)e; dpm_beep(DPM_BEEP_CLICK); dpm_request_step_range(-1); }
static void btn_rng_inc_cb(lv_event_t *e) { (void)e; dpm_beep(DPM_BEEP_CLICK); dpm_request_step_range(+1); }
static void btn_auto_cb(lv_event_t *e)    { (void)e; dpm_beep(DPM_BEEP_CLICK); dpm_request_toggle_auto_range(); }
static void btn_zero_cb(lv_event_t *e)    { (void)e; dpm_request_zero_tare(); }
static void btn_rst_cb(lv_event_t *e)     { (void)e; dpm_beep(DPM_BEEP_CLICK); dpm_request_stats_reset(); }
static void btn_hold_cb(lv_event_t *e)    { (void)e; dpm_beep(DPM_BEEP_CLICK); dpm_request_toggle_hold(); }
static void btn_rec_cb(lv_event_t *e)     { (void)e; dpm_beep(DPM_BEEP_CLICK); dpm_request_toggle_log(); }

void tile_meter_create(lv_obj_t *parent)
{
    lv_obj_set_scrollbar_mode(parent, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(parent, false);

    // Header bar (y = 4..30)
    s_lbl_preset_hdr = lv_label_create(parent);
    lv_obj_set_pos(s_lbl_preset_hdr, 12, 6);
    lv_obj_set_style_text_font(s_lbl_preset_hdr, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_preset_hdr, DPM_COL_ACCENT, 0);
    lv_label_set_text(s_lbl_preset_hdr, "STOVE DRAFT");

    s_lbl_state_badge = lv_label_create(parent);
    lv_obj_align(s_lbl_state_badge, LV_ALIGN_TOP_MID, 14, 6);
    lv_obj_set_style_text_font(s_lbl_state_badge, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_state_badge, DPM_COL_AMBER, 0);
    lv_label_set_text(s_lbl_state_badge, "");

    s_lbl_range_hdr = lv_label_create(parent);
    lv_obj_align(s_lbl_range_hdr, LV_ALIGN_TOP_RIGHT, -12, 6);
    lv_obj_set_style_text_font(s_lbl_range_hdr, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_range_hdr, DPM_COL_MUTED, 0);
    lv_label_set_text(s_lbl_range_hdr, "+/-0.26 inH2O");

    // Analog Gauge Card (y = 32..226, h = 194)
    lv_obj_t *gcard = dpm_ui_make_card(parent, 456, 194, 0);
    lv_obj_set_pos(gcard, 12, 32);

    s_gauge_canvas = lv_obj_create(gcard);
    lv_obj_set_pos(s_gauge_canvas, 0, 0);
    lv_obj_set_size(s_gauge_canvas, 454, 192);
    lv_obj_set_style_bg_opa(s_gauge_canvas, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_gauge_canvas, 0, 0);
    lv_obj_set_scrollbar_mode(s_gauge_canvas, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(s_gauge_canvas, false);
    lv_obj_add_event_cb(s_gauge_canvas, gauge_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    s_lbl_scale_zero = lv_label_create(gcard);
    lv_obj_align(s_lbl_scale_zero, LV_ALIGN_TOP_MID, 0, 4);
    lv_obj_set_style_text_font(s_lbl_scale_zero, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_scale_zero, DPM_COL_SUBTEXT, 0);
    lv_label_set_text(s_lbl_scale_zero, "0");

    s_lbl_scale_min = lv_label_create(gcard);
    lv_obj_align(s_lbl_scale_min, LV_ALIGN_BOTTOM_LEFT, 16, -6);
    lv_obj_set_style_text_font(s_lbl_scale_min, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_scale_min, DPM_COL_MUTED, 0);
    lv_label_set_text(s_lbl_scale_min, "-0.26");

    s_lbl_scale_max = lv_label_create(gcard);
    lv_obj_align(s_lbl_scale_max, LV_ALIGN_BOTTOM_RIGHT, -16, -6);
    lv_obj_set_style_text_font(s_lbl_scale_max, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_scale_max, DPM_COL_MUTED, 0);
    lv_label_set_text(s_lbl_scale_max, "+0.26");

    // Primary Digital Readout Card (y = 232..342, h = 110)
    lv_obj_t *dcard = dpm_ui_make_card(parent, 456, 110, 8);
    lv_obj_set_pos(dcard, 12, 232);

    s_lbl_primary_val = lv_label_create(dcard);
    lv_obj_align(s_lbl_primary_val, LV_ALIGN_TOP_MID, -44, 4);
    lv_obj_set_style_text_font(s_lbl_primary_val, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(s_lbl_primary_val, DPM_COL_TEXT, 0);
    lv_label_set_text(s_lbl_primary_val, "--.---");

    s_lbl_primary_unit = lv_label_create(dcard);
    lv_obj_align(s_lbl_primary_unit, LV_ALIGN_TOP_RIGHT, -8, 18);
    lv_obj_set_style_text_font(s_lbl_primary_unit, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_lbl_primary_unit, DPM_COL_ACCENT, 0);
    lv_label_set_text(s_lbl_primary_unit, "inH2O");

    s_lbl_secondary = lv_label_create(dcard);
    lv_obj_align(s_lbl_secondary, LV_ALIGN_BOTTOM_LEFT, 4, -2);
    lv_obj_set_style_text_font(s_lbl_secondary, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_lbl_secondary, lv_color_hex(0x00FFAA), 0);
    lv_label_set_text(s_lbl_secondary, "--.-- Pa");

    s_lbl_tare = lv_label_create(dcard);
    lv_obj_align(s_lbl_tare, LV_ALIGN_BOTTOM_MID, 16, -4);
    lv_obj_set_style_text_font(s_lbl_tare, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_tare, DPM_COL_AMBER, 0);
    lv_label_set_text(s_lbl_tare, "");

    s_lbl_temp = lv_label_create(dcard);
    lv_obj_align(s_lbl_temp, LV_ALIGN_BOTTOM_RIGHT, -4, -2);
    lv_obj_set_style_text_font(s_lbl_temp, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_lbl_temp, DPM_COL_TEXT, 0);
    lv_label_set_text(s_lbl_temp, "--.- F");

    // 3-Column MIN / AVG / MAX Strip (y = 348..410, h = 62)
    const char *st_titles[3] = { "MIN", "AVG", "MAX" };
    lv_obj_t **st_ptrs[3] = { &s_lbl_min, &s_lbl_avg, &s_lbl_max };
    lv_color_t st_cols[3] = { lv_color_hex(0x60A5FA), DPM_COL_AMBER, lv_color_hex(0xF87171) };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *sc = dpm_ui_make_card(parent, 148, 62, 4);
        lv_obj_set_pos(sc, 12 + i * 154, 348);
        lv_obj_t *t = lv_label_create(sc);
        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 0);
        lv_obj_set_style_text_font(t, &lv_font_montserrat_16, 0);
        lv_obj_set_style_text_color(t, st_cols[i], 0);
        lv_label_set_text(t, st_titles[i]);

        *st_ptrs[i] = lv_label_create(sc);
        lv_obj_align(*st_ptrs[i], LV_ALIGN_BOTTOM_MID, 0, -2);
        lv_obj_set_style_text_font(*st_ptrs[i], &lv_font_montserrat_24, 0);
        lv_obj_set_style_text_color(*st_ptrs[i], DPM_COL_TEXT, 0);
        lv_label_set_text(*st_ptrs[i], "--");
    }

    // Compact Live Sparkline (y = 416..466, h = 50)
    lv_obj_t *ccard = dpm_ui_make_card(parent, 456, 50, 4);
    lv_obj_set_pos(ccard, 12, 416);

    s_spark_chart = lv_chart_create(ccard);
    lv_obj_set_pos(s_spark_chart, 2, 1);
    lv_obj_set_size(s_spark_chart, 444, 40);
    lv_chart_set_type(s_spark_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(s_spark_chart, DPM_SPARKLINE_POINTS);
    lv_chart_set_axis_range(s_spark_chart, LV_CHART_AXIS_PRIMARY_Y, -1000, 1000);
    lv_chart_set_div_line_count(s_spark_chart, 3, 6);
    lv_obj_set_style_bg_color(s_spark_chart, DPM_COL_BG, 0);
    lv_obj_set_style_border_width(s_spark_chart, 0, 0);
    lv_obj_set_style_line_color(s_spark_chart, DPM_COL_TRACK, LV_PART_MAIN);
    lv_obj_set_style_size(s_spark_chart, 0, 0, LV_PART_INDICATOR);
    lv_obj_set_style_line_width(s_spark_chart, 2, LV_PART_ITEMS);

    s_ser_inst = lv_chart_add_series(s_spark_chart, DPM_COL_ACCENT, LV_CHART_AXIS_PRIMARY_Y);
    s_ser_ema  = lv_chart_add_series(s_spark_chart, DPM_COL_AMBER, LV_CHART_AXIS_PRIMARY_Y);
    lv_chart_set_all_values(s_spark_chart, s_ser_inst, LV_CHART_POINT_NONE);
    lv_chart_set_all_values(s_spark_chart, s_ser_ema, LV_CHART_POINT_NONE);

    // Horizontally Scrollable Big-Button Action Bar (y = 472..532, h = 60)
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_pos(row, 0, 472);
    lv_obj_set_size(row, 480, 60);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_left(row, 12, 0);
    lv_obj_set_style_pad_right(row, 12, 0);
    lv_obj_set_style_pad_top(row, 4, 0);
    lv_obj_set_style_pad_bottom(row, 4, 0);
    lv_obj_set_style_pad_column(row, 10, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(row, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(row, LV_SCROLLBAR_MODE_AUTO);

    dpm_ui_make_btn(row, "ZERO",  110, 50, DPM_COL_BTN_ACTIVE, &lv_font_montserrat_24, btn_zero_cb, NULL, NULL);
    s_btn_hold = dpm_ui_make_btn(row, "HOLD", 110, 50, DPM_COL_BTN, &lv_font_montserrat_24, btn_hold_cb, NULL, NULL);
    s_btn_rec  = dpm_ui_make_btn(row, "REC",  110, 50, DPM_COL_GREEN_DARK, &lv_font_montserrat_24, btn_rec_cb, NULL, &s_lbl_rec_btn);
    s_btn_auto = dpm_ui_make_btn(row, "AUTO", 110, 50, DPM_COL_BTN_ACTIVE, &lv_font_montserrat_24, btn_auto_cb, NULL, NULL);
    dpm_ui_make_btn(row, "RNG -", 110, 50, DPM_COL_BTN, &lv_font_montserrat_24, btn_rng_dec_cb, NULL, NULL);
    dpm_ui_make_btn(row, "RNG +", 110, 50, DPM_COL_BTN, &lv_font_montserrat_24, btn_rng_inc_cb, NULL, NULL);
    dpm_ui_make_btn(row, "RST",   100, 50, DPM_COL_BTN, &lv_font_montserrat_24, btn_rst_cb, NULL, NULL);
    fic_ui_attach_scroll_indicators(row, DPM_COL_ACCENT, DPM_COL_DIM);
}

void tile_meter_update(const DpmSnapshot_t *snap)
{
    const DpmPresetSpec_t *ps = dpm_math_get_preset(g_dpm_settings.preset);
    const uint8_t u1 = g_dpm_settings.pressure_unit;
    const uint8_t u2 = g_dpm_settings.secondary_unit;
    const float rng_pa = (snap->active_range_pa > 0.1f) ? snap->active_range_pa : 64.0f;

    dpm_ui_set_label_text(s_lbl_preset_hdr, ps->name);

    char buf[48];
    dpm_math_format_range(buf, sizeof(buf), rng_pa, u1);
    dpm_ui_set_label_text(s_lbl_range_hdr, buf);

    if (!snap->pressure.online) {
        dpm_ui_set_label_text(s_lbl_state_badge, "NO SDP810");
        dpm_ui_set_text_color(s_lbl_state_badge, DPM_COL_AMBER);
    } else if (snap->pressure.clipped) {
        dpm_ui_set_label_text(s_lbl_state_badge, "OVER-RNG!");
        dpm_ui_set_text_color(s_lbl_state_badge, DPM_COL_RED);
    } else if (snap->pressure.alarm_state < 0) {
        dpm_ui_set_label_text(s_lbl_state_badge, "LOW ALARM");
        dpm_ui_set_text_color(s_lbl_state_badge, DPM_COL_RED);
    } else if (snap->pressure.alarm_state > 0) {
        dpm_ui_set_label_text(s_lbl_state_badge, "HIGH ALARM");
        dpm_ui_set_text_color(s_lbl_state_badge, DPM_COL_RED);
    } else if (snap->hold_active) {
        dpm_ui_set_label_text(s_lbl_state_badge, "[HOLD]");
        dpm_ui_set_text_color(s_lbl_state_badge, DPM_COL_AMBER);
    } else {
        dpm_ui_set_label_text(s_lbl_state_badge, "");
    }

    // Scale end labels
    dpm_math_format_pressure(buf, sizeof(buf), -rng_pa, u1, true, true);
    dpm_ui_set_label_text(s_lbl_scale_min, buf);
    dpm_math_format_pressure(buf, sizeof(buf), rng_pa, u1, true, true);
    dpm_ui_set_label_text(s_lbl_scale_max, buf);

    // Dirty-checked analog gauge state
    s_gs.online = snap->pressure.online;
    s_gs.valid = snap->pressure.online && snap->pressure.valid;
    s_gs.clipped = snap->pressure.clipped;
    s_gs.hold = snap->hold_active;
    s_gs.value_pa = snap->pressure.tared_pa;
    s_gs.ema_pa = snap->pressure.ema_pa;
    s_gs.min_pa = snap->pressure.min_pa;
    s_gs.max_pa = snap->pressure.max_pa;
    s_gs.range_pa = rng_pa;
    s_gs.has_target = ps->has_target_zone;
    s_gs.target_lo_pa = ps->target_low_pa;
    s_gs.target_hi_pa = ps->target_high_pa;
    s_gs.alarm_en = g_dpm_settings.alarm_enabled;
    s_gs.alarm_lo_pa = g_dpm_settings.alarm_low_pa;
    s_gs.alarm_hi_pa = g_dpm_settings.alarm_high_pa;
    s_gs.alarm_state = snap->pressure.alarm_state;
    if (gauge_needs_redraw(&s_gs, &s_drawn_gs)) {
        s_drawn_gs = s_gs;
        s_has_drawn_gs = true;
        lv_obj_invalidate(s_gauge_canvas);
    }

    // Primary & secondary digital readouts
    dpm_ui_set_label_text(s_lbl_primary_unit, dpm_math_unit_label(u1));
    if (s_gs.valid) {
        dpm_math_format_pressure(buf, sizeof(buf), snap->pressure.tared_pa, u1, true, false);
        dpm_ui_set_label_text(s_lbl_primary_val, buf);
        if (snap->pressure.clipped || snap->pressure.alarm_state != 0) {
            dpm_ui_set_text_color(s_lbl_primary_val, DPM_COL_RED);
        } else if (snap->hold_active) {
            dpm_ui_set_text_color(s_lbl_primary_val, DPM_COL_AMBER);
        } else {
            dpm_ui_set_text_color(s_lbl_primary_val, DPM_COL_TEXT);
        }

        char v2[24];
        dpm_math_format_pressure(v2, sizeof(v2), snap->pressure.tared_pa, u2, true, false);
        snprintf(buf, sizeof(buf), "%s %s", v2, dpm_math_unit_label(u2));
        dpm_ui_set_label_text(s_lbl_secondary, buf);

        dpm_math_format_temp(buf, sizeof(buf), snap->pressure.temp_c, g_dpm_settings.temp_unit_f);
        dpm_ui_set_label_text(s_lbl_temp, buf);

        dpm_math_format_pressure(buf, sizeof(buf), snap->pressure.min_pa, u1, true, true);
        dpm_ui_set_label_text(s_lbl_min, buf);
        dpm_math_format_pressure(buf, sizeof(buf), snap->pressure.ema_pa, u1, true, true);
        dpm_ui_set_label_text(s_lbl_avg, buf);
        dpm_math_format_pressure(buf, sizeof(buf), snap->pressure.max_pa, u1, true, true);
        dpm_ui_set_label_text(s_lbl_max, buf);
    } else {
        dpm_ui_set_label_text(s_lbl_primary_val, "--.---");
        dpm_ui_set_text_color(s_lbl_primary_val, DPM_COL_DIM);
        snprintf(buf, sizeof(buf), "--.-- %s", dpm_math_unit_label(u2));
        dpm_ui_set_label_text(s_lbl_secondary, buf);
        dpm_ui_set_label_text(s_lbl_temp, g_dpm_settings.temp_unit_f ? "--.- F" : "--.- C");
        dpm_ui_set_label_text(s_lbl_min, "--");
        dpm_ui_set_label_text(s_lbl_avg, "--");
        dpm_ui_set_label_text(s_lbl_max, "--");
    }

    if (fabsf(g_dpm_settings.zero_offset_pa) >= 0.005f) {
        snprintf(buf, sizeof(buf), "Z:%+.2f", (double)g_dpm_settings.zero_offset_pa);
        dpm_ui_set_label_text(s_lbl_tare, buf);
    } else {
        dpm_ui_set_label_text(s_lbl_tare, "");
    }

    // Sparkline redraw strictly when 1-Hz history tail or scale changes (PSRAM buffer saves 1.2 KB task stack)
    static DpmChartPoint_t *s_spark_pts = NULL;
    if (s_spark_pts == NULL) {
        s_spark_pts = (DpmChartPoint_t *)heap_caps_malloc(
            sizeof(DpmChartPoint_t) * DPM_SPARKLINE_POINTS,
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (s_spark_pts != NULL) {
        DpmChartPoint_t *pts = s_spark_pts;
        size_t n = dpm_get_pressure_history(pts, DPM_SPARKLINE_POINTS, 60U);
        uint32_t tail_t = (n > 0U) ? pts[n - 1U].t_ms : 0U;
        if (n > 0U && (tail_t != s_last_spark_pt_ms || n != s_last_spark_n || fabsf(rng_pa - s_last_spark_rng) > 0.05f)) {
            s_last_spark_pt_ms = tail_t;
            s_last_spark_n = n;
            s_last_spark_rng = rng_pa;
            int32_t y_hi = (int32_t)(rng_pa * 100.0f);
            if (y_hi < 100) y_hi = 100;
            lv_chart_set_axis_range(s_spark_chart, LV_CHART_AXIS_PRIMARY_Y, -y_hi, y_hi);
            lv_chart_set_all_values(s_spark_chart, s_ser_inst, LV_CHART_POINT_NONE);
            lv_chart_set_all_values(s_spark_chart, s_ser_ema, LV_CHART_POINT_NONE);
            for (size_t i = 0; i < n; i++) {
                lv_chart_set_next_value(s_spark_chart, s_ser_inst, (int32_t)(pts[i].dp_pa * 100.0f));
                lv_chart_set_next_value(s_spark_chart, s_ser_ema,  (int32_t)(pts[i].ema_pa * 100.0f));
            }
            lv_chart_refresh(s_spark_chart);
        }
    }

    // Change-checked button states
    dpm_ui_set_bg_color(s_btn_auto, g_dpm_settings.auto_range ? DPM_COL_BTN_ACTIVE : DPM_COL_BTN);
    dpm_ui_set_bg_color(s_btn_hold, snap->hold_active ? DPM_COL_AMBER_DARK : DPM_COL_BTN);
    dpm_ui_set_bg_color(s_btn_rec, snap->log_active ? DPM_COL_RED_DARK : DPM_COL_GREEN_DARK);
    dpm_ui_set_label_text(s_lbl_rec_btn, snap->log_active ? "STOP" : "REC");
}
