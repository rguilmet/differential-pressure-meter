#include "dpm_ui_internal.h"
#include "../../user_config.h"
#include "../dpm_math/dpm_math.h"

#include <esp_heap_caps.h>
#include <math.h>
#include <stdio.h>

static const uint32_t kWindowsSec[4] = { 30U, 120U, 600U, 1800U };
static const char    *kWinLabels[4]  = { "30s", "2m", "10m", "30m" };

static uint8_t  s_win_idx = 1U;  // Default 2 min
static bool     s_paused = false;
static bool     s_y_auto = true;

static lv_obj_t *s_btn_win[4] = {NULL};
static lv_obj_t *s_btn_pause = NULL;
static lv_obj_t *s_btn_yauto = NULL;
static lv_obj_t *s_chart = NULL;
static lv_chart_series_t *s_ser_max = NULL;
static lv_chart_series_t *s_ser_min = NULL;
static lv_chart_series_t *s_ser_inst = NULL;
static lv_chart_series_t *s_ser_ema = NULL;
static lv_obj_t *s_lbl_y_top = NULL;
static lv_obj_t *s_lbl_y_mid = NULL;
static lv_obj_t *s_lbl_y_bot = NULL;
static lv_obj_t *s_lbl_summary = NULL;

static uint32_t s_last_pt_ms = 0U;
static size_t   s_last_pt_n = 0U;
static uint8_t  s_last_win = 0xFFU;
static bool     s_last_y_auto = true;
static float    s_last_rng_pa = 0.0f;
static uint8_t  s_last_unit = 0xFFU;

static void win_btn_cb(lv_event_t *e)
{
    s_win_idx = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    dpm_beep(DPM_BEEP_CLICK);
    for (uint8_t i = 0; i < 4; i++) {
        dpm_ui_set_bg_color(s_btn_win[i], (i == s_win_idx) ? DPM_COL_BTN_ACTIVE : DPM_COL_BTN);
    }
}

static void pause_btn_cb(lv_event_t *e)
{
    (void)e;
    s_paused = !s_paused;
    dpm_beep(DPM_BEEP_CLICK);
    dpm_ui_set_bg_color(s_btn_pause, s_paused ? DPM_COL_AMBER_DARK : DPM_COL_BTN);
}

static void yauto_btn_cb(lv_event_t *e)
{
    (void)e;
    s_y_auto = !s_y_auto;
    dpm_beep(DPM_BEEP_CLICK);
    dpm_ui_set_bg_color(s_btn_yauto, s_y_auto ? DPM_COL_BTN_ACTIVE : DPM_COL_BTN);
}

