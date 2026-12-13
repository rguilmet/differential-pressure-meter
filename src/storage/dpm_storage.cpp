#include "dpm_storage.h"
#include "../../user_config.h"
#include "../display_28b/display_28b.h"
#include "../dpm_sensors/dpm_sensors.h"

#include <Arduino.h>
#include <FFat.h>
#include <SD_MMC.h>
#include <stdio.h>
#include <string.h>
#include <display/fic_screenshot.h>
#include <diag/fic_device_life.h>
#include <diag/fic_log_ctrl.h>
#include <storage/fic_fs_manager.h>
#include <storage/fic_ring_logger.h>

SemaphoreHandle_t g_dpm_fs_mux = NULL;

static bool            s_sd_mounted     = false;
static bool            s_ffat_mounted   = false;
static FicRingLogger_t s_csv_logger;
static bool            s_csv_inited     = false;
static DpmLogMode_t    s_csv_mode       = DPM_LOG_MODE_PRESSURE;
static uint32_t        s_csv_samples    = 0U;
static uint32_t        s_snapshot_count = 0U;
static uint64_t        s_sd_free_mb       = 0ULL;
static uint64_t        s_sd_total_mb      = 0ULL;
static uint64_t        s_ffat_free_kb     = 0ULL;
static uint32_t        s_last_space_ms    = 0U;
static volatile bool   s_ffat_space_dirty = true;

static const char *kHdrPressure =
    "timestamp_iso,uptime_ms,preset,dp_raw_pa,dp_tare_pa,dp_avg_pa,dp_min_pa,dp_max_pa,"
    "dp_inh2o,vel_mps,flow_cfm,temp_c,clipped,pitch_deg,roll_deg,bat_v,bat_pct,range_pa,unit,tag\n";

static const char *kHdrLight =
    "timestamp_iso,uptime_ms,veml_lux,veml_fc,veml_als_raw,veml_white_raw,veml_gain,veml_it_ms,"
    "as_f1_415,as_f2_445,as_f3_480,as_f4_515,as_f5_555,as_f6_590,as_f7_630,as_f8_680,"
    "as_clear,as_nir,as_cct_est_k,as_flicker_hz,as_gain,bat_v,tag\n";

static const char *kHdrCombined =
    "timestamp_iso,uptime_ms,preset,dp_raw_pa,dp_tare_pa,dp_avg_pa,dp_inh2o,vel_mps,flow_cfm,"
    "temp_c,clipped,veml_lux,veml_fc,as_f1_415,as_f2_445,as_f3_480,as_f4_515,as_f5_555,"
    "as_f6_590,as_f7_630,as_f8_680,as_clear,as_nir,as_cct_est_k,as_flicker_hz,"
    "pitch_deg,roll_deg,bat_v,bat_pct,tag\n";

static const char *kHdrSnapshot =
    "timestamp_iso,uptime_ms,preset,dp_tare_pa,dp_inh2o,dp_avg_pa,dp_min_pa,dp_max_pa,"
    "temp_c,clipped,vel_mps,flow_cfm,veml_lux,as_cct_est_k,as_flicker_hz,pitch_deg,roll_deg,"
    "bat_v,unit,tag\n";

static uint64_t query_fs_free_kb(fs::FS *fs)
{
    if (fs == &SD_MMC && s_sd_mounted) {
        uint64_t free_b = 0ULL;
        return fic_fs_get_space_bytes("/sdcard", nullptr, &free_b) ? (free_b / 1024ULL) : 0ULL;
    }
    if (fs == &FFat && s_ffat_mounted) {
        return FFat.freeBytes() / 1024ULL;
    }
    return 0ULL;
}

static bool query_sd_free_mb(uint64_t *free_mb_out)
{
    if (!s_sd_mounted || !free_mb_out) {
        return false;
    }
    uint64_t free_b = 0ULL;
    if (!fic_fs_get_space_bytes("/sdcard", nullptr, &free_b)) {
        return false;
    }
    *free_mb_out = free_b / (1024ULL * 1024ULL);
    return true;
}

