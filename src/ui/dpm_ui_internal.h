#ifndef DPM_UI_INTERNAL_H
#define DPM_UI_INTERNAL_H

#include <lvgl.h>
#include <stdint.h>
#include <display/fic_ui_widgets.h>
#include "../dpm_api.h"

// Neutral charcoal dark theme matching RTK_Rover & Magnetic_Field_Scanner
#define DPM_COL_BG           lv_color_hex(0x121417)
#define DPM_COL_BAR          lv_color_hex(0x181C22)
#define DPM_COL_NAV          lv_color_hex(0x1E2229)
#define DPM_COL_CARD         lv_color_hex(0x1C2128)
#define DPM_COL_CARD_BORDER  lv_color_hex(0x28323E)
#define DPM_COL_BTN          lv_color_hex(0x2F3B4C)
#define DPM_COL_BTN_ACTIVE   lv_color_hex(0x1B6CA8)
#define DPM_COL_ACCENT       lv_color_hex(0x00D8FF)
#define DPM_COL_GREEN        lv_color_hex(0x10B981)
#define DPM_COL_GREEN_BRIGHT lv_color_hex(0x55FF55)
#define DPM_COL_GREEN_DARK   lv_color_hex(0x107C41)
#define DPM_COL_AMBER        lv_color_hex(0xFBBF24)
#define DPM_COL_AMBER_DARK   lv_color_hex(0xD97706)
#define DPM_COL_RED          lv_color_hex(0xEF4444)
#define DPM_COL_RED_DARK     lv_color_hex(0x991B1B)
#define DPM_COL_PURPLE       lv_color_hex(0x7C3AED)
#define DPM_COL_TEXT         lv_color_hex(0xFFFFFF)
#define DPM_COL_SUBTEXT      lv_color_hex(0xE0E6ED)
#define DPM_COL_MUTED        lv_color_hex(0xCBD5E1)
#define DPM_COL_DIM          lv_color_hex(0x64748B)
#define DPM_COL_TRACK        lv_color_hex(0x262E3A)

// Fixed 480x640 vertical geometry (sized for 286 DPI legibility + finger-friendly nav)
#define DPM_STATUS_BAR_H    44
#define DPM_NAV_BAR_H       60
#define DPM_CONTENT_H       (640 - DPM_STATUS_BAR_H - DPM_NAV_BAR_H)  // 536 px
#define DPM_TILE_COUNT      7U

// Change-detecting widget property setters (zero redundant LVGL invalidations!)
void dpm_ui_set_label_text(lv_obj_t *lbl, const char *txt);
void dpm_ui_set_text_color(lv_obj_t *obj, lv_color_t col);
void dpm_ui_set_bg_color(lv_obj_t *obj, lv_color_t col);
void dpm_ui_set_border_color(lv_obj_t *obj, lv_color_t col);

// Shared widget style helpers (defined in dpm_ui_core.cpp)
lv_obj_t *dpm_ui_make_card(lv_obj_t *parent, int32_t w, int32_t h, int32_t pad);
lv_obj_t *dpm_ui_make_btn(lv_obj_t *parent, const char *text, int32_t w, int32_t h,
                          lv_color_t bg, const lv_font_t *font,
                          lv_event_cb_t cb, void *user_data, lv_obj_t **out_label);
lv_obj_t *dpm_ui_make_section_title(lv_obj_t *parent, const char *text);

// Submodule create / update entry points
void ui_status_bar_create(lv_obj_t *parent);
void ui_status_bar_update(const DpmSnapshot_t *snap);

void tile_meter_create(lv_obj_t *parent);
void tile_meter_update(const DpmSnapshot_t *snap);

void tile_chart_create(lv_obj_t *parent);
void tile_chart_update(const DpmSnapshot_t *snap);

void tile_stats_create(lv_obj_t *parent);
void tile_stats_update(const DpmSnapshot_t *snap);

void tile_light_create(lv_obj_t *parent);
void tile_light_update(const DpmSnapshot_t *snap);

void tile_level_create(lv_obj_t *parent);
void tile_level_update(const DpmSnapshot_t *snap);

void tile_logging_create(lv_obj_t *parent);
void tile_logging_update(const DpmSnapshot_t *snap);

void tile_settings_create(lv_obj_t *parent);
void tile_settings_update(const DpmSnapshot_t *snap);

#endif // DPM_UI_INTERNAL_H
