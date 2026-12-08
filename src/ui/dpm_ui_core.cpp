#include "dpm_ui.h"
#include "dpm_ui_internal.h"
#include "../display_28b/display_28b.h"

#include <Arduino.h>
#include <diag/fic_device_life.h>
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>
#include <stdio.h>
#include <string.h>

static lv_obj_t *s_tileview = NULL;
static lv_obj_t *s_tiles[DPM_TILE_COUNT] = {NULL};
static lv_obj_t *s_nav_title_lbl = NULL;
static uint8_t   s_active_tile = 0U;

// Thread-safe top-layer toast state
static portMUX_TYPE s_toast_spin = portMUX_INITIALIZER_UNLOCKED;
static char         s_toast_pending[80] = {0};
static uint32_t     s_toast_dur_ms = 2000U;
static bool         s_toast_has_new = false;
static uint32_t     s_toast_hide_at = 0U;
static lv_obj_t    *s_toast_box = NULL;
static lv_obj_t    *s_toast_lbl = NULL;
static lv_obj_t    *s_rem_border = NULL;
static bool         s_rem_border_shown = false;

static const char *kScreenTitles[DPM_TILE_COUNT] = {
    "1/7: Meter",
    "2/7: Graph",
    "3/7: Stats",
    "4/7: Light",
    "5/7: Level",
    "6/7: Log",
    "7/7: Setup"
};

void dpm_ui_set_label_text(lv_obj_t *lbl, const char *txt)
{
    if (lbl == NULL || txt == NULL) return;
    const char *cur = lv_label_get_text(lbl);
    if (cur == NULL || strcmp(cur, txt) != 0) {
        lv_label_set_text(lbl, txt);
    }
}

void dpm_ui_set_text_color(lv_obj_t *obj, lv_color_t col)
{
    if (obj == NULL) return;
    lv_color_t cur = lv_obj_get_style_text_color(obj, LV_PART_MAIN);
    if (!lv_color_eq(cur, col)) {
        lv_obj_set_style_text_color(obj, col, 0);
    }
}

void dpm_ui_set_bg_color(lv_obj_t *obj, lv_color_t col)
{
    if (obj == NULL) return;
    lv_color_t cur = lv_obj_get_style_bg_color(obj, LV_PART_MAIN);
    if (!lv_color_eq(cur, col)) {
        lv_obj_set_style_bg_color(obj, col, 0);
    }
}

void dpm_ui_set_border_color(lv_obj_t *obj, lv_color_t col)
{
    if (obj == NULL) return;
    lv_color_t cur = lv_obj_get_style_border_color(obj, LV_PART_MAIN);
    if (!lv_color_eq(cur, col)) {
        lv_obj_set_style_border_color(obj, col, 0);
    }
}

lv_obj_t *dpm_ui_make_card(lv_obj_t *parent, int32_t w, int32_t h, int32_t pad)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_set_size(c, w, h);
    lv_obj_set_style_bg_color(c, DPM_COL_CARD, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(c, DPM_COL_CARD_BORDER, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_radius(c, 8, 0);
    lv_obj_set_style_pad_all(c, pad, 0);
    lv_obj_set_scrollbar_mode(c, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(c, false);
    return c;
}

lv_obj_t *dpm_ui_make_btn(lv_obj_t *parent, const char *text, int32_t w, int32_t h,
                          lv_color_t bg, const lv_font_t *font,
                          lv_event_cb_t cb, void *user_data, lv_obj_t **out_label)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(b, DPM_COL_CARD_BORDER, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 4, 0);
    if (cb != NULL) {
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
    }

    lv_obj_t *lbl = lv_label_create(b);
    lv_label_set_text(lbl, text ? text : "");
    lv_obj_set_style_text_color(lbl, DPM_COL_TEXT, 0);
    lv_obj_set_style_text_font(lbl, font ? font : &lv_font_montserrat_24, 0);
    lv_obj_center(lbl);
    if (out_label) *out_label = lbl;
    return b;
}

lv_obj_t *dpm_ui_make_section_title(lv_obj_t *parent, const char *text)
{
    lv_obj_t *lbl = lv_label_create(parent);
    lv_label_set_text(lbl, text);
    lv_obj_set_style_text_color(lbl, DPM_COL_ACCENT, 0);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    return lbl;
}

static void refresh_nav_highlight(uint8_t idx)
{
    if (idx >= DPM_TILE_COUNT) idx = 0U;
    s_active_tile = idx;
    fic_device_life_note_tile(idx);
    if (s_nav_title_lbl != NULL) {
        dpm_ui_set_label_text(s_nav_title_lbl, kScreenTitles[idx]);
    }
}

static void nav_prev_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_CLICK);
    display_28b_note_activity();
    uint8_t next_idx = (s_active_tile == 0U) ? (DPM_TILE_COUNT - 1U) : (uint8_t)(s_active_tile - 1U);
    dpm_ui_select_tile(next_idx, false);
}