static void refresh_space_cache_locked(void)
{
    if (s_sd_mounted) {
        uint64_t tot = 0ULL, free_b = 0ULL;
        if (fic_fs_get_space_bytes("/sdcard", &tot, &free_b)) {
            s_sd_total_mb = tot / (1024ULL * 1024ULL);
            s_sd_free_mb = free_b / (1024ULL * 1024ULL);
        } else {
            s_sd_total_mb = 0ULL;
            s_sd_free_mb = 0ULL;
        }
    } else {
        s_sd_total_mb = 0ULL;
        s_sd_free_mb = 0ULL;
    }
    if (s_ffat_mounted && s_ffat_space_dirty) {
        s_ffat_free_kb = FFat.freeBytes() / 1024ULL;
        s_ffat_space_dirty = false;
    } else if (!s_ffat_mounted) {
        s_ffat_free_kb = 0ULL;
    }
    s_last_space_ms = millis();
}

extern "C" void dpm_storage_init_early_log(void)
{
    if (g_dpm_fs_mux == NULL) {
        g_dpm_fs_mux = xSemaphoreCreateMutex();
    }
    fic_fs_set_mutex(g_dpm_fs_mux);
    fic_log_ctrl_attach_stream(&Serial);

    FicLogCtrlCfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.app_id            = DPM_APP_ID;
    cfg.fw_ver            = DPM_FW_SEMVER;
    cfg.board_name        = "ws28b";
    cfg.logs_dir          = DPM_LOGS_DIR;
    cfg.hist_ring_bytes   = DPM_CONSOLE_RING_BYTES;
    cfg.sd_ring_bytes     = DPM_CONSOLE_RING_BYTES;
    cfg.flush_interval_ms = 2000U;
    cfg.capture_esp_log   = false;
    cfg.serial_level      = FIC_LVL_INFO;
    cfg.serial_mask       = FIC_CAT_MASK_ALL;
    cfg.sd_level          = FIC_LVL_INFO;
    cfg.sd_mask           = FIC_CAT_MASK_ALL;
    cfg.sd_free_mb_cb     = query_sd_free_mb;
    fic_log_ctrl_early_init(&cfg);
}

extern "C" void dpm_storage_mount(esp_io_expander_handle_t io_expander)
{
    if (g_dpm_fs_mux == NULL) {
        g_dpm_fs_mux = xSemaphoreCreateMutex();
        fic_fs_set_mutex(g_dpm_fs_mux);
    }

    // Hold SD_CS / D3 (EXIO4) HIGH for 1-bit SD_MMC mode (LCD_CS EXIO3 already HIGH)
    if (io_expander != NULL) {
        esp_io_expander_set_level(io_expander, FIC_WS28B_EXIO_LCD_CS, 1);
        esp_io_expander_set_level(io_expander, FIC_WS28B_EXIO_SD_CS, 1);
        vTaskDelay(pdMS_TO_TICKS(15));
    }

    s_sd_mounted = false;
    if (SD_MMC.setPins(FIC_WS28B_SD_CLK_PIN, FIC_WS28B_SD_CMD_PIN, FIC_WS28B_SD_D0_PIN, -1, -1, -1)) {
        if (SD_MMC.begin("/sdcard", true, false, SDMMC_FREQ_DEFAULT)) {
            if (SD_MMC.cardType() != CARD_NONE) {
                s_sd_mounted = true;
                if (!SD_MMC.exists(DPM_LOGS_DIR)) SD_MMC.mkdir(DPM_LOGS_DIR);
                if (!SD_MMC.exists(DPM_SHOTS_DIR)) SD_MMC.mkdir(DPM_SHOTS_DIR);
                FicStorageHandle_t pri = {
                    .fs = &SD_MMC,
                    .name = "SD_MMC",
                    .vfs_mount_path = "/sdcard",
                    .fs_mux = g_dpm_fs_mux,
                    .is_sd = true,
                    .is_sd_spi = false,
                };
                fic_fs_register_primary(&pri);
            } else {
                SD_MMC.end();
            }
        }
    }

    // Mount internal 9 MB FFat partition as fallback storage (app3M_fat9M_16MB)
    s_ffat_mounted = FFat.begin(true, "/ffat");
    if (s_ffat_mounted) {
        if (!FFat.exists(DPM_LOGS_DIR)) FFat.mkdir(DPM_LOGS_DIR);
        if (!FFat.exists(DPM_SHOTS_DIR)) FFat.mkdir(DPM_SHOTS_DIR);
        FicStorageHandle_t fb = {
            .fs = &FFat,
            .name = "FFat",
            .vfs_mount_path = "/ffat",
            .fs_mux = g_dpm_fs_mux,
            .is_sd = false,
            .is_sd_spi = false,
        };
        fic_fs_register_fallback(&fb);
    }

    s_ffat_space_dirty = true;
    refresh_space_cache_locked();
    if (s_ffat_mounted) {
        display_28b_restart_rgb();
    }
    if (s_sd_mounted) {
        dpm_log_printf("[STORAGE] SD_MMC 1-bit MOUNTED (total=%llu MB, free=%llu MB)\n",
                       (unsigned long long)s_sd_total_mb,
                       (unsigned long long)s_sd_free_mb);
    } else {
        dpm_log_printf("[STORAGE] SD_MMC not mounted (no card or init failed)\n");
    }
    if (s_ffat_mounted) {
        dpm_log_printf("[STORAGE] FFat fallback MOUNTED (free=%llu KB)\n",
                       (unsigned long long)s_ffat_free_kb);
    } else {
        dpm_log_printf("[STORAGE WARN] FFat fallback mount failed\n");
    }
}

