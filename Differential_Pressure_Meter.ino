// =========================================================================
// Differential_Pressure_Meter.ino
// Standalone multi-purpose Differential Pressure & Light/Spectral Meter
// Target: Waveshare ESP32-S3-Touch-LCD-2.8B (ST7701S 480x640 RGB + GT911)
// External I2C0 Sensors: SDP810-500Pa (0x25), VEML7700 (0x10), AS7341 (0x39)
// Shared Core: Field_Instrument_Core >= v1.4.0
// =========================================================================

#include <Arduino.h>
#include <FFat.h>
#include <SD_MMC.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "user_config.h"
#include <Field_Instrument_Core.h>
#include <boards/waveshare_s3_28b.h>

#include "src/dpm_api.h"
#include "src/display_28b/display_28b.h"
#include "src/dpm_audio/dpm_audio.h"
#include "src/dpm_math/dpm_math.h"
#include "src/dpm_sensors/dpm_sensors.h"
#include "src/optical_drivers/as7341_driver.h"
#include "src/optical_drivers/veml7700_driver.h"
#include "src/sdp810_driver/sdp810_driver.h"
#include "src/settings_manager/settings_manager.h"
#include "src/storage/dpm_storage.h"
#include "src/ui/dpm_ui.h"

FIC_DEFINE_OTA_TAG(DPM_APP_ID, "ws28b", DPM_FW_SEMVER);

// =========================================================================
// Shared State & PSRAM History Rings (zero large static DRAM0 arrays!)
// =========================================================================
static FicBoardProfile_t        s_board_cfg    = fic_board_waveshare_s3_28b();
static esp_io_expander_handle_t s_io_expander  = NULL;
static bool                     s_tca_online   = false;
static SemaphoreHandle_t        s_snap_mux     = NULL;
static TaskHandle_t             s_sensor_task_h = NULL;
static TaskHandle_t             s_uifeed_task_h = NULL;
static DpmSnapshot_t            s_snap;

// Rolling 1 Hz pressure history in Octal PSRAM (30 min = 1800 * 20 B = 36 KB)
static DpmChartPoint_t         *s_p_hist       = NULL;
static size_t                   s_p_hist_head  = 0;
static size_t                   s_p_hist_count = 0;

// Rolling VEML7700 lux history in Octal PSRAM (60 * 4 B = 240 B)
static float                   *s_lux_hist     = NULL;
static size_t                   s_lux_head     = 0;
static size_t                   s_lux_count    = 0;

// 1-second bucket accumulator for pressure chart envelope
static bool                     s_bkt_has      = false;
static uint32_t                 s_bkt_start_ms = 0;
static float                    s_bkt_min_pa   = 0.0f;
static float                    s_bkt_max_pa   = 0.0f;
static float                    s_bkt_last_pa  = 0.0f;
static float                    s_bkt_last_ema = 0.0f;

// Streaming statistics (Welford 64-bit)
static DpmWelford_t             s_p_stats;
static DpmWelford_t             s_lux_stats;
static bool                     s_ema_inited   = false;
static float                    s_ema_pa       = 0.0f;
static uint32_t                 s_last_dp_ms   = 0;
static uint32_t                 s_autorange_lo = 0;
static uint32_t                 s_last_alarm_beep_ms = 0;

// Deferred command flags (set from UI callbacks or Serial CLI, executed on owner task)
static volatile bool            s_req_zero          = false;
static volatile bool            s_req_clr_zero      = false;
static volatile bool            s_req_rst_stats     = false;
static volatile bool            s_req_rst_lux_stats = false;
static volatile bool            s_req_lux_rel       = false;
static volatile bool            s_req_rescan_i2c    = false;
static volatile bool            s_req_sdp_mode      = false;
static volatile uint8_t         s_req_sdp_mode_val  = 0;
static volatile bool            s_req_as_led        = false;
static volatile bool            s_req_as_led_val    = false;
static volatile bool            s_req_tilt_tare     = false;
static volatile bool            s_req_tilt_clr      = false;
static volatile bool            s_req_toggle_log    = false;
static volatile bool            s_req_snapshot      = false;
static volatile bool            s_req_toggle_ser    = false;
static volatile bool            s_req_screenshot    = false;
static volatile bool            s_req_wifi_toggle   = false;
static volatile bool            s_req_rtc_set       = false;
static FicRtcTime_t             s_req_rtc_val       = {};

static volatile bool            s_hold_active       = false;
static volatile bool            s_light_hold_active = false;
static bool                     s_screen_dimmed     = false;
static char                     s_wifi_status[48]   = "Idle";
static volatile uint32_t        s_remote_cmd_rx_ms  = 0U;
static volatile bool            s_touch_dbg_active  = false;
static FicStatAgg_t             s_agg_p_60s;
static uint32_t                 s_last_agg_ms       = 0U;

// =========================================================================
// Backlight PWM (GPIO 6, 20 kHz 10-bit LEDC - matches Waveshare 2.8B demo)
// =========================================================================
extern "C" void dpm_set_backlight_pwm(uint8_t brightness_pct)
{
    if (brightness_pct > 100U) brightness_pct = 100U;
    uint32_t duty = ((uint32_t)brightness_pct * 1023U) / 100U;
    ledcWrite(FIC_WS28B_BK_LIGHT_PIN, duty);
}

static void init_backlight_cb(void)
{
    ledcAttach(FIC_WS28B_BK_LIGHT_PIN, 20000, 10);
    dpm_set_backlight_pwm(g_dpm_settings.brightness);
}

// =========================================================================
// Shared Log & Snapshot Helpers
// =========================================================================
extern "C" int dpm_log_printf(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    int n = fic_log_ctrl_vwrite_raw(fmt, args);
    va_end(args);
    return n;
}

extern "C" void dpm_beep(DpmBeepPattern_t pattern)
{
    dpm_audio_play(pattern);
}

extern "C" void dpm_get_snapshot(DpmSnapshot_t *out)
{
    if (out == NULL) return;
    if (s_snap_mux && xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(25)) == pdTRUE) {
        *out = s_snap;
        xSemaphoreGive(s_snap_mux);
    }
}

static void push_pressure_history_locked(const DpmChartPoint_t &pt)
{
    if (s_p_hist == NULL) return;
    s_p_hist[s_p_hist_head] = pt;
    s_p_hist_head = (s_p_hist_head + 1U) % DPM_CHART_HISTORY_CAP;
    if (s_p_hist_count < DPM_CHART_HISTORY_CAP) {
        s_p_hist_count++;
    }
}

static void push_lux_history_locked(float lux)
{
    if (s_lux_hist == NULL) return;
    s_lux_hist[s_lux_head] = lux;
    s_lux_head = (s_lux_head + 1U) % 60U;
    if (s_lux_count < 60U) {
        s_lux_count++;
    }
}

