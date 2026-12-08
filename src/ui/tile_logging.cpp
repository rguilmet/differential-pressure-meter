#include "dpm_ui_internal.h"
#include "../dpm_math/dpm_math.h"

#include <stdio.h>

static const uint8_t kRatesHz[6] = { 1, 2, 5, 10, 20, 50 };
static const char   *kModeNames[3] = { "PRESSURE", "LIGHT", "COMBINED" };

static lv_obj_t *s_lbl_storage = NULL;
static lv_obj_t *s_btn_modes[3] = {NULL};
static lv_obj_t *s_btn_rates[6] = {NULL};
static lv_obj_t *s_btn_rec = NULL;
static lv_obj_t *s_lbl_rec = NULL;
static lv_obj_t *s_lbl_snap = NULL;
static lv_obj_t *s_btn_tags[DPM_NUM_TAGS_PER_PRESET] = {NULL};
static lv_obj_t *s_lbl_tags[DPM_NUM_TAGS_PER_PRESET] = {NULL};
static lv_obj_t *s_lbl_session = NULL;
static lv_obj_t *s_btn_ser = NULL;
static lv_obj_t *s_lbl_ser = NULL;
static lv_obj_t *s_btn_autolog = NULL;
static lv_obj_t *s_lbl_autolog = NULL;

