#include "dpm_ui_internal.h"

#include <math.h>
#include <stdio.h>

typedef struct {
    bool  online;
    float bx_deg;
    float by_deg;
} BubbleState_t;

static BubbleState_t s_bs = {};
static BubbleState_t s_drawn_bs = {};
static bool          s_has_drawn_bs = false;
static lv_obj_t     *s_canvas = NULL;
static lv_obj_t     *s_lbl_pitch = NULL;
static lv_obj_t     *s_lbl_roll = NULL;
static lv_obj_t     *s_lbl_pose = NULL;
static lv_obj_t     *s_lbl_raw = NULL;

static void bubble_draw_cb(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target_obj(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);

    const int32_t cx = (coords.x1 + coords.x2) / 2;
    const int32_t cy = (coords.y1 + coords.y2) / 2;
    const int32_t r_max = 112;  // Represents 15 deg full deflection

    // Outer recessed circular well
    lv_draw_rect_dsc_t circ;
    lv_draw_rect_dsc_init(&circ);
    circ.radius = LV_RADIUS_CIRCLE;
    circ.bg_color = DPM_COL_BG;
    circ.bg_opa = LV_OPA_COVER;
    circ.border_color = DPM_COL_CARD_BORDER;
    circ.border_width = 3;
    lv_area_t outer = { cx - r_max, cy - r_max, cx + r_max, cy + r_max };
    lv_draw_rect(layer, &circ, &outer);

    // Concentric rings at 10 deg, 5 deg, 2 deg, 1 deg
    const int32_t ring_r[4] = { 75, 38, 19, 10 };
    const lv_color_t ring_c[4] = {
        DPM_COL_DIM, DPM_COL_DIM, DPM_COL_MUTED, DPM_COL_GREEN
    };
    circ.bg_opa = LV_OPA_TRANSP;
    circ.border_width = 1;
    for (int i = 0; i < 4; i++) {
        circ.border_color = ring_c[i];
        lv_area_t ra = { cx - ring_r[i], cy - ring_r[i], cx + ring_r[i], cy + ring_r[i] };
        lv_draw_rect(layer, &circ, &ra);
    }

    // Crosshairs
    lv_draw_line_dsc_t ln;
    lv_draw_line_dsc_init(&ln);
    ln.color = DPM_COL_TRACK;
    ln.width = 1;
    ln.opa = LV_OPA_COVER;
    ln.p1.x = cx - r_max + 4; ln.p1.y = cy;
    ln.p2.x = cx + r_max - 4; ln.p2.y = cy;
    lv_draw_line(layer, &ln);
    ln.p1.x = cx; ln.p1.y = cy - r_max + 4;
    ln.p2.x = cx; ln.p2.y = cy + r_max - 4;
    lv_draw_line(layer, &ln);

    if (!s_bs.online) return;

    // Map bubble_x/y_deg (clamped radially to 15 deg) into well radius
    float mag = sqrtf(s_bs.bx_deg * s_bs.bx_deg + s_bs.by_deg * s_bs.by_deg);
    float scale = (float)(r_max - 16) / 15.0f;
    float dx = s_bs.bx_deg * scale;
    float dy = s_bs.by_deg * scale;
    float r_px = sqrtf(dx * dx + dy * dy);
    if (r_px > (float)(r_max - 16)) {
        float k = (float)(r_max - 16) / r_px;
        dx *= k;
        dy *= k;
    }

    int32_t bx = cx + (int32_t)dx;
    int32_t by = cy + (int32_t)dy;

    lv_color_t bcol = DPM_COL_GREEN;
    if (mag > 5.0f) bcol = DPM_COL_RED;
    else if (mag > 1.5f) bcol = DPM_COL_AMBER;

    // Glow halo
    lv_draw_rect_dsc_t b;
    lv_draw_rect_dsc_init(&b);
    b.radius = LV_RADIUS_CIRCLE;
    b.bg_color = bcol;
    b.bg_opa = LV_OPA_30;
    b.border_width = 0;
    lv_area_t halo = { bx - 20, by - 20, bx + 20, by + 20 };
    lv_draw_rect(layer, &b, &halo);

    // Bubble body
    b.bg_opa = LV_OPA_COVER;
    b.border_color = DPM_COL_TEXT;
    b.border_width = 2;
    lv_area_t body = { bx - 14, by - 14, bx + 14, by + 14 };
    lv_draw_rect(layer, &b, &body);

    // Specular highlight
    b.bg_color = DPM_COL_TEXT;
    b.bg_opa = LV_OPA_70;
    b.border_width = 0;
    lv_area_t spec = { bx - 7, by - 7, bx - 2, by - 2 };
    lv_draw_rect(layer, &b, &spec);
}