extern "C" size_t dpm_get_pressure_history(DpmChartPoint_t *out, size_t max_points, uint32_t window_sec)
{
    if (out == NULL || max_points == 0U || s_p_hist == NULL || s_snap_mux == NULL) return 0U;
    if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(20)) != pdTRUE) return 0U;

    size_t avail = s_p_hist_count;
    if (avail == 0U) {
        xSemaphoreGive(s_snap_mux);
        return 0U;
    }

    size_t want = (window_sec > 0U && window_sec < avail) ? (size_t)window_sec : avail;
    size_t start_idx = (s_p_hist_head + DPM_CHART_HISTORY_CAP - want) % DPM_CHART_HISTORY_CAP;

    size_t out_n = 0;
    if (want <= max_points) {
        for (size_t i = 0; i < want; i++) {
            out[out_n++] = s_p_hist[(start_idx + i) % DPM_CHART_HISTORY_CAP];
        }
    } else {
        // Downsample preserving min/max envelope within each bin
        for (size_t b = 0; b < max_points; b++) {
            size_t i0 = (b * want) / max_points;
            size_t i1 = ((b + 1U) * want) / max_points;
            if (i1 <= i0) i1 = i0 + 1U;
            DpmChartPoint_t agg = s_p_hist[(start_idx + i0) % DPM_CHART_HISTORY_CAP];
            for (size_t i = i0 + 1U; i < i1 && i < want; i++) {
                const DpmChartPoint_t &p = s_p_hist[(start_idx + i) % DPM_CHART_HISTORY_CAP];
                if (p.min_pa < agg.min_pa) agg.min_pa = p.min_pa;
                if (p.max_pa > agg.max_pa) agg.max_pa = p.max_pa;
                agg.dp_pa = p.dp_pa;
                agg.ema_pa = p.ema_pa;
                agg.t_ms = p.t_ms;
            }
            out[out_n++] = agg;
        }
    }

    xSemaphoreGive(s_snap_mux);
    return out_n;
}

extern "C" size_t dpm_get_lux_history(float *out, size_t max_points)
{
    if (out == NULL || max_points == 0U || s_lux_hist == NULL || s_snap_mux == NULL) return 0U;
    if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(15)) != pdTRUE) return 0U;

    size_t n = (s_lux_count < max_points) ? s_lux_count : max_points;
    size_t start = (s_lux_head + 60U - n) % 60U;
    for (size_t i = 0; i < n; i++) {
        out[i] = s_lux_hist[(start + i) % 60U];
    }
    xSemaphoreGive(s_snap_mux);
    return n;
}

// =========================================================================
// Non-Blocking UI Command Entry Points
// =========================================================================
extern "C" void dpm_request_zero_tare(void)          { s_req_zero = true; }
extern "C" void dpm_request_clear_tare(void)         { s_req_clr_zero = true; }
extern "C" void dpm_request_stats_reset(void)        { s_req_rst_stats = true; }
extern "C" void dpm_request_light_stats_reset(void)  { s_req_rst_lux_stats = true; }
extern "C" void dpm_request_light_rel_toggle(void)   { s_req_lux_rel = true; }
extern "C" void dpm_request_toggle_hold(void)        { s_hold_active = !s_hold_active; }
extern "C" void dpm_request_toggle_light_hold(void)  { s_light_hold_active = !s_light_hold_active; }
extern "C" void dpm_request_tilt_tare(void)          { s_req_tilt_tare = true; }
extern "C" void dpm_request_tilt_tare_clear(void)    { s_req_tilt_clr = true; }
extern "C" void dpm_request_toggle_log(void)         { s_req_toggle_log = true; }
extern "C" void dpm_request_snapshot_point(void)     { s_req_snapshot = true; }
extern "C" void dpm_request_toggle_serial_log(void)  { s_req_toggle_ser = true; }
extern "C" void dpm_request_i2c_rescan(void)         { s_req_rescan_i2c = true; }
extern "C" void dpm_request_screenshot(void)         { s_req_screenshot = true; }
extern "C" void dpm_request_wifi_toggle(void)        { s_req_wifi_toggle = true; }