void tile_chart_create(lv_obj_t *parent)
{
    lv_obj_set_scrollbar_mode(parent, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(parent, false);

    lv_obj_t *title = dpm_ui_make_section_title(parent, "PRESSURE TREND & ENVELOPE");
    lv_obj_set_pos(title, 14, 4);

    // Horizontally scrollable large timebase & control bar (y = 26..80)
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_set_pos(row, 8, 26);
    lv_obj_set_size(row, 464, 54);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 2, 0);
    lv_obj_set_style_pad_column(row, 8, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(row, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(row, LV_SCROLLBAR_MODE_AUTO);

    for (uint8_t i = 0; i < 4; i++) {
        s_btn_win[i] = dpm_ui_make_btn(row, kWinLabels[i], 82, 46,
                                       (i == s_win_idx) ? DPM_COL_BTN_ACTIVE : DPM_COL_BTN,
                                       &lv_font_montserrat_16, win_btn_cb, (void *)(uintptr_t)i, NULL);
    }
    s_btn_yauto = dpm_ui_make_btn(row, "AUTO Y", 96, 46, DPM_COL_BTN_ACTIVE,
                                  &lv_font_montserrat_16, yauto_btn_cb, NULL, NULL);
    s_btn_pause = dpm_ui_make_btn(row, "PAUSE", 96, 46, DPM_COL_BTN,
                                  &lv_font_montserrat_16, pause_btn_cb, NULL, NULL);
    fic_ui_attach_scroll_indicators(row, DPM_COL_ACCENT, DPM_COL_DIM);

    // Tall chart card (y = 84..420, h = 336)
    lv_obj_t *cc = dpm_ui_make_card(parent, 456, 336, 6);
    lv_obj_set_pos(cc, 12, 84);

    s_chart = lv_chart_create(cc);
    lv_obj_set_pos(s_chart, 78, 6);
    lv_obj_set_size(s_chart, 364, 294);
    lv_chart_set_type(s_chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(s_chart, DPM_GRAPH_POINTS);
    lv_chart_set_axis_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, -6400, 6400);
    lv_chart_set_div_line_count(s_chart, 5, 6);
    lv_obj_set_style_bg_color(s_chart, DPM_COL_BG, 0);
    lv_obj_set_style_border_color(s_chart, DPM_COL_CARD_BORDER, 0);
    lv_obj_set_style_border_width(s_chart, 1, 0);
    lv_obj_set_style_line_color(s_chart, DPM_COL_TRACK, LV_PART_MAIN);
    lv_obj_set_style_size(s_chart, 0, 0, LV_PART_INDICATOR);
    lv_obj_set_style_line_width(s_chart, 2, LV_PART_ITEMS);

    s_ser_max  = lv_chart_add_series(s_chart, DPM_COL_RED_DARK, LV_CHART_AXIS_PRIMARY_Y);
    s_ser_min  = lv_chart_add_series(s_chart, DPM_COL_BTN_ACTIVE, LV_CHART_AXIS_PRIMARY_Y);
    s_ser_inst = lv_chart_add_series(s_chart, DPM_COL_ACCENT, LV_CHART_AXIS_PRIMARY_Y);
    s_ser_ema  = lv_chart_add_series(s_chart, DPM_COL_AMBER, LV_CHART_AXIS_PRIMARY_Y);

    s_lbl_y_top = lv_label_create(cc);
    lv_obj_set_pos(s_lbl_y_top, 2, 8);
    lv_obj_set_style_text_font(s_lbl_y_top, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_y_top, DPM_COL_MUTED, 0);
    lv_label_set_text(s_lbl_y_top, "+64");

    s_lbl_y_mid = lv_label_create(cc);
    lv_obj_set_pos(s_lbl_y_mid, 2, 144);
    lv_obj_set_style_text_font(s_lbl_y_mid, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_y_mid, DPM_COL_MUTED, 0);
    lv_label_set_text(s_lbl_y_mid, "0");

    s_lbl_y_bot = lv_label_create(cc);
    lv_obj_set_pos(s_lbl_y_bot, 2, 280);
    lv_obj_set_style_text_font(s_lbl_y_bot, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_y_bot, DPM_COL_MUTED, 0);
    lv_label_set_text(s_lbl_y_bot, "-64");

    lv_obj_t *leg = lv_label_create(cc);
    lv_obj_align(leg, LV_ALIGN_BOTTOM_RIGHT, -4, -1);
    lv_obj_set_style_text_font(leg, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(leg, DPM_COL_MUTED, 0);
    lv_label_set_text(leg, "CYAN:INST  AMB:EMA  MIN/MAX");

    // Bottom window stats summary card (y = 426..530, h = 104)
    lv_obj_t *sc = dpm_ui_make_card(parent, 456, 104, 8);
    lv_obj_set_pos(sc, 12, 426);

    s_lbl_summary = lv_label_create(sc);
    lv_obj_set_style_text_font(s_lbl_summary, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_summary, DPM_COL_TEXT, 0);
    lv_obj_set_style_text_line_space(s_lbl_summary, 5, 0);
    lv_label_set_text(s_lbl_summary, "Waiting for pressure samples...");
}

void tile_chart_update(const DpmSnapshot_t *snap)
{
    if (s_paused) return;

    static DpmChartPoint_t *s_pts_psram = NULL;
    if (s_pts_psram == NULL) {
        s_pts_psram = (DpmChartPoint_t *)heap_caps_malloc(
            sizeof(DpmChartPoint_t) * DPM_GRAPH_POINTS,
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (s_pts_psram == NULL) return;
    }
    DpmChartPoint_t *pts = s_pts_psram;
    size_t n = dpm_get_pressure_history(pts, DPM_GRAPH_POINTS, kWindowsSec[s_win_idx]);
    const uint8_t u = g_dpm_settings.pressure_unit;
    const char *ul = dpm_math_unit_label(u);

    if (n == 0U) {
        dpm_ui_set_label_text(s_lbl_summary, snap->pressure.online
            ? "Accumulating trend history (1 Hz rolling buffer)..."
            : "SDP810 sensor not detected on I2C0 (0x25).");
        return;
    }

    uint32_t tail_t = pts[n - 1U].t_ms;
    bool chart_dirty = (tail_t != s_last_pt_ms || n != s_last_pt_n ||
                        s_win_idx != s_last_win || s_y_auto != s_last_y_auto ||
                        u != s_last_unit || fabsf(snap->active_range_pa - s_last_rng_pa) > 0.05f);

    float wmin = pts[0].min_pa;
    float wmax = pts[0].max_pa;
    for (size_t i = 1; i < n; i++) {
        if (pts[i].min_pa < wmin) wmin = pts[i].min_pa;
        if (pts[i].max_pa > wmax) wmax = pts[i].max_pa;
    }

    if (chart_dirty) {
        s_last_pt_ms = tail_t;
        s_last_pt_n = n;
        s_last_win = s_win_idx;
        s_last_y_auto = s_y_auto;
        s_last_unit = u;
        s_last_rng_pa = snap->active_range_pa;

        float y_lo_pa = -snap->active_range_pa;
        float y_hi_pa =  snap->active_range_pa;
        if (s_y_auto) {
            float span = wmax - wmin;
            float pad = (span < 1.0f) ? 1.0f : (span * 0.15f);
            y_lo_pa = wmin - pad;
            y_hi_pa = wmax + pad;
        }
        if (y_hi_pa - y_lo_pa < 0.5f) { y_lo_pa -= 0.5f; y_hi_pa += 0.5f; }

        lv_chart_set_axis_range(s_chart, LV_CHART_AXIS_PRIMARY_Y,
                                (int32_t)(y_lo_pa * 100.0f),
                                (int32_t)(y_hi_pa * 100.0f));
        lv_chart_set_all_values(s_chart, s_ser_max, LV_CHART_POINT_NONE);
        lv_chart_set_all_values(s_chart, s_ser_min, LV_CHART_POINT_NONE);
        lv_chart_set_all_values(s_chart, s_ser_inst, LV_CHART_POINT_NONE);
        lv_chart_set_all_values(s_chart, s_ser_ema, LV_CHART_POINT_NONE);
        for (size_t i = 0; i < n; i++) {
            lv_chart_set_next_value(s_chart, s_ser_max,  (int32_t)(pts[i].max_pa * 100.0f));
            lv_chart_set_next_value(s_chart, s_ser_min,  (int32_t)(pts[i].min_pa * 100.0f));
            lv_chart_set_next_value(s_chart, s_ser_inst, (int32_t)(pts[i].dp_pa * 100.0f));
            lv_chart_set_next_value(s_chart, s_ser_ema,  (int32_t)(pts[i].ema_pa * 100.0f));
        }
        lv_chart_refresh(s_chart);

        char b_hi[20], b_mid[20], b_lo[20];
        dpm_math_format_pressure(b_hi, sizeof(b_hi), y_hi_pa, u, true, true);
        dpm_math_format_pressure(b_mid, sizeof(b_mid), 0.5f * (y_hi_pa + y_lo_pa), u, true, true);
        dpm_math_format_pressure(b_lo, sizeof(b_lo), y_lo_pa, u, true, true);
        dpm_ui_set_label_text(s_lbl_y_top, b_hi);
        dpm_ui_set_label_text(s_lbl_y_mid, b_mid);
        dpm_ui_set_label_text(s_lbl_y_bot, b_lo);
    }

    char bn[20], be[20], bmin[20], bmax[20], bsp[20];
    dpm_math_format_pressure(bn, sizeof(bn), snap->pressure.tared_pa, u, true, true);
    dpm_math_format_pressure(be, sizeof(be), snap->pressure.ema_pa, u, true, true);
    dpm_math_format_pressure(bmin, sizeof(bmin), wmin, u, true, true);
    dpm_math_format_pressure(bmax, sizeof(bmax), wmax, u, true, true);
    dpm_math_format_pressure(bsp, sizeof(bsp), wmax - wmin, u, false, true);

    char sum[192];
    snprintf(sum, sizeof(sum),
             "NOW: %s %s   EMA: %s %s\n"
             "MIN: %s   MAX: %s\n"
             "SPAN: %s %s   WIN: %s (%u pts)",
             bn, ul, be, ul, bmin, bmax, bsp, ul, kWinLabels[s_win_idx], (unsigned)n);
    dpm_ui_set_label_text(s_lbl_summary, sum);
}