extern "C" fs::FS *dpm_storage_get_primary_fs(void)
{
    if (s_sd_mounted) return &SD_MMC;
    if (s_ffat_mounted) return &FFat;
    return NULL;
}

extern "C" fs::FS *dpm_storage_get_fallback_fs(void)
{
    if (s_sd_mounted && s_ffat_mounted) return &FFat;
    return NULL;
}

extern "C" bool dpm_storage_is_sd_mounted(void)   { return s_sd_mounted; }
extern "C" bool dpm_storage_is_ffat_mounted(void) { return s_ffat_mounted; }

extern "C" void dpm_storage_get_space(uint64_t *sd_free_mb, uint64_t *sd_total_mb, uint64_t *ffat_free_kb)
{
    if (sd_free_mb)   *sd_free_mb   = s_sd_free_mb;
    if (sd_total_mb)  *sd_total_mb  = s_sd_total_mb;
    if (ffat_free_kb) *ffat_free_kb = s_ffat_free_kb;
}

extern "C" void dpm_storage_mark_ffat_space_dirty(void)
{
    s_ffat_space_dirty = true;
}

extern "C" bool dpm_storage_start_serial_log(void)
{
    if (!s_sd_mounted) return false;
    return fic_log_ctrl_activate_sd(DPM_LOGS_DIR);
}

extern "C" void dpm_storage_stop_serial_log(void)
{
    fic_log_ctrl_deactivate_sd();
}

extern "C" bool dpm_storage_is_serial_log_active(void)
{
    FicLogStats_t st;
    fic_log_ctrl_get_stats(&st);
    return st.sd_active;
}

extern "C" uint32_t dpm_storage_get_serial_log_bytes(void)
{
    FicLogStats_t st;
    fic_log_ctrl_get_stats(&st);
    return st.bytes_logged;
}