extern "C" void dpm_request_step_range(int delta)
{
    dpm_settings_lock(0);
    g_dpm_settings.auto_range = false;
    int idx = (int)g_dpm_settings.range_index + delta;
    if (idx < 0) idx = 0;
    if (idx >= (int)DPM_NUM_RANGES) idx = (int)DPM_NUM_RANGES - 1;
    g_dpm_settings.range_index = (uint8_t)idx;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

extern "C" void dpm_request_toggle_auto_range(void)
{
    dpm_settings_lock(0);
    g_dpm_settings.auto_range = !g_dpm_settings.auto_range;
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
}

extern "C" void dpm_request_apply_preset(uint8_t preset_idx)
{
    dpm_settings_lock(0);
    dpm_settings_apply_preset_fields(&g_dpm_settings, preset_idx);
    dpm_settings_unlock();
    dpm_mark_settings_dirty();
    s_req_rst_stats = true;
    char msg[48];
    snprintf(msg, sizeof(msg), "Preset: %s", dpm_math_get_preset(preset_idx)->name);
    dpm_post_toast(msg, 1800U);
}

extern "C" void dpm_request_sdp_mode_change(uint8_t sdp_mode)
{
    dpm_settings_lock(0);
    g_dpm_settings.sdp_mode = sdp_mode % 3U;
    dpm_settings_unlock();
    s_req_sdp_mode_val = sdp_mode % 3U;
    s_req_sdp_mode = true;
    dpm_mark_settings_dirty();
}

extern "C" void dpm_request_as7341_led(bool enable)
{
    dpm_settings_lock(0);
    g_dpm_settings.as7341_led_enabled = enable;
    dpm_settings_unlock();
    s_req_as_led_val = enable;
    s_req_as_led = true;
    dpm_mark_settings_dirty();
}

extern "C" void dpm_request_set_rtc_local(uint16_t year, uint8_t month, uint8_t day,
                                          uint8_t hour, uint8_t minute, uint8_t second)
{
    s_req_rtc_val.year = year;
    s_req_rtc_val.month = month;
    s_req_rtc_val.day = day;
    s_req_rtc_val.hour = hour;
    s_req_rtc_val.minute = minute;
    s_req_rtc_val.second = second;
    s_req_rtc_set = true;
}

// =========================================================================
// Web Portal Callbacks (fic_web_portal)
// =========================================================================
static void portal_on_status(const char *status_text)
{
    if (status_text == NULL) return;
    snprintf(s_wifi_status, sizeof(s_wifi_status), "%s", status_text);
    dpm_log_printf("[PORTAL] %s\n", status_text);
}

static void portal_on_set_time(uint16_t y, uint8_t mo, uint8_t d, uint8_t h, uint8_t mi, uint8_t s)
{
    // fic_web_portal supplies UTC datetime on NTP / Set Time
    fic_rtc_set_from_utc(y, mo, d, h, mi, s, true);
    dpm_sensors_rtc_mark_valid(true);
    fic_log_ctrl_note_clock_sync("NTP");
    fic_device_life_note_utc_valid((uint32_t)time(NULL));
    dpm_post_toast("RTC synced from Portal/NTP", 2200U);
}

static void portal_on_file_uploaded(const char *filename, const char *fs_key)
{
    (void)fs_key;
    if (filename != NULL && strstr(filename, "settings.json") != NULL) {
        dpm_settings_load();
        dpm_set_backlight_pwm(g_dpm_settings.brightness);
        fic_log_ctrl_set_tz(dpm_settings_get_effective_utc_offset_min(), g_dpm_settings.timezone_label);
        if (g_dpm_settings.serial_log_enabled != dpm_storage_is_serial_log_active()) {
            s_req_toggle_ser = true;
        }
        dpm_post_toast("settings.json reloaded", 2000U);
    }
}

static void portal_on_remote_cmd_rx(void)
{
    s_remote_cmd_rx_ms = millis();
}

static bool portal_is_write_locked(char *reason_out, size_t reason_sz)
{
    if (dpm_storage_is_csv_log_active()) {
        if (reason_out && reason_sz > 0U) {
            snprintf(reason_out, reason_sz, "CSV recording in progress - stop logging first");
        }
        return true;
    }
    return false;
}

static void configure_web_portal(void)
{
    FicWebPortalCfg_t wcfg;
    memset(&wcfg, 0, sizeof(wcfg));
    wcfg.portal_title = "Differential Pressure & Light Meter";
    wcfg.version_str = DPM_FIRMWARE_VERSION;
    wcfg.ap_ssid = DPM_DEFAULT_AP_SSID;
    wcfg.ap_password = "";
    wcfg.ntp_server = DPM_DEFAULT_NTP_SERVER;
    wcfg.http_port = DPM_WEB_PORTAL_PORT;
    wcfg.primary_fs = dpm_storage_is_sd_mounted() ? (fs::FS *)&SD_MMC : (fs::FS *)&FFat;
    wcfg.primary_label = dpm_storage_is_sd_mounted() ? "MicroSD" : "FFat";
    wcfg.primary_vfs_path = dpm_storage_is_sd_mounted() ? "/sdcard" : "/ffat";
    wcfg.fallback_fs = (dpm_storage_is_sd_mounted() && dpm_storage_is_ffat_mounted()) ? (fs::FS *)&FFat : NULL;
    wcfg.fallback_label = "FFat";
    wcfg.fallback_vfs_path = "/ffat";
    wcfg.fs_mux = g_dpm_fs_mux;
    wcfg.mirror_filename = "settings.json";
    wcfg.get_wifi_creds_cb = dpm_settings_get_wifi_creds;
    wcfg.get_ap_creds_cb = dpm_settings_get_ap_creds;
    wcfg.on_status_cb = portal_on_status;
    wcfg.on_set_time_cb = portal_on_set_time;
    wcfg.on_file_uploaded_cb = portal_on_file_uploaded;
    wcfg.is_write_locked_cb = portal_is_write_locked;
    wcfg.is_remote_cmd_enabled_cb = dpm_settings_is_remote_cmd_enabled;
    wcfg.get_remote_cmd_token_cb = dpm_settings_get_remote_cmd_token;
    wcfg.on_remote_cmd_rx_cb = portal_on_remote_cmd_rx;
    wcfg.log_cb = dpm_log_printf;
    wcfg.mdns_hostname = "dpm";
    wcfg.app_id = DPM_APP_ID;
    wcfg.board_id = "ws28b";
    wcfg.ota_enabled = true;
    fic_web_portal_configure(&wcfg);
}

// =========================================================================
// Core 0 Acquisition Task (DpmSensorTask, Prio 2)
// Sequential I2C0 owner for SDP810, VEML7700 (async), AS7341 (async),
// QMI8658C (20 Hz), and PCF85063 (1 Hz). Never holds LVGL lock!
// =========================================================================
static void sensor_task(void *arg)
{
    (void)arg;
    uint32_t last_sdp_ms = 0;
    uint32_t last_imu_ms = 0;
    uint32_t last_rtc_ms = 0;
    uint32_t last_csv_ms = 0;
    uint32_t last_auto_probe_ms = 0;
    uint8_t  active_rng_idx = g_dpm_settings.range_index;

    for (;;) {
        const uint32_t now = millis();

        // 1. Service queued I2C sensor commands safely on Core 0
        if (s_req_rescan_i2c) {
            s_req_rescan_i2c = false;
            // Pause SDP810 continuous streaming cleanly and serialize known-address probe under I2C0 lock
            sdp810_stop();
            dpm_sensors_log_known_i2c0_probe();
            bool p_ok = sdp810_rescan((DpmSdpMode_t)g_dpm_settings.sdp_mode);
            bool v_ok = veml7700_rescan();
            bool a_ok = as7341_rescan();
            char msg[64];
            snprintf(msg, sizeof(msg), "I2C: SDP=%s VEML=%s AS73=%s",
                     p_ok ? "OK" : "-", v_ok ? "OK" : "-", a_ok ? "OK" : "-");
            dpm_post_toast(msg, 2500U);
        }

        if (s_req_sdp_mode) {
            s_req_sdp_mode = false;
            sdp810_set_mode((DpmSdpMode_t)s_req_sdp_mode_val);
        }

        if (s_req_as_led) {
            s_req_as_led = false;
            as7341_set_led(s_req_as_led_val, 10U);
        }

        if (s_req_rtc_set) {
            s_req_rtc_set = false;
            dpm_sensors_rtc_set_local(s_req_rtc_val.year, s_req_rtc_val.month, s_req_rtc_val.day,
                                      s_req_rtc_val.hour, s_req_rtc_val.minute, s_req_rtc_val.second);
            vTaskDelay(pdMS_TO_TICKS(5));
            dpm_post_toast("RTC clock updated", 1800U);
        }

        if (s_req_rst_stats) {
            s_req_rst_stats = false;
            dpm_welford_reset(&s_p_stats);
            s_ema_inited = false;
            if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(20)) == pdTRUE) {
                s_snap.pressure.sample_count = 0U;
                s_snap.pressure.clip_count = 0U;
                s_snap.pressure.min_pa = s_snap.pressure.tared_pa;
                s_snap.pressure.max_pa = s_snap.pressure.tared_pa;
                s_snap.pressure.mean_pa = s_snap.pressure.tared_pa;
                s_snap.pressure.stddev_pa = 0.0f;
                s_snap.pressure.rms_pa = 0.0f;
                s_snap.pressure.peak_to_peak_pa = 0.0f;
                s_snap.pressure.session_start_ms = now;
                s_p_hist_head = 0;
                s_p_hist_count = 0;
                s_bkt_has = false;
                xSemaphoreGive(s_snap_mux);
            }
            dpm_post_toast("Pressure stats reset", 1400U);
        }

        if (s_req_rst_lux_stats) {
            s_req_rst_lux_stats = false;
            dpm_welford_reset(&s_lux_stats);
            if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(20)) == pdTRUE) {
                s_snap.veml.sample_count = 0U;
                s_snap.veml.min_lux = s_snap.veml.lux;
                s_snap.veml.max_lux = s_snap.veml.lux;
                s_snap.veml.avg_lux = s_snap.veml.lux;
                s_lux_head = 0;
                s_lux_count = 0;
                xSemaphoreGive(s_snap_mux);
            }
            dpm_post_toast("Light stats reset", 1400U);
        }

        if (s_req_lux_rel) {
            s_req_lux_rel = false;
            if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(20)) == pdTRUE) {
                if (s_snap.veml.rel_active) {
                    s_snap.veml.rel_active = false;
                    dpm_post_toast("Relative lux OFF", 1200U);
                } else if (s_snap.veml.valid && s_snap.veml.lux > 0.001f) {
                    s_snap.veml.rel_ref_lux = s_snap.veml.lux;
                    s_snap.veml.rel_active = true;
                    dpm_post_toast("Relative lux ref set", 1400U);
                }
                xSemaphoreGive(s_snap_mux);
            }
        }

        if (s_req_clr_zero) {
            s_req_clr_zero = false;
            dpm_settings_lock(0);
            g_dpm_settings.zero_offset_pa = 0.0f;
            dpm_settings_unlock();
            dpm_mark_settings_dirty();
            dpm_post_toast("Zero offset cleared", 1400U);
        }

        if (s_req_zero) {
            s_req_zero = false;
            if (sdp810_is_online() && s_snap.pressure.valid) {
                // Average 4 fast reads for a clean quiet zero offset
                float sum = 0.0f;
                int got = 0;
                Sdp810Sample_t smp;
                for (int i = 0; i < 4; i++) {
                    if (sdp810_read(&smp)) {
                        sum += smp.pressure_pa;
                        got++;
                    }
                    vTaskDelay(pdMS_TO_TICKS(15));
                }
                if (got > 0) {
                    float z = sum / (float)got;
                    dpm_settings_lock(0);
                    g_dpm_settings.zero_offset_pa = z;
                    bool save_z = g_dpm_settings.persist_zero;
                    dpm_settings_unlock();
                    if (save_z) dpm_mark_settings_dirty();
                    fic_device_life_note_calibration((uint32_t)time(NULL), "SDP_ZERO");
                    dpm_beep(DPM_BEEP_ZERO_OK);
                    char msg[48];
                    snprintf(msg, sizeof(msg), "Zero set (%+.2f Pa)", (double)z);
                    dpm_post_toast(msg, 1800U);
                }
            } else {
                dpm_post_toast("Zero failed: no SDP810", 1600U);
            }
        }

        // Gentle background hot-plug auto-probe every 5 s for any unplugged external sensor
        if ((now - last_auto_probe_ms) >= 5000U) {
            last_auto_probe_ms = now;
            if (!sdp810_is_online() && fic_i2c_probe_optional_addr(DPM_ADDR_SDP810)) {
                if (sdp810_init((DpmSdpMode_t)g_dpm_settings.sdp_mode)) {
                    dpm_post_toast("SDP810 connected!", 1800U);
                }
            }
            if (!veml7700_is_online() && fic_i2c_probe_optional_addr(DPM_ADDR_VEML7700)) {
                if (veml7700_init()) {
                    dpm_post_toast("VEML7700 connected!", 1800U);
                }
            }
            if (!as7341_is_online() && fic_i2c_probe_optional_addr(DPM_ADDR_AS7341)) {
                if (as7341_init()) {
                    dpm_post_toast("AS7341 connected!", 1800U);
                }
            }
        }

        // 2. Poll SDP810 differential pressure at configured 10 / 20 / 50 Hz
        const uint8_t srate = g_dpm_settings.sample_rate_hz ? g_dpm_settings.sample_rate_hz : 10U;
        const uint32_t sdp_period_ms = 1000U / (uint32_t)srate;
        if ((now - last_sdp_ms) >= sdp_period_ms) {
            last_sdp_ms = now;
            Sdp810Sample_t smp;
            bool got = sdp810_is_online() && sdp810_read(&smp);

            if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(15)) == pdTRUE) {
                s_snap.pressure.online = sdp810_is_online();
                s_snap.pressure.read_errors = sdp810_get_error_count();
                s_snap.pressure.product_num = sdp810_get_product_number();
                sdp810_get_serial_hex(s_snap.pressure.serial_hex, sizeof(s_snap.pressure.serial_hex));

                if (got && !s_hold_active) {
                    const float z = g_dpm_settings.zero_offset_pa;
                    const float tared = smp.pressure_pa - z;
                    const bool clipped = (fabsf(smp.pressure_pa) >= DPM_PRESSURE_CLIP_PA);
                    const float dt_s = (s_last_dp_ms > 0U) ? ((float)(now - s_last_dp_ms) * 0.001f) : (1.0f / (float)srate);
                    s_last_dp_ms = now;

                    s_ema_pa = dpm_math_ema_step(s_ema_pa, tared, dt_s, g_dpm_settings.ema_tau_s, !s_ema_inited);
                    s_ema_inited = true;

                    if (s_p_stats.count == 0U) s_snap.pressure.session_start_ms = now;
                    dpm_welford_push(&s_p_stats, tared);
                    fic_stat_agg_push(&s_agg_p_60s, tared);

                    float vel = 0.0f, cfm = 0.0f, m3h = 0.0f;
                    dpm_math_compute_pitot_flow(tared, smp.temperature_c,
                                                g_dpm_settings.pitot_k_factor,
                                                g_dpm_settings.duct_area_cm2,
                                                &vel, &cfm, &m3h);

                    int8_t ast = 0;
                    if (g_dpm_settings.alarm_enabled) {
                        if (tared < g_dpm_settings.alarm_low_pa) ast = -1;
                        else if (tared > g_dpm_settings.alarm_high_pa) ast = +1;
                        if ((ast != 0 || clipped) && (now - s_last_alarm_beep_ms) >= 3000U) {
                            s_last_alarm_beep_ms = now;
                            dpm_beep(DPM_BEEP_ALARM);
                        }
                    }

                    s_snap.pressure.valid = true;
                    s_snap.pressure.clipped = clipped;
                    if (clipped) s_snap.pressure.clip_count++;
                    s_snap.pressure.scale_factor = smp.scale_factor;
                    s_snap.pressure.raw_pa = smp.pressure_pa;
                    s_snap.pressure.tared_pa = tared;
                    s_snap.pressure.ema_pa = s_ema_pa;
                    s_snap.pressure.min_pa = s_p_stats.min_val;
                    s_snap.pressure.max_pa = s_p_stats.max_val;
                    s_snap.pressure.mean_pa = dpm_welford_mean(&s_p_stats);
                    s_snap.pressure.stddev_pa = dpm_welford_stddev(&s_p_stats);
                    s_snap.pressure.rms_pa = dpm_welford_rms(&s_p_stats);
                    s_snap.pressure.peak_to_peak_pa = s_p_stats.max_val - s_p_stats.min_val;
                    s_snap.pressure.temp_c = smp.temperature_c;
                    s_snap.pressure.vel_mps = vel;
                    s_snap.pressure.flow_cfm = cfm;
                    s_snap.pressure.flow_m3h = m3h;
                    s_snap.pressure.sample_count = s_p_stats.count;
                    s_snap.pressure.last_update_ms = now;
                    s_snap.pressure.alarm_state = ast;

                    // Update active range (auto-range with hysteresis or manual)
                    if (g_dpm_settings.auto_range) {
                        active_rng_idx = dpm_math_update_auto_range(
                            active_rng_idx, fabsf(tared), now, &s_autorange_lo);
                    } else {
                        active_rng_idx = g_dpm_settings.range_index;
                        s_autorange_lo = 0U;
                    }

                    // Accumulate into 1-second chart envelope bucket
                    if (!s_bkt_has) {
                        s_bkt_has = true;
                        s_bkt_start_ms = now;
                        s_bkt_min_pa = tared;
                        s_bkt_max_pa = tared;
                    } else {
                        if (tared < s_bkt_min_pa) s_bkt_min_pa = tared;
                        if (tared > s_bkt_max_pa) s_bkt_max_pa = tared;
                    }
                    s_bkt_last_pa = tared;
                    s_bkt_last_ema = s_ema_pa;

                    if ((now - s_bkt_start_ms) >= 1000U) {
                        DpmChartPoint_t pt = { now, s_bkt_last_pa, s_bkt_last_ema, s_bkt_min_pa, s_bkt_max_pa };
                        push_pressure_history_locked(pt);
                        s_bkt_has = false;
                    }
                } else if (!g_dpm_settings.auto_range) {
                    active_rng_idx = g_dpm_settings.range_index;
                }

                s_snap.active_range_idx = active_rng_idx;
                s_snap.active_range_pa = dpm_math_range_pa(active_rng_idx);
                xSemaphoreGive(s_snap_mux);
            }
        }

        // 3. Non-blocking async VEML7700 poll (never stalls SDP810!)
        Veml7700Sample_t vsmp;
        bool v_got = veml7700_poll(now, &vsmp);
        if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(10)) == pdTRUE) {
            s_snap.veml.online = veml7700_is_online();
            if (v_got && !s_light_hold_active) {
                dpm_welford_push(&s_lux_stats, vsmp.lux);
                s_snap.veml.valid = true;
                s_snap.veml.saturated = vsmp.saturated;
                s_snap.veml.lux = vsmp.lux;
                s_snap.veml.lux_linear = vsmp.lux_linear;
                s_snap.veml.fc = vsmp.fc;
                s_snap.veml.als_raw = vsmp.als_raw;
                s_snap.veml.white_raw = vsmp.white_raw;
                s_snap.veml.gain_idx = vsmp.gain_idx;
                s_snap.veml.gain_val = vsmp.gain_val;
                s_snap.veml.it_idx = vsmp.it_idx;
                s_snap.veml.it_ms = vsmp.it_ms;
                s_snap.veml.min_lux = s_lux_stats.min_val;
                s_snap.veml.max_lux = s_lux_stats.max_val;
                s_snap.veml.avg_lux = dpm_welford_mean(&s_lux_stats);
                s_snap.veml.sample_count = s_lux_stats.count;
                s_snap.veml.last_update_ms = now;
                push_lux_history_locked(vsmp.lux);
            }
            xSemaphoreGive(s_snap_mux);
        }

        // 4. Non-blocking async AS7341 2-bank SMUX + flicker poll
        As7341Sample_t asmp;
        bool a_got = as7341_poll(now, &asmp);
        if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(10)) == pdTRUE) {
            s_snap.as7341.online = as7341_is_online();
            if (a_got && !s_light_hold_active) {
                s_snap.as7341.valid = true;
                s_snap.as7341.saturated = asmp.saturated;
                s_snap.as7341.led_on = asmp.led_on;
                memcpy(s_snap.as7341.ch, asmp.ch, sizeof(asmp.ch));
                s_snap.as7341.clear_ch = asmp.clear_ch;
                s_snap.as7341.nir_ch = asmp.nir_ch;
                s_snap.as7341.gain_code = asmp.gain_code;
                s_snap.as7341.gain_x = asmp.gain_x;
                s_snap.as7341.atime = asmp.atime;
                s_snap.as7341.astep = asmp.astep;
                s_snap.as7341.flicker_hz = asmp.flicker_hz;
                s_snap.as7341.cct_est_k = dpm_math_as7341_estimate_cct_k(asmp.ch, asmp.saturated);
                s_snap.as7341.sample_count++;
                s_snap.as7341.last_update_ms = now;
            }
            xSemaphoreGive(s_snap_mux);
        }

        // 5. Onboard QMI8658C IMU @ 20 Hz (bubble level + tilt)
        if ((now - last_imu_ms) >= 50U) {
            last_imu_ms = now;
            DpmImuData_t imud = {};
            dpm_sensors_imu_read(&imud);

            if (s_req_tilt_tare) {
                s_req_tilt_tare = false;
                if (imud.online) {
                    // Add current relative angle to existing tare to zero current pose
                    dpm_settings_lock(0);
                    float np = g_dpm_settings.tilt_tare_pitch_deg + imud.pitch_deg;
                    float nr = g_dpm_settings.tilt_tare_roll_deg + imud.roll_deg;
                    if (np < -45.0f) np = -45.0f;
                    if (np >  45.0f) np =  45.0f;
                    if (nr < -45.0f) nr = -45.0f;
                    if (nr >  45.0f) nr =  45.0f;
                    g_dpm_settings.tilt_tare_pitch_deg = np;
                    g_dpm_settings.tilt_tare_roll_deg = nr;
                    dpm_settings_unlock();
                    dpm_sensors_imu_set_tare(np, nr);
                    dpm_mark_settings_dirty();
                    dpm_post_toast("Level tare set", 1400U);
                }
            }
            if (s_req_tilt_clr) {
                s_req_tilt_clr = false;
                dpm_settings_lock(0);
                g_dpm_settings.tilt_tare_pitch_deg = 0.0f;
                g_dpm_settings.tilt_tare_roll_deg = 0.0f;
                dpm_settings_unlock();
                dpm_sensors_imu_set_tare(0.0f, 0.0f);
                dpm_mark_settings_dirty();
                dpm_post_toast("Level tare cleared", 1400U);
            }

            if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(10)) == pdTRUE) {
                s_snap.imu = imud;
                xSemaphoreGive(s_snap_mux);
            }
        }

        // 6. Onboard PCF85063 RTC local datetime @ 1 Hz
        if ((now - last_rtc_ms) >= 1000U) {
            last_rtc_ms = now;
            FicRtcTime_t dt;
            dpm_sensors_rtc_get_local(&dt);
            if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(10)) == pdTRUE) {
                s_snap.rtc_online = dpm_sensors_rtc_is_online();
                s_snap.rtc_time_valid = dpm_sensors_rtc_is_valid();
                s_snap.rtc_local = dt;
                xSemaphoreGive(s_snap_mux);
            }
        }

        // 7. Periodic 60 s Aggregated KPI summary (L1|...|AGG|INFO|SENS|...)
        if (s_last_agg_ms == 0U) {
            s_last_agg_ms = now;
        } else if ((now - s_last_agg_ms) >= 60000U) {
            s_last_agg_ms = now;
            if (s_agg_p_60s.count > 0U) {
                uint32_t r_vs = 0U, r_bb = 0U, r_heals = 0U;
                int32_t r_dt = 0, r_base = 0;
                display_28b_get_rgb_diag(&r_vs, &r_bb, &r_dt, &r_base, &r_heals);
                FIC_LOG_AGG(FIC_CAT_SENS,
                            "win_s=60;n=%lu;dp_min=%.2f;dp_max=%.2f;dp_mean=%.2f;dram=%lu;i2c0_err=%lu;heals=%lu",
                            (unsigned long)s_agg_p_60s.count,
                            (double)s_agg_p_60s.min_val,
                            (double)s_agg_p_60s.max_val,
                            (double)fic_stat_agg_mean(&s_agg_p_60s),
                            (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                            (unsigned long)fic_i2c_get_bus_err_count(0U),
                            (unsigned long)r_heals);
                fic_stat_agg_reset(&s_agg_p_60s);
            }
        }

        // 8. Feed PSRAM CSV ring logger at configured log_rate_hz (non-blocking memcpy!)
        if (dpm_storage_is_csv_log_active()) {
            uint8_t lhz = g_dpm_settings.log_rate_hz ? g_dpm_settings.log_rate_hz : 2U;
            uint32_t lper = 1000U / (uint32_t)lhz;
            if ((now - last_csv_ms) >= lper) {
                last_csv_ms = now;
                DpmSnapshot_t snap_copy;
                dpm_get_snapshot(&snap_copy);
                snap_copy.uptime_ms = now;
                dpm_storage_feed_csv_sample(
                    &snap_copy,
                    dpm_math_get_preset(g_dpm_settings.preset)->short_name,
                    dpm_math_unit_label(g_dpm_settings.pressure_unit),
                    dpm_math_get_tag(g_dpm_settings.preset, g_dpm_settings.active_tag_idx));
            }
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

// =========================================================================
// Core 1 UI Feed & Battery Task (DpmUiFeedTask, Prio 2)
// =========================================================================
static void ui_feed_task(void *arg)
{
    (void)arg;
    uint32_t last_bat_ms = 0;

    for (;;) {
        const uint32_t now = millis();

        if (last_bat_ms == 0U || (now - last_bat_ms) >= 1000U) {
            last_bat_ms = now;
            DpmBatteryData_t bd = {};
            dpm_sensors_battery_sample(g_dpm_settings.bat_cal_factor,
                                       g_dpm_settings.bat_capacity_mah,
                                       s_screen_dimmed ? 10U : g_dpm_settings.brightness,
                                       fic_web_portal_is_active(),
                                       &bd);
            uint64_t sd_free = 0, sd_tot = 0, ff_free = 0;
            dpm_storage_get_space(&sd_free, &sd_tot, &ff_free);

            if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(15)) == pdTRUE) {
                s_snap.battery = bd;
                s_snap.tca9554_online = s_tca_online;
                s_snap.gt911_online = display_28b_is_touch_online();
                s_snap.sd_mounted = dpm_storage_is_sd_mounted();
                s_snap.ffat_mounted = dpm_storage_is_ffat_mounted();
                s_snap.sd_free_mb = sd_free;
                s_snap.sd_total_mb = sd_tot;
                s_snap.ffat_free_kb = ff_free;
                s_snap.log_active = dpm_storage_is_csv_log_active();
                s_snap.log_mode = (uint8_t)dpm_storage_get_csv_log_mode();
                s_snap.log_samples = dpm_storage_get_csv_samples();
                s_snap.log_bytes = dpm_storage_get_csv_bytes();
                s_snap.log_drops = dpm_storage_get_csv_drops();
                s_snap.snapshot_count = dpm_storage_get_snapshot_count();
                snprintf(s_snap.log_filename, sizeof(s_snap.log_filename), "%s", dpm_storage_get_csv_filename());
                s_snap.serial_log_active = dpm_storage_is_serial_log_active();
                s_snap.serial_log_bytes = dpm_storage_get_serial_log_bytes();
                s_snap.wifi_active = fic_web_portal_is_active();
                s_snap.wifi_softap = fic_web_portal_is_softap();
                s_snap.wifi_starting = fic_web_portal_is_starting();
                s_snap.wifi_busy = fic_web_portal_is_busy();
                snprintf(s_snap.wifi_ip, sizeof(s_snap.wifi_ip), "%s", fic_web_portal_get_ip());
                snprintf(s_snap.wifi_status, sizeof(s_snap.wifi_status), "%s", s_wifi_status);
                s_snap.i2c0_errors = fic_i2c_get_bus_err_count(0U);
                s_snap.dram_free_bytes = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
                s_snap.dram_largest_bytes = (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
                s_snap.psram_free_bytes = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
                fic_device_life_tick_runtime(now / 1000U, s_snap.dram_free_bytes);
                xSemaphoreGive(s_snap_mux);
            }
        }

        DpmSnapshot_t snap;
        dpm_get_snapshot(&snap);
        snap.hold_active = s_hold_active;
        snap.light_hold_active = s_light_hold_active;
        snap.remote_cmd_armed = fic_web_portal_is_remote_cmd_armed();
        snap.remote_cmd_rx_ms = s_remote_cmd_rx_ms;
        snap.uptime_ms = now;

        if (display_28b_lvgl_lock(40)) {
            dpm_ui_update(&snap);
            display_28b_lvgl_unlock();
        }

        static uint8_t s_last_noted_tile = 0xFFU;
        const uint8_t cur_tile = dpm_ui_get_active_tile();
        if (cur_tile != s_last_noted_tile) {
            s_last_noted_tile = cur_tile;
            fic_device_life_note_tile(cur_tile);
        }

        vTaskDelay(pdMS_TO_TICKS(100)); // 10 Hz crisp UI update
    }
}

// =========================================================================
// Shared Screenshot Helper & Generalized Observability / Command Router
// =========================================================================
static bool run_screenshot_capture(char *path_out, size_t path_sz, uint32_t *bytes_out, uint32_t *ms_out)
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
        dpm_set_backlight_pwm(s_screen_dimmed ? 10U : g_dpm_settings.brightness);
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
                     s_uifeed_task_h ? (unsigned long)uxTaskGetStackHighWaterMark(s_uifeed_task_h) : 0UL,
                     s_sensor_task_h ? (unsigned long)uxTaskGetStackHighWaterMark(s_sensor_task_h) : 0UL);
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
    s_remote_cmd_rx_ms = millis();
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
        s_uifeed_task_h ? (unsigned long)uxTaskGetStackHighWaterMark(s_uifeed_task_h) : 0UL,
        s_sensor_task_h ? (unsigned long)uxTaskGetStackHighWaterMark(s_sensor_task_h) : 0UL,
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
static bool ui_act_hold(const char *a, char *out, size_t sz)     { (void)a; dpm_request_toggle_hold(); snprintf(out, sz, "hold=%d", s_hold_active ? 1 : 0); return true; }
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
    bool ok = run_screenshot_capture(p, sizeof(p), &bytes, &ms);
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