static void mode_cb(lv_event_t *e)
{
    uint8_t m = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    g_dpm_settings.log_mode = m;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

static void rate_cb(lv_event_t *e)
{
    uint8_t hz = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    g_dpm_settings.log_rate_hz = hz;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

static void tag_cb(lv_event_t *e)
{
    uint8_t idx = (uint8_t)(uintptr_t)lv_event_get_user_data(e);
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    g_dpm_settings.active_tag_idx = idx;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

static void rec_toggle_cb(lv_event_t *e)  { (void)e; dpm_beep(DPM_BEEP_CLICK); dpm_request_toggle_log(); }
static void snap_btn_cb(lv_event_t *e)    { (void)e; dpm_request_snapshot_point(); }
static void ser_toggle_cb(lv_event_t *e)  { (void)e; dpm_beep(DPM_BEEP_CLICK); dpm_request_toggle_serial_log(); }

static void autolog_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_CLICK);
    dpm_settings_lock(0);
    g_dpm_settings.auto_log_boot = !g_dpm_settings.auto_log_boot;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

void tile_logging_create(lv_obj_t *parent)
{
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(parent, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(parent, 10, 0);
    lv_obj_set_style_pad_row(parent, 10, 0);
    lv_obj_set_scroll_dir(parent, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(parent, LV_SCROLLBAR_MODE_AUTO);

    // Storage Card
    lv_obj_t *sc = dpm_ui_make_card(parent, 456, 76, 10);
    dpm_ui_make_section_title(sc, "STORAGE (SD_MMC + FFAT)");
    s_lbl_storage = lv_label_create(sc);
    lv_obj_set_pos(s_lbl_storage, 0, 26);
    lv_obj_set_style_text_font(s_lbl_storage, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_storage, DPM_COL_TEXT, 0);
    lv_label_set_text(s_lbl_storage, "Checking storage...");

    // Log Mode & Rate Card
    lv_obj_t *mc = dpm_ui_make_card(parent, 456, 152, 10);
    dpm_ui_make_section_title(mc, "CSV STREAM MODE & RATE");

    for (uint8_t i = 0; i < 3; i++) {
        s_btn_modes[i] = dpm_ui_make_btn(mc, kModeNames[i], 140, 44, DPM_COL_BTN,
                                         &lv_font_montserrat_16, mode_cb, (void *)(uintptr_t)i, NULL);
        lv_obj_set_pos(s_btn_modes[i], i * 147, 26);
    }

    lv_obj_t *rrow = lv_obj_create(mc);
    lv_obj_set_pos(rrow, 0, 78);
    lv_obj_set_size(rrow, 434, 52);
    lv_obj_set_style_bg_opa(rrow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(rrow, 0, 0);
    lv_obj_set_style_pad_all(rrow, 2, 0);
    lv_obj_set_style_pad_column(rrow, 8, 0);
    lv_obj_set_flex_flow(rrow, LV_FLEX_FLOW_ROW);
    lv_obj_set_scroll_dir(rrow, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(rrow, LV_SCROLLBAR_MODE_AUTO);

    for (uint8_t i = 0; i < 6; i++) {
        char rl[12];
        snprintf(rl, sizeof(rl), "%u Hz", (unsigned)kRatesHz[i]);
        s_btn_rates[i] = dpm_ui_make_btn(rrow, rl, 86, 44, DPM_COL_BTN,
                                         &lv_font_montserrat_16, rate_cb, (void *)(uintptr_t)kRatesHz[i], NULL);
    }
    fic_ui_attach_scroll_indicators(rrow, DPM_COL_ACCENT, DPM_COL_DIM);

    // Primary Record & Snapshot Action Row
    lv_obj_t *arow = lv_obj_create(parent);
    lv_obj_set_size(arow, 456, 56);
    lv_obj_set_style_bg_opa(arow, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(arow, 0, 0);
    lv_obj_set_style_pad_all(arow, 0, 0);
    lv_obj_set_scrollbar_mode(arow, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(arow, false);

    s_btn_rec = dpm_ui_make_btn(arow, "START REC", 222, 54, DPM_COL_GREEN_DARK,
                                &lv_font_montserrat_24, rec_toggle_cb, NULL, &s_lbl_rec);
    lv_obj_set_pos(s_btn_rec, 0, 0);
    lv_obj_set_style_border_color(s_btn_rec, DPM_COL_GREEN, 0);

    lv_obj_t *bsnap = dpm_ui_make_btn(arow, "SNAP (0)", 222, 54, DPM_COL_BTN_ACTIVE,
                                      &lv_font_montserrat_24, snap_btn_cb, NULL, &s_lbl_snap);
    lv_obj_set_pos(bsnap, 234, 0);
    lv_obj_set_style_border_color(bsnap, DPM_COL_ACCENT, 0);

    // Preset-aware Tag Grid (2x3)
    lv_obj_t *tc = dpm_ui_make_card(parent, 456, 146, 10);
    dpm_ui_make_section_title(tc, "ACTIVE NOTE TAG");

    for (uint8_t i = 0; i < DPM_NUM_TAGS_PER_PRESET; i++) {
        int col = i % 3;
        int row = i / 3;
        s_btn_tags[i] = dpm_ui_make_btn(tc, "TAG", 140, 44, DPM_COL_BTN,
                                        &lv_font_montserrat_16, tag_cb, (void *)(uintptr_t)i, &s_lbl_tags[i]);
        lv_obj_set_pos(s_btn_tags[i], col * 147, 26 + row * 50);
    }

    // Session Status & Serial Diagnostic Log Card
    lv_obj_t *lc = dpm_ui_make_card(parent, 456, 180, 10);
    dpm_ui_make_section_title(lc, "SESSION STATUS");

    s_lbl_session = lv_label_create(lc);
    lv_obj_set_pos(s_lbl_session, 0, 26);
    lv_obj_set_style_text_font(s_lbl_session, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_session, DPM_COL_TEXT, 0);
    lv_obj_set_style_text_line_space(s_lbl_session, 5, 0);
    lv_label_set_text(s_lbl_session, "Idle. Tap START REC for CSV.");

    s_btn_ser = dpm_ui_make_btn(lc, "SER LOG: ON", 212, 46, DPM_COL_BTN,
                                &lv_font_montserrat_16, ser_toggle_cb, NULL, &s_lbl_ser);
    lv_obj_align(s_btn_ser, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    s_btn_autolog = dpm_ui_make_btn(lc, "BOOT LOG: OFF", 212, 46, DPM_COL_BTN,
                                    &lv_font_montserrat_16, autolog_cb, NULL, &s_lbl_autolog);
    lv_obj_align(s_btn_autolog, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
}

void tile_logging_update(const DpmSnapshot_t *snap)
{
    char buf[192];
    if (snap->sd_mounted) {
        snprintf(buf, sizeof(buf), "SD: %llu/%llu MB   FFat: %llu KB",
                 (unsigned long long)snap->sd_free_mb,
                 (unsigned long long)snap->sd_total_mb,
                 (unsigned long long)snap->ffat_free_kb);
        dpm_ui_set_text_color(s_lbl_storage, DPM_COL_GREEN);
    } else if (snap->ffat_mounted) {
        snprintf(buf, sizeof(buf), "SD: NONE   FFat: %llu KB free",
                 (unsigned long long)snap->ffat_free_kb);
        dpm_ui_set_text_color(s_lbl_storage, DPM_COL_AMBER);
    } else {
        snprintf(buf, sizeof(buf), "NO STORAGE MOUNTED");
        dpm_ui_set_text_color(s_lbl_storage, DPM_COL_RED);
    }
    dpm_ui_set_label_text(s_lbl_storage, buf);

    for (uint8_t i = 0; i < 3; i++) {
        dpm_ui_set_bg_color(s_btn_modes[i], (g_dpm_settings.log_mode == i) ? DPM_COL_BTN_ACTIVE : DPM_COL_BTN);
    }
    for (uint8_t i = 0; i < 6; i++) {
        dpm_ui_set_bg_color(s_btn_rates[i], (g_dpm_settings.log_rate_hz == kRatesHz[i]) ? DPM_COL_BTN_ACTIVE : DPM_COL_BTN);
    }

    if (snap->log_active) {
        dpm_ui_set_bg_color(s_btn_rec, DPM_COL_RED_DARK);
        dpm_ui_set_border_color(s_btn_rec, DPM_COL_RED);
        dpm_ui_set_label_text(s_lbl_rec, "STOP REC");
    } else {
        dpm_ui_set_bg_color(s_btn_rec, DPM_COL_GREEN_DARK);
        dpm_ui_set_border_color(s_btn_rec, DPM_COL_GREEN);
        dpm_ui_set_label_text(s_lbl_rec, "START REC");
    }

    snprintf(buf, sizeof(buf), "SNAP (%lu)", (unsigned long)snap->snapshot_count);
    dpm_ui_set_label_text(s_lbl_snap, buf);

    const DpmPresetSpec_t *ps = dpm_math_get_preset(g_dpm_settings.preset);
    for (uint8_t i = 0; i < DPM_NUM_TAGS_PER_PRESET; i++) {
        dpm_ui_set_label_text(s_lbl_tags[i], ps->tags[i]);
        dpm_ui_set_bg_color(s_btn_tags[i],
            (g_dpm_settings.active_tag_idx == i) ? DPM_COL_BTN_ACTIVE : DPM_COL_BTN);
    }

    if (snap->log_active) {
        snprintf(buf, sizeof(buf),
                 "FILE: %s\n"
                 "%s @ %u Hz   TAG: %s\n"
                 "N=%lu   %lu B   DROPS=%lu",
                 snap->log_filename[0] ? snap->log_filename : "(open)",
                 kModeNames[snap->log_mode % 3U],
                 (unsigned)g_dpm_settings.log_rate_hz,
                 dpm_math_get_tag(g_dpm_settings.preset, g_dpm_settings.active_tag_idx),
                 (unsigned long)snap->log_samples,
                 (unsigned long)snap->log_bytes,
                 (unsigned long)snap->log_drops);
    } else {
        snprintf(buf, sizeof(buf),
                 "IDLE (%s /logs)\n"
                 "NEXT: %s @ %u Hz   TAG: %s\n"
                 "SER LOG: %s (%lu B)",
                 snap->sd_mounted ? "SD" : (snap->ffat_mounted ? "FFat" : "NONE"),
                 kModeNames[g_dpm_settings.log_mode % 3U],
                 (unsigned)g_dpm_settings.log_rate_hz,
                 dpm_math_get_tag(g_dpm_settings.preset, g_dpm_settings.active_tag_idx),
                 snap->serial_log_active ? "ON" : "OFF",
                 (unsigned long)snap->serial_log_bytes);
    }
    dpm_ui_set_label_text(s_lbl_session, buf);

    dpm_ui_set_label_text(s_lbl_ser, snap->serial_log_active ? "SER LOG: ON" : "SER LOG: OFF");
    dpm_ui_set_bg_color(s_btn_ser, snap->serial_log_active ? DPM_COL_BTN_ACTIVE : DPM_COL_BTN);

    dpm_ui_set_label_text(s_lbl_autolog, g_dpm_settings.auto_log_boot ? "BOOT LOG: ON" : "BOOT LOG: OFF");
    dpm_ui_set_bg_color(s_btn_autolog, g_dpm_settings.auto_log_boot ? DPM_COL_BTN_ACTIVE : DPM_COL_BTN);
}