extern "C" bool dpm_storage_start_csv_log(DpmLogMode_t mode)
{
    fs::FS *target = dpm_storage_get_primary_fs();
    if (target == NULL) {
        dpm_log_printf("[LOG ERR] No storage mounted for CSV logging\n");
        return false;
    }
    if (s_csv_inited && fic_ring_logger_is_active(&s_csv_logger)) {
        fic_ring_logger_stop(&s_csv_logger);
    }

    const char *prefix = "dpm";
    const char *hdr = kHdrPressure;
    if (mode == DPM_LOG_MODE_LIGHT) {
        prefix = "light";
        hdr = kHdrLight;
    } else if (mode == DPM_LOG_MODE_COMBINED) {
        prefix = "combo";
        hdr = kHdrCombined;
    }

    if (!s_csv_inited) {
        FicRingLoggerCfg_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.tag = "CSV";
        cfg.fs = target;
        cfg.fs_mux = g_dpm_fs_mux;
        cfg.dir_path = DPM_LOGS_DIR;
        cfg.file_prefix = prefix;
        cfg.file_ext = "csv";
        cfg.header_line = hdr;
        cfg.ring_bytes = DPM_CSV_RING_BYTES;
        cfg.flush_interval_ms = 1500U;
        cfg.drop_oldest = false;
        cfg.timestamp_cb = dpm_sensors_format_filename_timestamp;
        cfg.log_cb = dpm_log_printf;
        if (!fic_ring_logger_init(&s_csv_logger, &cfg)) {
            dpm_log_printf("[LOG ERR] Failed to init CSV PSRAM ring logger\n");
            return false;
        }
        s_csv_inited = true;
    } else {
        s_csv_logger.cfg.fs = target;
        s_csv_logger.cfg.file_prefix = prefix;
        s_csv_logger.cfg.header_line = hdr;
    }

    s_csv_mode = mode;
    s_csv_samples = 0U;
    bool ok = fic_ring_logger_start(&s_csv_logger);
    if (ok) {
        fic_device_life_note_rec();
        FIC_LOG_EVT(FIC_CAT_STOR, "csv_log=START;mode=%u", (unsigned)mode);
    }
    return ok;
}

extern "C" void dpm_storage_stop_csv_log(void)
{
    if (s_csv_inited && fic_ring_logger_is_active(&s_csv_logger)) {
        const bool on_ffat = (s_csv_logger.cfg.fs == &FFat);
        fic_ring_logger_stop(&s_csv_logger);
        if (on_ffat) {
            s_ffat_space_dirty = true;
            display_28b_restart_rgb();
        }
    }
}

extern "C" bool dpm_storage_is_csv_log_active(void)
{
    return s_csv_inited && fic_ring_logger_is_active(&s_csv_logger);
}

extern "C" DpmLogMode_t dpm_storage_get_csv_log_mode(void)
{
    return s_csv_mode;
}