static void register_dpm_diag_router(void)
{
    FicCmdHooks_t h = {};
    h.app_id                 = DPM_APP_ID;
    h.fw_ver                 = DPM_FW_SEMVER;
    h.get_health_ext_json_cb = dpm_health_ext_json;
    h.get_tasks_hwm_cb       = dpm_tasks_hwm_cb;
    h.select_tile_cb         = dpm_select_tile_cb;
    h.get_active_tile_cb     = dpm_get_active_tile_cb;
    h.request_shot_cb        = run_screenshot_capture;
    h.list_dir_cb            = dpm_list_dir_cb;
    h.on_remote_cmd_rx_cb    = dpm_on_remote_cmd_rx;
    fic_cmd_init(&h);
    fic_cmd_register_ext(kDpmExtCmds, sizeof(kDpmExtCmds) / sizeof(kDpmExtCmds[0]));
    fic_ui_sim_register_actions(kDpmUiActions, sizeof(kDpmUiActions) / sizeof(kDpmUiActions[0]));
}

// =========================================================================
// Arduino setup() - Strict Waveshare 2.8B Bring-Up Sequence
// =========================================================================
void setup()
{
    Serial.begin(115200);
    delay(400);

    fic_device_life_init(DPM_APP_ID, DPM_FW_SEMVER);
    dpm_storage_init_early_log();
    fic_device_life_emit_boot_records();
    fic_stat_agg_reset(&s_agg_p_60s);

    FIC_LOG_EVT(FIC_CAT_SYS, "board=%s;flash_mb=%lu;psram_kb=%lu",
                s_board_cfg.name,
                (unsigned long)(ESP.getFlashChipSize() / (1024UL * 1024UL)),
                (unsigned long)(heap_caps_get_total_size(MALLOC_CAP_SPIRAM) / 1024UL));

    s_snap_mux = xSemaphoreCreateMutex();
    memset(&s_snap, 0, sizeof(s_snap));
    dpm_welford_reset(&s_p_stats);
    dpm_welford_reset(&s_lux_stats);

    // Allocate rolling chart histories in Octal PSRAM (0 B static DRAM0)
    s_p_hist = (DpmChartPoint_t *)heap_caps_malloc(
        sizeof(DpmChartPoint_t) * DPM_CHART_HISTORY_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_lux_hist = (float *)heap_caps_malloc(
        sizeof(float) * 60U, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

    // BOOT button (GPIO 0) reserved strictly for long-press (>= 1.5 s) BMP screenshots
    pinMode(FIC_WS28B_BOOT_BTN_PIN, INPUT_PULLUP);

    // 1. Initialize shared I2C0 bus (18-clock open-drain bus clear + ESP-IDF i2c_master)
    fic_i2c_set_log_callback(dpm_log_printf);
    if (!fic_i2c_init_from_board(&s_board_cfg)) {
        FIC_LOG_FLT(FIC_LVL_ERR, FIC_CAT_I2C, "ev=I2C0_INIT_FAIL");
    }

    // 2. Initialize TCA9554PWR (0x20) with IMU_INT1/IMU_INT2/RTC_INT strictly as INPUTS!
    if (esp_io_expander_new_i2c_tca9554(fic_i2c0_bus, s_board_cfg.display.tca9554_addr, &s_io_expander) == ESP_OK) {
        s_tca_online = true;
        esp_io_expander_set_dir(s_io_expander, s_board_cfg.display.exio_input_mask, IO_EXPANDER_INPUT);
        esp_io_expander_set_dir(s_io_expander, s_board_cfg.display.exio_output_mask, IO_EXPANDER_OUTPUT);
        // Safe idle defaults: Buzzer OFF, LCD_CS HIGH, SD_CS HIGH, LCD_RST HIGH, TP_RST HIGH
        esp_io_expander_set_level(s_io_expander, FIC_WS28B_EXIO_BUZZER, 0);
        esp_io_expander_set_level(s_io_expander,
                                  FIC_WS28B_EXIO_LCD_CS | FIC_WS28B_EXIO_SD_CS |
                                  FIC_WS28B_EXIO_LCD_RST | FIC_WS28B_EXIO_TP_RST, 1);
        dpm_log_printf("[IO] TCA9554PWR ONLINE (0x20, IN=0x%02lX OUT=0x%02lX)\n",
                       (unsigned long)s_board_cfg.display.exio_input_mask,
                       (unsigned long)s_board_cfg.display.exio_output_mask);
    } else {
        FIC_LOG_FLT(FIC_LVL_ERR, FIC_CAT_I2C, "ev=TCA9554_FAIL;addr=0x20");
    }

    // 3. ST7701S 3-wire SPI init -> releases SPI2_HOST -> RGB panel -> GT911 touch
    //    MUST execute BEFORE SD_MMC.begin() because GPIO 1 & 2 are shared!
    //    Defer NVS commits while RGB GDMA is scanning to avoid SPI Flash stalls.
    fic_device_life_set_defer_nvs(true);
    DpmDisplay28bCfg_t dcfg;
    memset(&dcfg, 0, sizeof(dcfg));
    dcfg.io_expander = s_io_expander;
    dcfg.pclk_hz = DPM_RGB_PCLK_HZ;
    dcfg.rotate_180 = (DPM_DISPLAY_ROTATE_180 != 0);
    dcfg.init_backlight_cb = init_backlight_cb;
    dcfg.create_ui_cb = dpm_ui_create;
    display_28b_init_panel_and_touch(&dcfg);

    // 4. Mount 1-bit SD_MMC (CLK=2, CMD=1, D0=42, D3=EXIO4) + FFat fallback
    dpm_storage_mount(s_io_expander);

    // 5. Load atomic JSON settings (SD_MMC preferred, FFat fallback)
    dpm_settings_load();
    fic_log_ctrl_set_tz(dpm_settings_get_effective_utc_offset_min(), g_dpm_settings.timezone_label);
    display_28b_restart_rgb();

    // 6. Initialize onboard sensors (PCF85063 w/ OS flag check, QMI8658C, GPIO 4 ADC)
    dpm_sensors_log_i2c0_scan();
    dpm_sensors_init();
    if (dpm_sensors_rtc_is_valid()) {
        fic_log_ctrl_note_clock_sync("RTC");
        fic_device_life_note_utc_valid((uint32_t)time(NULL));
    }

    // Activate unified L1 SD session logging only when enabled in settings.json (Tile 5 SER LOG)
    if (dpm_storage_is_sd_mounted() && g_dpm_settings.serial_log_enabled) {
        (void)fic_log_ctrl_activate_sd(DPM_LOGS_DIR);
    }

    // 7. Probe external pluggable I2C0 sensors (all non-fatal!)
    sdp810_init((DpmSdpMode_t)g_dpm_settings.sdp_mode);
    veml7700_init();
    as7341_init();
    if (as7341_is_online()) {
        as7341_set_led(g_dpm_settings.as7341_led_enabled, 10U);
    }

    uint32_t hw_mask = 0U;
    if (s_tca_online)                    hw_mask |= (1UL << 0);
    if (dpm_sensors_rtc_is_online())     hw_mask |= (1UL << 1);
    if (display_28b_is_touch_online())   hw_mask |= (1UL << 2);
    if (dpm_sensors_imu_is_online())     hw_mask |= (1UL << 3);
    if (sdp810_is_online())              hw_mask |= (1UL << 4);
    if (veml7700_is_online())            hw_mask |= (1UL << 5);
    if (as7341_is_online())              hw_mask |= (1UL << 6);
    fic_device_life_note_i2c_mask(hw_mask);

    // 8. Configure Wi-Fi STA/SoftAP file portal + diagnostic command router
    configure_web_portal();
    register_dpm_diag_router();

    // 9. Start Priority-4 non-blocking EXIO8 buzzer task
    dpm_audio_init(s_io_expander);

    // 10. Start LVGL v9.6 UI with scoped Octal PSRAM allocation routing (64 -> 4096 B)
    display_28b_start_lvgl(&dcfg);

    // 11. Launch Core 0 SensorTask & Core 1 UiFeedTask
    xTaskCreatePinnedToCore(sensor_task, "DpmSensors", DPM_SENSOR_TASK_STACK_BYTES,
                            NULL, FIC_PRIO_UI_FEED, &s_sensor_task_h, FIC_CORE_ACQ);
    xTaskCreatePinnedToCore(ui_feed_task, "DpmUiFeed", DPM_UIFEED_TASK_STACK_BYTES,
                            NULL, FIC_PRIO_UI_FEED, &s_uifeed_task_h, FIC_CORE_UI);

    if (g_dpm_settings.auto_log_boot) {
        dpm_storage_start_csv_log((DpmLogMode_t)g_dpm_settings.log_mode);
    }

    dpm_log_printf("[MEM] Post-Setup Heap: DRAM0 free=%lu B (largest=%lu B) | PSRAM free=%lu B\n",
                   (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                   (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                   (unsigned long)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    fic_device_life_note_phase("RUN");
    dpm_log_printf("[BOOT] Ready. Type HELP on USB-CDC serial for CLI commands.\n");
    dpm_beep(DPM_BEEP_BOOT_OK);
}

// =========================================================================
// Priority-1 Background loop() - Sole Owner of Flash / SD I/O & Web Portal
// =========================================================================
void loop()
{
    static bool     s_boot_held = false;
    static bool     s_boot_fired = false;
    static uint32_t s_boot_press_ms = 0;

    const uint32_t now = millis();

    // 1. BOOT button (GPIO 0) long-press (>= 1.5 s) -> lock-free BMP screenshot
    const bool pressed = (digitalRead(FIC_WS28B_BOOT_BTN_PIN) == LOW);
    if (pressed && !s_boot_held) {
        s_boot_held = true;
        s_boot_fired = false;
        s_boot_press_ms = now;
    } else if (pressed && s_boot_held && !s_boot_fired) {
        if ((now - s_boot_press_ms) >= DPM_BOOT_SHOT_HOLD_MS) {
            s_boot_fired = true;
            s_req_screenshot = true;
        }
    } else if (!pressed) {
        s_boot_held = false;
        s_boot_fired = false;
    }

    // 2. Service CSV recording toggle (sole FS writer on loop())
    if (s_req_toggle_log) {
        s_req_toggle_log = false;
        if (dpm_storage_is_csv_log_active()) {
            dpm_storage_stop_csv_log();
            dpm_post_toast("CSV logging stopped", 1800U);
        } else {
            if (dpm_storage_start_csv_log((DpmLogMode_t)g_dpm_settings.log_mode)) {
                dpm_post_toast("CSV logging started", 1800U);
            } else {
                dpm_post_toast("CSV start failed (no storage)", 2200U);
            }
        }
    }

    // 3. Service one-tap labeled snapshot append
    if (s_req_snapshot) {
        s_req_snapshot = false;
        DpmSnapshot_t snap;
        dpm_get_snapshot(&snap);
        snap.uptime_ms = now;
        bool ok = dpm_storage_append_snapshot(
            &snap,
            dpm_math_get_preset(g_dpm_settings.preset)->short_name,
            dpm_math_unit_label(g_dpm_settings.pressure_unit),
            dpm_math_get_tag(g_dpm_settings.preset, g_dpm_settings.active_tag_idx));
        if (ok) {
            dpm_beep(DPM_BEEP_SNAPSHOT);
            char msg[48];
            snprintf(msg, sizeof(msg), "Snapshot #%lu saved",
                     (unsigned long)dpm_storage_get_snapshot_count());
            dpm_post_toast(msg, 1800U);
        } else {
            dpm_beep(DPM_BEEP_SHOT_ERR);
            dpm_post_toast("Snapshot save failed", 2000U);
        }
    }

    // 4. Service serial diagnostic file log toggle
    if (s_req_toggle_ser) {
        s_req_toggle_ser = false;
        if (dpm_storage_is_serial_log_active()) {
            dpm_storage_stop_serial_log();
            dpm_settings_lock(0);
            g_dpm_settings.serial_log_enabled = false;
            dpm_settings_unlock();
            dpm_post_toast("Serial file log OFF", 1600U);
        } else {
            bool ok = dpm_storage_start_serial_log();
            dpm_settings_lock(0);
            g_dpm_settings.serial_log_enabled = ok;
            dpm_settings_unlock();
            dpm_post_toast(ok ? "Serial file log ON" : "Serial log failed", 1600U);
        }
        dpm_mark_settings_dirty();
    }

    // 5. Service lock-free 24-bit BMP screenshot (480x640 = 921,654 B)
    if (s_req_screenshot) {
        s_req_screenshot = false;
        (void)run_screenshot_capture(NULL, 0U, NULL, NULL);
    }

    // 6. Service on-demand Wi-Fi File Portal start/stop
    static bool s_prev_wifi_active = false;
    static bool s_prev_wifi_starting = false;
    if (s_req_wifi_toggle) {
        s_req_wifi_toggle = false;
        if (fic_web_portal_is_active() || fic_web_portal_is_starting()) {
            fic_web_portal_stop();
            dpm_post_toast("Wi-Fi Portal stopped", 1800U);
        } else if (!fic_web_portal_is_busy()) {
            fic_device_life_note_phase("WIFI");
            fic_web_portal_start();
            dpm_post_toast("Starting Wi-Fi Portal...", 2000U);
        }
    }
    fic_web_portal_handle();
    const bool cur_wifi_active = fic_web_portal_is_active();
    const bool cur_wifi_starting = fic_web_portal_is_starting();
    if (cur_wifi_active != s_prev_wifi_active || cur_wifi_starting != s_prev_wifi_starting) {
        s_prev_wifi_active = cur_wifi_active;
        s_prev_wifi_starting = cur_wifi_starting;
        if (!cur_wifi_active && !cur_wifi_starting) {
            fic_device_life_note_phase("RUN");
        }
        display_28b_restart_rgb();
    }

    // 7. Auto-dim backlight when idle (wakes instantly on GT911 touch)
    const uint16_t dim_s = g_dpm_settings.dim_timeout_s;
    if (dim_s > 0U) {
        uint32_t idle_ms = now - display_28b_get_last_activity_ms();
        if (!s_screen_dimmed && idle_ms >= (uint32_t)dim_s * 1000U) {
            s_screen_dimmed = true;
            dpm_set_backlight_pwm(10U);
        } else if (s_screen_dimmed && idle_ms < (uint32_t)dim_s * 1000U) {
            s_screen_dimmed = false;
            dpm_set_backlight_pwm(g_dpm_settings.brightness);
        }
    } else if (s_screen_dimmed) {
        s_screen_dimmed = false;
        dpm_set_backlight_pwm(g_dpm_settings.brightness);
    }

    // 8. Flush PSRAM serial/CSV rings & debounced 5 s atomic settings persistence
    dpm_storage_flush_all();
    dpm_settings_poll_debounced_save();

    // 9. USB-CDC serial CLI & command router tick (REBOOT + TTL expiry)
    fic_cmd_poll_serial(&Serial);
    fic_cmd_tick();

    vTaskDelay(pdMS_TO_TICKS(15));
}