static void tare_cb(lv_event_t *e) { (void)e; dpm_beep(DPM_BEEP_ZERO_OK); dpm_request_tilt_tare(); }
static void clr_cb(lv_event_t *e)  { (void)e; dpm_beep(DPM_BEEP_CLICK);   dpm_request_tilt_tare_clear(); }

void tile_level_create(lv_obj_t *parent)
{
    lv_obj_set_scrollbar_mode(parent, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(parent, false);

    lv_obj_t *hdr = dpm_ui_make_section_title(parent, "BUBBLE LEVEL (QMI8658C)");
    lv_obj_set_pos(hdr, 14, 6);

    s_lbl_pose = lv_label_create(parent);
    lv_obj_align(s_lbl_pose, LV_ALIGN_TOP_RIGHT, -14, 4);
    lv_obj_set_style_text_font(s_lbl_pose, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(s_lbl_pose, DPM_COL_GREEN, 0);
    lv_label_set_text(s_lbl_pose, "FLAT");

    // Bullseye well card (y = 34..294, h = 260)
    lv_obj_t *wcard = dpm_ui_make_card(parent, 456, 260, 4);
    lv_obj_set_pos(wcard, 12, 34);

    s_canvas = lv_obj_create(wcard);
    lv_obj_set_size(s_canvas, 240, 240);
    lv_obj_center(s_canvas);
    lv_obj_set_style_bg_opa(s_canvas, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_canvas, 0, 0);
    lv_obj_set_scrollbar_mode(s_canvas, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scrollable(s_canvas, false);
    lv_obj_add_event_cb(s_canvas, bubble_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    lv_obj_t *rlbl = lv_label_create(wcard);
    lv_obj_align(rlbl, LV_ALIGN_BOTTOM_RIGHT, -6, -2);
    lv_obj_set_style_text_font(rlbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(rlbl, DPM_COL_DIM, 0);
    lv_label_set_text(rlbl, "15 deg");

    // Pitch / Roll cards (y = 300..382, h = 82)
    lv_obj_t *pc = dpm_ui_make_card(parent, 222, 82, 8);
    lv_obj_set_pos(pc, 12, 300);
    lv_obj_t *pt = lv_label_create(pc);
    lv_obj_set_style_text_font(pt, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(pt, DPM_COL_MUTED, 0);
    lv_label_set_text(pt, "PITCH (deg)");
    s_lbl_pitch = lv_label_create(pc);
    lv_obj_align(s_lbl_pitch, LV_ALIGN_BOTTOM_MID, 0, -2);
    lv_obj_set_style_text_font(s_lbl_pitch, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(s_lbl_pitch, DPM_COL_TEXT, 0);
    lv_label_set_text(s_lbl_pitch, "+0.0");

    lv_obj_t *rc = dpm_ui_make_card(parent, 222, 82, 8);
    lv_obj_set_pos(rc, 246, 300);
    lv_obj_t *rt = lv_label_create(rc);
    lv_obj_set_style_text_font(rt, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(rt, DPM_COL_MUTED, 0);
    lv_label_set_text(rt, "ROLL (deg)");
    s_lbl_roll = lv_label_create(rc);
    lv_obj_align(s_lbl_roll, LV_ALIGN_BOTTOM_MID, 0, -2);
    lv_obj_set_style_text_font(s_lbl_roll, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(s_lbl_roll, DPM_COL_TEXT, 0);
    lv_label_set_text(s_lbl_roll, "+0.0");

    // Raw IMU readout card (y = 388..472, h = 84)
    lv_obj_t *rawc = dpm_ui_make_card(parent, 456, 84, 8);
    lv_obj_set_pos(rawc, 12, 388);
    s_lbl_raw = lv_label_create(rawc);
    lv_obj_set_style_text_font(s_lbl_raw, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_lbl_raw, DPM_COL_MUTED, 0);
    lv_obj_set_style_text_line_space(s_lbl_raw, 4, 0);
    lv_label_set_text(s_lbl_raw, "ACC: --  GYRO: --\nTEMP: --");

    // Tare buttons (y = 478..528, h = 50)
    lv_obj_t *bt = dpm_ui_make_btn(parent, "TARE LEVEL", 222, 50, DPM_COL_BTN_ACTIVE,
                                   &lv_font_montserrat_24, tare_cb, NULL, NULL);
    lv_obj_set_pos(bt, 12, 478);
    lv_obj_t *bc = dpm_ui_make_btn(parent, "CLEAR TARE", 222, 50, DPM_COL_BTN,
                                   &lv_font_montserrat_24, clr_cb, NULL, NULL);
    lv_obj_set_pos(bc, 246, 478);
}

void tile_level_update(const DpmSnapshot_t *snap)
{
    const DpmImuData_t *m = &snap->imu;
    s_bs.online = m->online;
    s_bs.bx_deg = m->bubble_x_deg;
    s_bs.by_deg = m->bubble_y_deg;
    if (!s_has_drawn_bs ||
        s_bs.online != s_drawn_bs.online ||
        fabsf(s_bs.bx_deg - s_drawn_bs.bx_deg) >= 0.1f ||
        fabsf(s_bs.by_deg - s_drawn_bs.by_deg) >= 0.1f) {
        s_drawn_bs = s_bs;
        s_has_drawn_bs = true;
        lv_obj_invalidate(s_canvas);
    }

    if (!m->online) {
        dpm_ui_set_label_text(s_lbl_pose, "OFFLINE");
        dpm_ui_set_text_color(s_lbl_pose, DPM_COL_RED);
        dpm_ui_set_label_text(s_lbl_pitch, "--.-");
        dpm_ui_set_label_text(s_lbl_roll, "--.-");
        dpm_ui_set_label_text(s_lbl_raw, "QMI8658C not found at 0x6B");
        return;
    }

    const char *pstr = "FLAT";
    if (m->pose == FIC_DISPLAY_POSE_ANGLED) pstr = "ANGLED";
    else if (m->pose == FIC_DISPLAY_POSE_VERTICAL) pstr = "VERTICAL";
    dpm_ui_set_label_text(s_lbl_pose, pstr);
    float mag = sqrtf(m->bubble_x_deg * m->bubble_x_deg + m->bubble_y_deg * m->bubble_y_deg);
    dpm_ui_set_text_color(s_lbl_pose, (mag <= 1.5f) ? DPM_COL_GREEN : DPM_COL_ACCENT);

    char buf[160];
    snprintf(buf, sizeof(buf), "%+.1f", (double)m->pitch_deg);
    dpm_ui_set_label_text(s_lbl_pitch, buf);
    snprintf(buf, sizeof(buf), "%+.1f", (double)m->roll_deg);
    dpm_ui_set_label_text(s_lbl_roll, buf);

    snprintf(buf, sizeof(buf),
             "ACC (g):  X=%+.2f  Y=%+.2f  Z=%+.2f\n"
             "GYRO:     X=%+.0f  Y=%+.0f  Z=%+.0f dps\n"
             "IMU T: %.1f C   TARE: %+.1f / %+.1f",
             (double)m->acc_g[0], (double)m->acc_g[1], (double)m->acc_g[2],
             (double)m->gyro_dps[0], (double)m->gyro_dps[1], (double)m->gyro_dps[2],
             (double)m->temp_c,
             (double)g_dpm_settings.tilt_tare_pitch_deg,
             (double)g_dpm_settings.tilt_tare_roll_deg);
    dpm_ui_set_label_text(s_lbl_raw, buf);
}