extern "C" void dpm_storage_feed_csv_sample(const DpmSnapshot_t *snap, const char *preset_name,
                                            const char *unit_name, const char *tag)
{
    if (!dpm_storage_is_csv_log_active() || snap == NULL) return;

    char ts[28];
    dpm_sensors_format_iso_timestamp(ts, sizeof(ts));
    const char *p_str = preset_name ? preset_name : "GEN";
    const char *u_str = unit_name ? unit_name : "Pa";
    const char *t_str = tag ? tag : "NOTE";

    char line[384];
    int len = 0;

    if (s_csv_mode == DPM_LOG_MODE_PRESSURE) {
        const DpmPressureData_t *p = &snap->pressure;
        const float inh2o = p->tared_pa / DPM_PA_PER_INH2O;
        len = snprintf(line, sizeof(line),
            "%s,%lu,%s,%.3f,%.3f,%.3f,%.3f,%.3f,%.5f,%.3f,%.2f,%.2f,%d,%.2f,%.2f,%.3f,%u,%.0f,%s,%s\n",
            ts, (unsigned long)snap->uptime_ms, p_str,
            p->raw_pa, p->tared_pa, p->ema_pa, p->min_pa, p->max_pa,
            inh2o, p->vel_mps, p->flow_cfm, p->temp_c,
            p->clipped ? 1 : 0,
            snap->imu.pitch_deg, snap->imu.roll_deg,
            snap->battery.voltage_v, (unsigned)snap->battery.pct,
            snap->active_range_pa, u_str, t_str);
    } else if (s_csv_mode == DPM_LOG_MODE_LIGHT) {
        const DpmVemlData_t *v = &snap->veml;
        const DpmAs7341Data_t *a = &snap->as7341;
        len = snprintf(line, sizeof(line),
            "%s,%lu,%.2f,%.3f,%u,%u,%.3f,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%.0f,%u,%.1f,%.3f,%s\n",
            ts, (unsigned long)snap->uptime_ms,
            v->lux, v->fc, (unsigned)v->als_raw, (unsigned)v->white_raw, v->gain_val, (unsigned)v->it_ms,
            (unsigned)a->ch[0], (unsigned)a->ch[1], (unsigned)a->ch[2], (unsigned)a->ch[3],
            (unsigned)a->ch[4], (unsigned)a->ch[5], (unsigned)a->ch[6], (unsigned)a->ch[7],
            (unsigned)a->clear_ch, (unsigned)a->nir_ch,
            a->cct_est_k, (unsigned)a->flicker_hz, a->gain_x,
            snap->battery.voltage_v, t_str);
    } else {
        const DpmPressureData_t *p = &snap->pressure;
        const DpmVemlData_t *v = &snap->veml;
        const DpmAs7341Data_t *a = &snap->as7341;
        const float inh2o = p->tared_pa / DPM_PA_PER_INH2O;
        len = snprintf(line, sizeof(line),
            "%s,%lu,%s,%.3f,%.3f,%.3f,%.5f,%.3f,%.2f,%.2f,%d,%.2f,%.3f,"
            "%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%.0f,%u,%.2f,%.2f,%.3f,%u,%s\n",
            ts, (unsigned long)snap->uptime_ms, p_str,
            p->raw_pa, p->tared_pa, p->ema_pa, inh2o, p->vel_mps, p->flow_cfm,
            p->temp_c, p->clipped ? 1 : 0,
            v->lux, v->fc,
            (unsigned)a->ch[0], (unsigned)a->ch[1], (unsigned)a->ch[2], (unsigned)a->ch[3],
            (unsigned)a->ch[4], (unsigned)a->ch[5], (unsigned)a->ch[6], (unsigned)a->ch[7],
            (unsigned)a->clear_ch, (unsigned)a->nir_ch,
            a->cct_est_k, (unsigned)a->flicker_hz,
            snap->imu.pitch_deg, snap->imu.roll_deg,
            snap->battery.voltage_v, (unsigned)snap->battery.pct, t_str);
    }

    if (len > 0) {
        size_t wlen = ((size_t)len >= sizeof(line)) ? (sizeof(line) - 1U) : (size_t)len;
        fic_ring_logger_feed(&s_csv_logger, (const uint8_t *)line, wlen);
        s_csv_samples++;
    }
}

extern "C" uint32_t dpm_storage_get_csv_samples(void) { return s_csv_samples; }
extern "C" uint32_t dpm_storage_get_csv_bytes(void)   { return s_csv_inited ? fic_ring_logger_get_bytes_logged(&s_csv_logger) : 0U; }
extern "C" uint32_t dpm_storage_get_csv_drops(void)   { return s_csv_inited ? fic_ring_logger_get_drops(&s_csv_logger) : 0U; }
extern "C" const char *dpm_storage_get_csv_filename(void)
{
    return s_csv_inited ? fic_ring_logger_get_filename(&s_csv_logger) : "";
}

