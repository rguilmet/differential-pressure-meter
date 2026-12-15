#include "dpm_diag.h"

#include <Arduino.h>
#include <FS.h>
#include <esp_heap_caps.h>
#include <freertos/semphr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "../../user_config.h"
#include <Field_Instrument_Core.h>
#include "../dpm_api.h"
#include "../display_28b/display_28b.h"
#include "../dpm_math/dpm_math.h"
#include "../storage/dpm_storage.h"
#include "../ui/dpm_ui.h"

static TaskHandle_t      s_diag_sensor_task_h = NULL;
static TaskHandle_t      s_diag_uifeed_task_h = NULL;
static volatile uint32_t s_remote_cmd_rx_ms   = 0U;
static volatile bool     s_touch_dbg_active   = false;

extern "C" void dpm_diag_note_remote_cmd_rx(void)
{
    s_remote_cmd_rx_ms = millis();
}

extern "C" uint32_t dpm_diag_get_remote_cmd_rx_ms(void)
{
    return s_remote_cmd_rx_ms;
}

extern "C" bool dpm_diag_run_screenshot(char *path_out, size_t path_sz, uint32_t *bytes_out, uint32_t *ms_out)
{
    fic_device_life_note_phase("SHOT");
    dpm_beep(DPM_BEEP_CLICK);  // Confirm long-press / SHOT start immediately

    const bool on_ffat = !dpm_storage_is_sd_mounted();
    if (on_ffat) {
        // Blank backlight cleanly during multi-second FFat SPI Flash write so user
        // never sees temporary PSRAM-cache scanline glitches, then resync GDMA before wake.
        vTaskDelay(pdMS_TO_TICKS(30));
        dpm_set_backlight_pwm(0U);
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    char local_path[96] = {0};
    const uint32_t t0 = millis();
    bool ok = dpm_storage_save_screenshot(local_path, sizeof(local_path));
    const uint32_t dt = millis() - t0;

    if (on_ffat) {
        display_28b_restart_rgb();
        vTaskDelay(pdMS_TO_TICKS(70));
        dpm_set_backlight_pwm(dpm_is_screen_dimmed() ? 10U : g_dpm_settings.brightness);
    }

    if (path_out && path_sz > 0U) {
        snprintf(path_out, path_sz, "%s", local_path);
    }
    if (bytes_out) {
        *bytes_out = ok ? ((uint32_t)DPM_LCD_H_RES * (uint32_t)DPM_LCD_V_RES * 3U + 54U) : 0UL;
    }
    if (ms_out) {
        *ms_out = dt;
    }

    if (ok) {
        dpm_beep(DPM_BEEP_SHOT_OK);
        dpm_post_toast("Screenshot saved (BMP)", 2200U);
        FIC_LOG_EVT(FIC_CAT_DISP, "shot=OK;path=%s;ms=%lu", local_path, (unsigned long)dt);
    } else {
        dpm_beep(DPM_BEEP_SHOT_ERR);
        dpm_post_toast("Screenshot failed!", 2200U);
        FIC_LOG_FLT(FIC_LVL_WARN, FIC_CAT_DISP, "shot=FAIL");
    }
    fic_device_life_note_phase("RUN");
    return ok;
}

static size_t dpm_health_ext_json(char *out, size_t out_sz)
{
    DpmSnapshot_t s;
    dpm_get_snapshot(&s);
    uint32_t r_vs = 0U, r_bb = 0U, r_heals = 0U;
    int32_t r_dt = 0, r_base = 0;
    display_28b_get_rgb_diag(&r_vs, &r_bb, &r_dt, &r_base, &r_heals);
    int n = snprintf(
        out, out_sz,
        "{\"dp_pa\":%.3f,\"t_c\":%.2f,\"lux\":%.2f,\"bat_v\":%.3f,\"bat_pct\":%u,"
        "\"sdp\":%d,\"veml\":%d,\"as7341\":%d,\"imu\":%d,\"rtc\":%d,\"rtc_ok\":%d,"
        "\"tp\":%d,\"sd\":%d,\"sd_free_mb\":%llu,\"wifi\":%d,\"ap\":%d,\"rem\":%d,"
        "\"vsync\":%lu,\"bb_fin\":%lu,\"dt_us\":%ld,\"base_us\":%ld,\"heals\":%lu}",
        (double)s.pressure.tared_pa, (double)s.pressure.temp_c, (double)s.veml.lux,
        (double)s.battery.voltage_v, (unsigned)s.battery.pct,
        s.pressure.online ? 1 : 0, s.veml.online ? 1 : 0, s.as7341.online ? 1 : 0,
        s.imu.online ? 1 : 0, s.rtc_online ? 1 : 0, s.rtc_time_valid ? 1 : 0,
        s.gt911_online ? 1 : 0, s.sd_mounted ? 1 : 0, (unsigned long long)s.sd_free_mb,
        s.wifi_active ? 1 : 0, s.wifi_softap ? 1 : 0, fic_web_portal_is_remote_cmd_armed() ? 1 : 0,
        (unsigned long)r_vs, (unsigned long)r_bb, (long)r_dt, (long)r_base, (unsigned long)r_heals);
    return (n > 0) ? (((size_t)n < out_sz) ? (size_t)n : (out_sz - 1U)) : 0U;
}

static size_t dpm_tasks_hwm_cb(char *out, size_t out_sz)
{
    int n = snprintf(out, out_sz, "loop=%lu lvgl=%lu uifeed=%lu sens=%lu",
                     (unsigned long)uxTaskGetStackHighWaterMark(NULL),
                     (unsigned long)display_28b_get_lvgl_stack_hwm(),
                     s_diag_uifeed_task_h ? (unsigned long)uxTaskGetStackHighWaterMark(s_diag_uifeed_task_h) : 0UL,
                     s_diag_sensor_task_h ? (unsigned long)uxTaskGetStackHighWaterMark(s_diag_sensor_task_h) : 0UL);
    return (n > 0) ? (((size_t)n < out_sz) ? (size_t)n : (out_sz - 1U)) : 0U;
}

static bool dpm_select_tile_cb(int tile_idx, const char *tile_name)
{
    (void)tile_name;
    if (tile_idx < 0 || tile_idx >= 7) return false;
    if (!display_28b_lvgl_lock(100)) return false;
    dpm_ui_select_tile((uint8_t)tile_idx, false);
    display_28b_lvgl_unlock();
    return true;
}

static int dpm_get_active_tile_cb(void)
{
    return (int)dpm_ui_get_active_tile();
}

static size_t dpm_list_dir_cb(const char *dir_path, char *out, size_t out_sz)
{
    fs::FS *fs = dpm_storage_get_primary_fs();
    if (fs == NULL) return (size_t)snprintf(out, out_sz, "No filesystem mounted");
    if (!g_dpm_fs_mux || xSemaphoreTake(g_dpm_fs_mux, pdMS_TO_TICKS(1000)) != pdTRUE) {
        return (size_t)snprintf(out, out_sz, "FS mutex busy");
    }
    const char *dirs[3] = { dir_path ? dir_path : "/", DPM_LOGS_DIR, DPM_SHOTS_DIR };
    size_t n_dirs = (dir_path && strcmp(dir_path, "/") != 0) ? 1U : 3U;
    size_t w = 0U;
    for (size_t i = 0U; i < n_dirs && (w + 32U) < out_sz; i++) {
        File d = fs->open(dirs[i]);
        if (!d || !d.isDirectory()) {
            if (d) d.close();
            w += (size_t)snprintf(out + w, out_sz - w, "[LS] %s (missing)\n", dirs[i]);
            continue;
        }
        w += (size_t)snprintf(out + w, out_sz - w, "[LS] %s:\n", dirs[i]);
        File f = d.openNextFile();
        while (f && (w + 64U) < out_sz) {
            w += (size_t)snprintf(out + w, out_sz - w, "  %s%s (%lu B)\n",
                                  f.name(), f.isDirectory() ? "/" : "", (unsigned long)f.size());
            f.close();
            f = d.openNextFile();
        }
        if (f) f.close();
        d.close();
    }
    xSemaphoreGive(g_dpm_fs_mux);
    return w;
}

static void dpm_on_remote_cmd_rx(const char *src)
{
    (void)src;
    dpm_diag_note_remote_cmd_rx();
}

static bool ext_cmd_status(const char *args, char *out, size_t out_sz)
{
    (void)args;
    DpmSnapshot_t s;
    dpm_get_snapshot(&s);
    uint32_t r_vs = 0U, r_bb = 0U, r_heals = 0U;
    int32_t r_dt = 0, r_base = 0;
    display_28b_get_rgb_diag(&r_vs, &r_bb, &r_dt, &r_base, &r_heals);
    snprintf(
        out, out_sz,
        "[STATUS] FW=%s FIC=v%s up=%lus vsync=%lu I2C0_err=%lu\n"
        "[STATUS] TCA=%d RTC=%d(valid=%d) TP=%d IMU=%d SDP=%d VEML=%d AS7341=%d\n"
        "[STATUS] DP=%.3f Pa (%.4f inH2O) T=%.2f C | LUX=%.2f | BAT=%.3f V (%u%%)\n"
        "[MEM] Internal DRAM0 free=%lu B (largest=%lu B) | PSRAM free=%lu B\n"
        "[STACK] HWM (B): loop=%lu lvgl=%lu uifeed=%lu sens=%lu\n"
        "[RGB] vsync=%lu bb_fin=%lu dt=%ld us (base=%ld us) heals=%lu",
        DPM_FIRMWARE_VERSION, FIC_CORE_VERSION_STR, (unsigned long)(millis() / 1000U),
        (unsigned long)r_vs, (unsigned long)s.i2c0_errors,
        s.tca9554_online, s.rtc_online, s.rtc_time_valid, s.gt911_online,
        s.imu.online, s.pressure.online, s.veml.online, s.as7341.online,
        (double)s.pressure.tared_pa, (double)(s.pressure.tared_pa / DPM_PA_PER_INH2O),
        (double)s.pressure.temp_c, (double)s.veml.lux,
        (double)s.battery.voltage_v, (unsigned)s.battery.pct,
        (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
        (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
        (unsigned long)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
        (unsigned long)uxTaskGetStackHighWaterMark(NULL),
        (unsigned long)display_28b_get_lvgl_stack_hwm(),
        s_diag_uifeed_task_h ? (unsigned long)uxTaskGetStackHighWaterMark(s_diag_uifeed_task_h) : 0UL,
        s_diag_sensor_task_h ? (unsigned long)uxTaskGetStackHighWaterMark(s_diag_sensor_task_h) : 0UL,
        (unsigned long)r_vs, (unsigned long)r_bb, (long)r_dt, (long)r_base, (unsigned long)r_heals);
    return true;
}

static bool ext_cmd_scan(const char *a, char *out, size_t sz) { (void)a; dpm_request_i2c_rescan(); snprintf(out, sz, "I2C rescan queued"); return true; }
static bool ext_cmd_zero(const char *a, char *out, size_t sz) { (void)a; dpm_request_zero_tare(); snprintf(out, sz, "Zero tare queued"); return true; }
static bool ext_cmd_rst(const char *a, char *out, size_t sz)  { (void)a; dpm_request_stats_reset(); snprintf(out, sz, "Stats reset queued"); return true; }
static bool ext_cmd_log(const char *a, char *out, size_t sz)  { (void)a; dpm_request_toggle_log(); snprintf(out, sz, "CSV log toggle queued"); return true; }
static bool ext_cmd_snap(const char *a, char *out, size_t sz) { (void)a; dpm_request_snapshot_point(); snprintf(out, sz, "Snapshot queued"); return true; }
static bool ext_cmd_wifi(const char *a, char *out, size_t sz) { (void)a; dpm_request_wifi_toggle(); snprintf(out, sz, "Wi-Fi portal toggle queued"); return true; }

static bool ext_cmd_settime(const char *args, char *out, size_t out_sz)
{
    unsigned y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (args && sscanf(args, "%u-%u-%u %u:%u:%u", &y, &mo, &d, &h, &mi, &s) == 6 &&
        y >= 2025U && y <= 2049U && mo >= 1U && mo <= 12U && d >= 1U && d <= 31U &&
        h <= 23U && mi <= 59U && s <= 59U) {
        dpm_request_set_rtc_local((uint16_t)y, (uint8_t)mo, (uint8_t)d,
                                  (uint8_t)h, (uint8_t)mi, (uint8_t)s);
        snprintf(out, out_sz, "RTC local set queued: %04u-%02u-%02u %02u:%02u:%02u", y, mo, d, h, mi, s);
        return true;
    }
    snprintf(out, out_sz, "Usage: SETTIME YYYY-MM-DD HH:MM:SS (2025..2049)");
    return false;
}

static bool ext_cmd_touch(const char *args, char *out, size_t out_sz)
{
    if (args && strcasecmp(args, "DBG") == 0) {
        s_touch_dbg_active = !s_touch_dbg_active;
        display_28b_set_touch_debug(s_touch_dbg_active);
        snprintf(out, out_sz, "touch_dbg=%s", s_touch_dbg_active ? "ON" : "OFF");
        return true;
    }
    display_28b_log_touch_diag();
    snprintf(out, out_sz, "GT911 diagnostics logged");
    return true;
}

static bool ext_cmd_pclk(const char *args, char *out, size_t out_sz)
{
    int mhz = args ? atoi(args) : 0;
    if (mhz < 8 || mhz > 25) {
        snprintf(out, out_sz, "Usage: PCLK <8..25>");
        return false;
    }
    display_28b_set_pclk((uint32_t)mhz * 1000000U);
    snprintf(out, out_sz, "pclk_mhz=%d", mhz);
    return true;
}

static bool ext_cmd_rgbrst(const char *a, char *out, size_t sz)
{
    (void)a;
    display_28b_restart_rgb();
    snprintf(out, sz, "RGB GDMA restart queued");
    return true;
}

static bool ext_cmd_fbchk(const char *args, char *out, size_t out_sz)
{
    unsigned y0 = 0U, y1 = 0U;
    if (args && sscanf(args, "%u %u", &y0, &y1) == 2) {
        display_28b_fb_check_rows((uint16_t)y0, (uint16_t)y1);
        snprintf(out, out_sz, "FBCHK y=%u..%u logged", y0, y1);
        return true;
    }
    snprintf(out, out_sz, "Usage: FBCHK <y0> <y1>");
    return false;
}

static bool ext_cmd_tile(const char *args, char *out, size_t out_sz)
{
    int idx = args ? atoi(args) : -1;
    if (dpm_select_tile_cb(idx, args)) {
        snprintf(out, out_sz, "tile=%d", idx);
        return true;
    }
    snprintf(out, out_sz, "Usage: TILE <0..6>");
    return false;
}

static const FicCmdDef_t kDpmExtCmds[] = {
    { "STATUS",  "STATUS", ext_cmd_status },
    { "SCAN",    "SCAN", ext_cmd_scan },
    { "ZERO",    "ZERO", ext_cmd_zero },
    { "RST",     "RST", ext_cmd_rst },
    { "LOG",     "LOG", ext_cmd_log },
    { "SNAP",    "SNAP", ext_cmd_snap },
    { "WIFI",    "WIFI", ext_cmd_wifi },
    { "SETTIME", "SETTIME YYYY-MM-DD HH:MM:SS", ext_cmd_settime },
    { "TOUCH",   "TOUCH [DBG]", ext_cmd_touch },
    { "PCLK",    "PCLK <8..25>", ext_cmd_pclk },
    { "RGBRST",  "RGBRST", ext_cmd_rgbrst },
    { "FBCHK",   "FBCHK <y0> <y1>", ext_cmd_fbchk },
    { "TILE",    "TILE <0..6>", ext_cmd_tile },
};

static bool ui_act_next(const char *a, char *out, size_t sz)
{
    (void)a;
    uint8_t n = (uint8_t)((dpm_ui_get_active_tile() + 1U) % 7U);
    bool ok = dpm_select_tile_cb((int)n, NULL);
    snprintf(out, sz, "tile=%u", (unsigned)n);
    return ok;
}
static bool ui_act_prev(const char *a, char *out, size_t sz)
{
    (void)a;
    uint8_t n = (uint8_t)((dpm_ui_get_active_tile() + 6U) % 7U);
    bool ok = dpm_select_tile_cb((int)n, NULL);
    snprintf(out, sz, "tile=%u", (unsigned)n);
    return ok;
}
static bool ui_act_preset(const char *a, char *out, size_t sz)
{
    uint8_t idx = (a && a[0] >= '0' && a[0] <= '4')
                      ? (uint8_t)(a[0] - '0')
                      : (uint8_t)((g_dpm_settings.preset + 1U) % DPM_PRESET_COUNT);
    dpm_request_apply_preset(idx);
    snprintf(out, sz, "preset=%u (%s)", (unsigned)idx, dpm_math_get_preset(idx)->short_name);
    return true;
}
static bool ui_act_zero(const char *a, char *out, size_t sz)     { (void)a; dpm_request_zero_tare(); snprintf(out, sz, "zero queued"); return true; }
static bool ui_act_clr_zero(const char *a, char *out, size_t sz) { (void)a; dpm_request_clear_tare(); snprintf(out, sz, "clear zero queued"); return true; }
static bool ui_act_hold(const char *a, char *out, size_t sz)     { (void)a; dpm_request_toggle_hold(); snprintf(out, sz, "hold=%d", dpm_is_hold_active() ? 1 : 0); return true; }
static bool ui_act_rec(const char *a, char *out, size_t sz)      { (void)a; dpm_request_toggle_log(); snprintf(out, sz, "rec toggle queued"); return true; }
static bool ui_act_serlog(const char *a, char *out, size_t sz)   { (void)a; dpm_request_toggle_serial_log(); snprintf(out, sz, "serlog toggle queued"); return true; }
static bool ui_act_snap(const char *a, char *out, size_t sz)     { (void)a; dpm_request_snapshot_point(); snprintf(out, sz, "snapshot queued"); return true; }
static bool ui_act_wifi(const char *a, char *out, size_t sz)     { (void)a; dpm_request_wifi_toggle(); snprintf(out, sz, "wifi toggle queued"); return true; }
static bool ui_act_rst(const char *a, char *out, size_t sz)      { (void)a; dpm_request_stats_reset(); snprintf(out, sz, "stats reset queued"); return true; }
static bool ui_act_scan(const char *a, char *out, size_t sz)     { (void)a; dpm_request_i2c_rescan(); snprintf(out, sz, "i2c scan queued"); return true; }
static bool ui_act_shot(const char *a, char *out, size_t sz)
{
    (void)a;
    char p[96] = {0};
    uint32_t bytes = 0U, ms = 0U;
    bool ok = dpm_diag_run_screenshot(p, sizeof(p), &bytes, &ms);
    snprintf(out, sz, ok ? "shot=%s bytes=%lu ms=%lu" : "shot failed", p, (unsigned long)bytes, (unsigned long)ms);
    return ok;
}

static const FicUiActionDef_t kDpmUiActions[] = {
    { "ZERO",     "Zero differential pressure tare", ui_act_zero },
    { "CLR_ZERO", "Clear pressure zero tare",        ui_act_clr_zero },
    { "HOLD",     "Toggle pressure display hold",    ui_act_hold },
    { "REC",      "Toggle CSV recording",            ui_act_rec },
    { "SERLOG",   "Toggle SD diagnostic session log", ui_act_serlog },
    { "SNAP",     "Append labeled snapshot CSV row", ui_act_snap },
    { "NEXT",     "Next screen tile",                ui_act_next },
    { "PREV",     "Previous screen tile",            ui_act_prev },
    { "PRESET",   "Apply or cycle application preset", ui_act_preset },
    { "SHOT",     "Capture 24-bit BMP screenshot",   ui_act_shot },
    { "WIFI",     "Toggle Wi-Fi Web Portal",         ui_act_wifi },
    { "RST",      "Reset Welford pressure statistics", ui_act_rst },
    { "SCAN",     "Rescan external I2C0 sensors",    ui_act_scan },
};

extern "C" void dpm_diag_init_router(TaskHandle_t sensor_task_h, TaskHandle_t uifeed_task_h)
{
    s_diag_sensor_task_h = sensor_task_h;
    s_diag_uifeed_task_h = uifeed_task_h;

    FicCmdHooks_t h = {};
    h.app_id                 = DPM_APP_ID;
    h.fw_ver                 = DPM_FW_SEMVER;
    h.get_health_ext_json_cb = dpm_health_ext_json;
    h.get_tasks_hwm_cb       = dpm_tasks_hwm_cb;
    h.select_tile_cb         = dpm_select_tile_cb;
    h.get_active_tile_cb     = dpm_get_active_tile_cb;
    h.request_shot_cb        = dpm_diag_run_screenshot;
    h.list_dir_cb            = dpm_list_dir_cb;
    h.on_remote_cmd_rx_cb    = dpm_on_remote_cmd_rx;
    fic_cmd_init(&h);
    fic_cmd_register_ext(kDpmExtCmds, sizeof(kDpmExtCmds) / sizeof(kDpmExtCmds[0]));
    fic_ui_sim_register_actions(kDpmUiActions, sizeof(kDpmUiActions) / sizeof(kDpmUiActions[0]));
}
