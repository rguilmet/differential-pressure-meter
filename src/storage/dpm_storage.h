#ifndef DPM_STORAGE_H
#define DPM_STORAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <io/esp_io_expander.h>
#include "../dpm_api.h"

#ifdef __cplusplus
#include <FS.h>
extern "C" {
fs::FS *dpm_storage_get_primary_fs(void);
fs::FS *dpm_storage_get_fallback_fs(void);
}
#endif

#ifdef __cplusplus
extern "C" {
#endif

extern SemaphoreHandle_t g_dpm_fs_mux;

/**
 * @brief Initializes console ring logger early (before SD mount so boot logs are buffered).
 */
void dpm_storage_init_early_log(void);

/**
 * @brief Mounts 1-bit SD_MMC (CLK=2, CMD=1, D0=42, D3=EXIO4 HIGH) and FFat fallback.
 *        MUST be called AFTER display_28b_init_panel_and_touch() releases SPI2_HOST!
 */
void dpm_storage_mount(esp_io_expander_handle_t io_expander);

bool     dpm_storage_is_sd_mounted(void);
bool     dpm_storage_is_ffat_mounted(void);
void     dpm_storage_get_space(uint64_t *sd_free_mb, uint64_t *sd_total_mb, uint64_t *ffat_free_kb);
void     dpm_storage_mark_ffat_space_dirty(void);

// Serial diagnostic file logger (fic_core_log)
bool     dpm_storage_start_serial_log(void);
void     dpm_storage_stop_serial_log(void);
bool     dpm_storage_is_serial_log_active(void);
uint32_t dpm_storage_get_serial_log_bytes(void);

// Multi-mode CSV session logger (PRESSURE / LIGHT / COMBINED)
bool        dpm_storage_start_csv_log(DpmLogMode_t mode);
void        dpm_storage_stop_csv_log(void);
bool        dpm_storage_is_csv_log_active(void);
DpmLogMode_t dpm_storage_get_csv_log_mode(void);
void        dpm_storage_feed_csv_sample(const DpmSnapshot_t *snap, const char *preset_name,
                                        const char *unit_name, const char *tag);
uint32_t    dpm_storage_get_csv_samples(void);
uint32_t    dpm_storage_get_csv_bytes(void);
uint32_t    dpm_storage_get_csv_drops(void);
const char *dpm_storage_get_csv_filename(void);

// Single-point labeled snapshot append (/logs/snapshots.csv) - call ONLY from loop()!
bool     dpm_storage_append_snapshot(const DpmSnapshot_t *snap, const char *preset_name,
                                     const char *unit_name, const char *tag);
uint32_t dpm_storage_get_snapshot_count(void);

// Flush both serial & CSV ring buffers - call ONLY from Priority-1 loop()!
void dpm_storage_flush_all(void);

// Lock-free 24-bit BMP screenshot (480x640 = 921,654 B) - call ONLY from Priority-1 loop()!
bool dpm_storage_save_screenshot(char *out_path, size_t out_path_sz);

#ifdef __cplusplus
}
#endif

#endif // DPM_STORAGE_H