extern "C" bool dpm_storage_append_snapshot(const DpmSnapshot_t *snap, const char *preset_name,
                                            const char *unit_name, const char *tag)
{
    fs::FS *fs = dpm_storage_get_primary_fs();
    if (fs == NULL || snap == NULL) return false;
    if (g_dpm_fs_mux && xSemaphoreTake(g_dpm_fs_mux, pdMS_TO_TICKS(2000)) != pdTRUE) {
        return false;
    }

    bool need_hdr = !fs->exists(DPM_SNAPSHOTS_CSV_PATH);
    File f = fs->open(DPM_SNAPSHOTS_CSV_PATH, FILE_APPEND);
    bool ok = false;
    if (f) {
        if (need_hdr) {
            f.print(kHdrSnapshot);
        }
        char ts[28];
        dpm_sensors_format_iso_timestamp(ts, sizeof(ts));
        const DpmPressureData_t *p = &snap->pressure;
        char row[320];
        snprintf(row, sizeof(row),
            "%s,%lu,%s,%.3f,%.5f,%.3f,%.3f,%.3f,%.2f,%d,%.3f,%.2f,%.2f,%.0f,%u,%.2f,%.2f,%.3f,%s,%s\n",
            ts, (unsigned long)snap->uptime_ms, preset_name ? preset_name : "GEN",
            p->tared_pa, p->tared_pa / DPM_PA_PER_INH2O, p->ema_pa, p->min_pa, p->max_pa,
            p->temp_c, p->clipped ? 1 : 0, p->vel_mps, p->flow_cfm,
            snap->veml.lux, snap->as7341.cct_est_k, (unsigned)snap->as7341.flicker_hz,
            snap->imu.pitch_deg, snap->imu.roll_deg,
            snap->battery.voltage_v, unit_name ? unit_name : "Pa", tag ? tag : "NOTE");
        ok = (f.print(row) > 0);
        f.flush();
        f.close();
        if (ok) s_snapshot_count++;
    }
    if (g_dpm_fs_mux) xSemaphoreGive(g_dpm_fs_mux);
    if (ok && fs == &FFat) {
        s_ffat_space_dirty = true;
        display_28b_restart_rgb();
    }
    if (ok) {
        dpm_log_printf("[SNAP] Point #%lu saved (%s, %.2f Pa)\n",
                       (unsigned long)s_snapshot_count, tag ? tag : "NOTE", snap->pressure.tared_pa);
    }
    return ok;
}

extern "C" uint32_t dpm_storage_get_snapshot_count(void) { return s_snapshot_count; }

extern "C" void dpm_storage_flush_all(void)
{
    fic_log_ctrl_flush();
    if (s_csv_inited && fic_ring_logger_is_active(&s_csv_logger)) {
        fic_ring_logger_flush(&s_csv_logger);
    }

    // Refresh free-space cache every 15 s on background loop() (never on UI tasks)
    const uint32_t now = millis();
    if ((now - s_last_space_ms) >= 15000U) {
        if (g_dpm_fs_mux && xSemaphoreTake(g_dpm_fs_mux, pdMS_TO_TICKS(50)) == pdTRUE) {
            s_ffat_space_dirty = true;
    refresh_space_cache_locked();
    if (s_ffat_mounted) {
        display_28b_restart_rgb();
    }
            xSemaphoreGive(g_dpm_fs_mux);
        }
    }
}

extern "C" bool dpm_storage_save_screenshot(char *out_path, size_t out_path_sz)
{
    fs::FS *pri = dpm_storage_get_primary_fs();
    if (pri == NULL) {
        dpm_log_printf("[SCREENSHOT ERR] No filesystem mounted\n");
        return false;
    }

    FicScreenshotCfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.primary_fs = pri;
    cfg.primary_name = s_sd_mounted ? "SD_MMC" : "FFat";
    cfg.fallback_fs = dpm_storage_get_fallback_fs();
    cfg.fallback_name = "FFat";
    cfg.fs_mux = g_dpm_fs_mux;
    cfg.dir_path = DPM_SHOTS_DIR;
    cfg.width = DPM_LCD_H_RES;
    cfg.height = DPM_LCD_V_RES;
    cfg.timestamp_cb = dpm_sensors_format_filename_timestamp;
    cfg.free_kb_cb = query_fs_free_kb;
    cfg.log_cb = dpm_log_printf;
    cfg.capture_cb = display_28b_capture_framebuffer;
    cfg.rgb565_little_endian = true;

    bool ok = fic_screenshot_save_bmp(&cfg, out_path, out_path_sz);
    if (ok) {
        fic_device_life_note_shot();
    }
    if (ok && (!s_sd_mounted || strncmp(out_path, "/ffat", 5) == 0)) {
        s_ffat_space_dirty = true;
        display_28b_restart_rgb();
    }
    return ok;
}
