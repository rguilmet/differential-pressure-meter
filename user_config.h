#ifndef DPM_USER_CONFIG_H
#define DPM_USER_CONFIG_H

#include <stdint.h>
#include <Field_Instrument_Core.h>
#include <boards/waveshare_s3_28b.h>

// =========================================================================
// Firmware Identification (SemVer - increment on every iteration)
// =========================================================================
#define DPM_FIRMWARE_VERSION         "v0.2.1"
#define DPM_FW_SEMVER                "0.2.1"
#define DPM_APP_ID                   "DPM"
#define DPM_APP_NAME                 "Differential Pressure Meter"
#define DPM_APP_SHORT_NAME           "DPM-28B"
#define DPM_SETTINGS_SCHEMA_VERSION  1U

// =========================================================================
// Display Orientation & RGB Panel Configuration
// Portrait 480x640: USB port DOWN (-Y), external sensor plug BOTTOM (-Y).
// Set DPM_DISPLAY_ROTATE_180 to 1 if physical panel scans upside-down.
// =========================================================================
#define DPM_LCD_H_RES                FIC_WS28B_LCD_H_RES
#define DPM_LCD_V_RES                FIC_WS28B_LCD_V_RES
#define DPM_DISPLAY_ROTATE_180       0
#define DPM_RGB_PCLK_HZ              FIC_WS28B_RGB_PCLK_HZ  // PLL240M/20 = 12 MHz -> 31.0 Hz with wide porches
#define DPM_RGB_BOUNCE_LINES         16U   // 480 * 16 = 7,680 px (307,200 / 7,680 = 40 even; 760 us ISR margin + phase-guard)
#define DPM_LVGL_DRAW_BUF_LINES      16U   // 480 * 16 * 2 = 15,360 B (fast internal SRAM partial buf)
#define DPM_LVGL_TICK_MS             2U
#define DPM_LVGL_TASK_STACK_BYTES    10240U

// =========================================================================
// External Pluggable I2C0 Sensor Addresses (SH1.0-4P bottom header)
// Onboard I2C0: TCA9554 (0x20), PCF85063 (0x51), GT911 (0x5D), QMI8658 (0x6B)
// =========================================================================
#define DPM_ADDR_VEML7700            0x10U
#define DPM_ADDR_SDP810              0x25U
#define DPM_ADDR_AS7341              0x39U
#define DPM_I2C0_SPEED_HZ            400000U

// =========================================================================
// Physical & Measurement Constants (Pure 7-bit ASCII)
// =========================================================================
#define DPM_PRESSURE_FS_PA           500.0f
#define DPM_PRESSURE_CLIP_PA         495.0f
#define DPM_PA_PER_INH2O             249.08891f  // Conventional inH2O at 4 deg C
#define DPM_PA_PER_MMH2O             9.80665f
#define DPM_PA_PER_HPA               100.0f
#define DPM_PA_PER_MBAR              100.0f
#define DPM_PA_PER_PSI               6894.7573f
#define DPM_PA_PER_MMHG              133.32239f
#define DPM_STD_ATM_PA               101325.0f
#define DPM_DRY_AIR_R_SPEC           287.058f    // J/(kg*K)
#define DPM_LUX_PER_FC               10.76391f

// =========================================================================
// Battery & Timing Defaults (3000 mAh LiPo, ETA6098 charger, 200K/100K div)
// =========================================================================
#define DPM_BAT_DEFAULT_CAL          0.992857f
#define DPM_BAT_DEFAULT_MAH          3000U
#define DPM_BAT_LOW_V                3.50f
#define DPM_BAT_CRIT_V               3.30f
#define DPM_BAT_USB_LIKELY_V         4.22f

#define DPM_BOOT_SHOT_HOLD_MS        1500U
#define DPM_SETTINGS_DEBOUNCE_MS     5000U
#define DPM_TOUCH_FAULT_BACKOFF_MS   250U
#define DPM_SENSOR_RESCAN_ERR_LIMIT  5U
#define DPM_AUTO_RANGE_UP_FRAC       0.90f
#define DPM_AUTO_RANGE_DN_FRAC       0.32f
#define DPM_AUTO_RANGE_HOLD_MS       1500U

// =========================================================================
// FreeRTOS Task Stacks & PSRAM Buffer Capacities
// =========================================================================
#define DPM_SENSOR_TASK_STACK_BYTES  6144U
#define DPM_UIFEED_TASK_STACK_BYTES  6144U
#define DPM_BUZZER_TASK_STACK_BYTES  2560U
#define DPM_CONSOLE_RING_BYTES       32768U
#define DPM_CSV_RING_BYTES           65536U
#define DPM_CHART_HISTORY_CAP        1800U  // 30 min at 1 Hz in Octal PSRAM
#define DPM_SPARKLINE_POINTS         60U
#define DPM_GRAPH_POINTS             120U

// =========================================================================
// Storage Paths & Portal Defaults (never hardcode real Wi-Fi credentials)
// =========================================================================
#define DPM_SETTINGS_PATH            "/settings.json"
#define DPM_SETTINGS_BAK_PATH        "/settings.json.bak"
#define DPM_SETTINGS_TMP_PATH        "/settings.json.tmp"
#define DPM_LOGS_DIR                 "/logs"
#define DPM_SHOTS_DIR                "/screenshots"
#define DPM_SNAPSHOTS_CSV_PATH       "/logs/snapshots.csv"
#define DPM_DEFAULT_AP_SSID          "DPM-28B-Portal"
#define DPM_DEFAULT_NTP_SERVER       "pool.ntp.org"
#define DPM_WEB_PORTAL_PORT          80U

#endif // DPM_USER_CONFIG_H