static void nav_next_cb(lv_event_t *e)
{
    (void)e;
    dpm_beep(DPM_BEEP_CLICK);
    display_28b_note_activity();
    uint8_t next_idx = (uint8_t)((s_active_tile + 1U) % DPM_TILE_COUNT);
    dpm_ui_select_tile(next_idx, false);
}

static void nav_home_cb(lv_event_t *e)
{
    (void)e;
    if (s_active_tile != 0U) {
        dpm_beep(DPM_BEEP_CLICK);
        display_28b_note_activity();
        dpm_ui_select_tile(0U, false);
    }
}

static void tileview_changed_cb(lv_event_t *e)
{
    (void)e;
    if (s_tileview == NULL) return;
    lv_obj_t *cur = lv_tileview_get_tile_active(s_tileview);
    for (uint8_t i = 0; i < DPM_TILE_COUNT; i++) {
        if (s_tiles[i] == cur) {
            refresh_nav_highlight(i);
            break;
        }
    }
}

extern "C" void dpm_post_toast(const char *msg, uint32_t duration_ms)
{
    if (msg == NULL) return;
    portENTER_CRITICAL(&s_toast_spin);
    snprintf(s_toast_pending, sizeof(s_toast_pending), "%s", msg);
    s_toast_dur_ms = (duration_ms < 500U) ? 1500U : duration_ms;
    s_toast_has_new = true;
    portEXIT_CRITICAL(&s_toast_spin);
}

extern "C" void dpm_ui_select_tile(uint8_t tile_idx, bool animate)
{
    if (tile_idx >= DPM_TILE_COUNT || s_tileview == NULL || s_tiles[tile_idx] == NULL) return;
    lv_tileview_set_tile(s_tileview, s_tiles[tile_idx], animate ? LV_ANIM_ON : LV_ANIM_OFF);
    refresh_nav_highlight(tile_idx);
}

extern "C" uint8_t dpm_ui_get_active_tile(void)
{
    return s_active_tile;
}

extern "C" void dpm_ui_create(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, DPM_COL_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollbar_mode(scr, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(scr, false);
    lv_obj_set_style_pad_all(scr, 0, 0);

    // 1. Persistent top status bar (480 x 44)
    ui_status_bar_create(scr);

    // 2. Main 7-tile view (480 x 536) — navigation via dedicated Prev/Next bottom bar buttons
    //    so inner sliders, charts, and scrollable cards never fight tile swipes.
    s_tileview = lv_tileview_create(scr);
    lv_obj_set_pos(s_tileview, 0, DPM_STATUS_BAR_H);
    lv_obj_set_size(s_tileview, 480, DPM_CONTENT_H);
    lv_obj_set_style_bg_color(s_tileview, DPM_COL_BG, 0);
    lv_obj_set_style_bg_opa(s_tileview, LV_OPA_COVER, 0);
    lv_obj_set_scrollbar_mode(s_tileview, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(s_tileview, false);
    lv_obj_add_event_cb(s_tileview, tileview_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);

    for (uint8_t i = 0; i < DPM_TILE_COUNT; i++) {
        s_tiles[i] = lv_tileview_add_tile(s_tileview, i, 0, LV_DIR_NONE);
        lv_obj_set_style_bg_color(s_tiles[i], DPM_COL_BG, 0);
        lv_obj_set_style_bg_opa(s_tiles[i], LV_OPA_COVER, 0);
        lv_obj_set_style_pad_all(s_tiles[i], 0, 0);
    }

    tile_meter_create(s_tiles[0]);
    tile_chart_create(s_tiles[1]);
    tile_stats_create(s_tiles[2]);
    tile_light_create(s_tiles[3]);
    tile_level_create(s_tiles[4]);
    tile_logging_create(s_tiles[5]);
    tile_settings_create(s_tiles[6]);

    // 3. Persistent RTK_Rover-style bottom navigation bar (480 x 60, always on-screen)
    lv_obj_t *nav = lv_obj_create(scr);
    lv_obj_set_pos(nav, 0, DPM_STATUS_BAR_H + DPM_CONTENT_H);
    lv_obj_set_size(nav, 480, DPM_NAV_BAR_H);
    lv_obj_set_style_bg_color(nav, DPM_COL_NAV, 0);
    lv_obj_set_style_bg_opa(nav, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(nav, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_color(nav, DPM_COL_CARD_BORDER, 0);
    lv_obj_set_style_border_width(nav, 1, 0);
    lv_obj_set_style_radius(nav, 0, 0);
    lv_obj_set_style_pad_all(nav, 4, 0);
    lv_obj_set_scrollbar_mode(nav, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(nav, false);

    lv_obj_t *btn_prev = lv_button_create(nav);
    lv_obj_set_size(btn_prev, 118, 48);
    lv_obj_align(btn_prev, LV_ALIGN_LEFT_MID, 6, 0);
    lv_obj_set_style_bg_color(btn_prev, DPM_COL_BTN, 0);
    lv_obj_set_style_bg_opa(btn_prev, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(btn_prev, DPM_COL_CARD_BORDER, 0);
    lv_obj_set_style_border_width(btn_prev, 1, 0);
    lv_obj_set_style_radius(btn_prev, 8, 0);
    lv_obj_set_style_shadow_width(btn_prev, 0, 0);
    lv_obj_set_ext_click_area(btn_prev, 8);
    lv_obj_add_event_cb(btn_prev, nav_prev_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_t *lbl_prev = lv_label_create(btn_prev);
    lv_label_set_text(lbl_prev, LV_SYMBOL_LEFT " Prev");
    lv_obj_set_style_text_color(lbl_prev, DPM_COL_TEXT, 0);
    lv_obj_set_style_text_font(lbl_prev, &lv_font_montserrat_24, 0);
    lv_obj_center(lbl_prev);

    s_nav_title_lbl = lv_label_create(nav);
    lv_label_set_text(s_nav_title_lbl, kScreenTitles[0]);
    lv_obj_set_style_text_color(s_nav_title_lbl, DPM_COL_ACCENT, 0);
    lv_obj_set_style_text_font(s_nav_title_lbl, &lv_font_montserrat_24, 0);
    lv_obj_align(s_nav_title_lbl, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_clickable(s_nav_title_lbl, true);
    lv_obj_set_ext_click_area(s_nav_title_lbl, 12);
    lv_obj_add_event_cb(s_nav_title_lbl, nav_home_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *btn_next = lv_button_create(nav);
    lv_obj_set_size(btn_next, 118, 48);
    lv_obj_align(btn_next, LV_ALIGN_RIGHT_MID, -6, 0);
    lv_obj_set_style_bg_color(btn_next, DPM_COL_BTN, 0);
    lv_obj_set_style_bg_opa(btn_next, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(btn_next, DPM_COL_CARD_BORDER, 0);
    lv_obj_set_style_border_width(btn_next, 1, 0);
    lv_obj_set_style_radius(btn_next, 8, 0);
    lv_obj_set_style_shadow_width(btn_next, 0, 0);
    lv_obj_set_ext_click_area(btn_next, 8);
    lv_obj_add_event_cb(btn_next, nav_next_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_t *lbl_next = lv_label_create(btn_next);
    lv_label_set_text(lbl_next, "Next " LV_SYMBOL_RIGHT);
    lv_obj_set_style_text_color(lbl_next, DPM_COL_TEXT, 0);
    lv_obj_set_style_text_font(lbl_next, &lv_font_montserrat_24, 0);
    lv_obj_center(lbl_next);

    refresh_nav_highlight(0U);

    // 4. Top-layer toast overlay
    s_toast_box = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_toast_box, LV_SIZE_CONTENT, 44);
    lv_obj_align(s_toast_box, LV_ALIGN_BOTTOM_MID, 0, -(DPM_NAV_BAR_H + 14));
    lv_obj_set_style_bg_color(s_toast_box, DPM_COL_BAR, 0);
    lv_obj_set_style_bg_opa(s_toast_box, LV_OPA_90, 0);
    lv_obj_set_style_border_color(s_toast_box, DPM_COL_ACCENT, 0);
    lv_obj_set_style_border_width(s_toast_box, 2, 0);
    lv_obj_set_style_radius(s_toast_box, 22, 0);
    lv_obj_set_style_pad_hor(s_toast_box, 20, 0);
    lv_obj_set_style_pad_ver(s_toast_box, 8, 0);
    lv_obj_set_scrollbar_mode(s_toast_box, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(s_toast_box, false);
    lv_obj_set_hidden(s_toast_box, true);

    s_toast_lbl = lv_label_create(s_toast_box);
    lv_obj_set_style_text_color(s_toast_lbl, DPM_COL_TEXT, 0);
    lv_obj_set_style_text_font(s_toast_lbl, &lv_font_montserrat_16, 0);
    lv_label_set_text(s_toast_lbl, "");
    lv_obj_center(s_toast_lbl);

    // 5. Top-layer non-clickable 2 px magenta perimeter border when HTTP remote control is armed
    s_rem_border = lv_obj_create(lv_layer_top());
    lv_obj_set_pos(s_rem_border, 0, 0);
    lv_obj_set_size(s_rem_border, 480, 640);
    lv_obj_set_style_bg_opa(s_rem_border, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(s_rem_border, lv_color_hex(0xE040FB), 0);
    lv_obj_set_style_border_width(s_rem_border, 2, 0);
    lv_obj_set_style_radius(s_rem_border, 0, 0);
    lv_obj_set_style_pad_all(s_rem_border, 0, 0);
    lv_obj_set_clickable(s_rem_border, false);
    lv_obj_set_scrollable(s_rem_border, false);
    lv_obj_set_hidden(s_rem_border, true);
    s_rem_border_shown = false;
}

extern "C" void dpm_ui_update(const DpmSnapshot_t *snap)
{
    if (snap == NULL) return;
    ui_status_bar_update(snap);

    // Refresh ONLY the visible tile at 10 Hz to minimize CPU & PSRAM traffic
    switch (s_active_tile) {
        case 0: tile_meter_update(snap);    break;
        case 1: tile_chart_update(snap);    break;
        case 2: tile_stats_update(snap);    break;
        case 3: tile_light_update(snap);    break;
        case 4: tile_level_update(snap);    break;
        case 5: tile_logging_update(snap);  break;
        case 6: tile_settings_update(snap); break;
        default: break;
    }

    // Update remote-control perimeter frame
    if (s_rem_border != NULL && snap->remote_cmd_armed != s_rem_border_shown) {
        s_rem_border_shown = snap->remote_cmd_armed;
        lv_obj_set_hidden(s_rem_border, !s_rem_border_shown);
    }

    // Update toast banner
    char msg[80] = {0};
    uint32_t dur = 0;
    bool got = false;
    portENTER_CRITICAL(&s_toast_spin);
    if (s_toast_has_new) {
        memcpy(msg, s_toast_pending, sizeof(msg));
        dur = s_toast_dur_ms;
        s_toast_has_new = false;
        got = true;
    }
    portEXIT_CRITICAL(&s_toast_spin);

    const uint32_t now = millis();
    if (got && s_toast_box != NULL) {
        dpm_ui_set_label_text(s_toast_lbl, msg);
        lv_obj_set_hidden(s_toast_box, false);
        s_toast_hide_at = now + dur;
    } else if (s_toast_box != NULL && !lv_obj_is_hidden(s_toast_box)) {
        if ((int32_t)(now - s_toast_hide_at) >= 0) {
            lv_obj_set_hidden(s_toast_box, true);
        }
    }
}
