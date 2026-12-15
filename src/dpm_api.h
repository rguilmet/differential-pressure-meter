#ifndef DPM_API_H
#define DPM_API_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <rtc/fic_pcf85063.h>
#include <sensors/fic_qmi8658.h>

#ifdef __cplusplus
extern "C" {
#endif

// =========================================================================
// Enumerations
// =========================================================================
typedef enum {
    DPM_UNIT_PA = 0,
    DPM_UNIT_INH2O = 1,
    DPM_UNIT_MMH2O = 2,
    DPM_UNIT_HPA = 3,
    DPM_UNIT_MBAR = 4,
    DPM_UNIT_PSI = 5,
    DPM_UNIT_MMHG = 6,
    DPM_UNIT_COUNT = 7
} DpmPressureUnit_t;

typedef enum {
    DPM_PRESET_STOVE_DRAFT = 0,
    DPM_PRESET_HOUSE_ENV = 1,
    DPM_PRESET_RADON_FAN = 2,
    DPM_PRESET_FLOW_PITOT = 3,
    DPM_PRESET_GENERAL = 4,
    DPM_PRESET_COUNT = 5
} DpmPreset_t;

typedef enum {
    DPM_SDP_DIFF_PRESS_AVG = 0,   // 0x3615 (Differential pressure, T-comp, avg)
    DPM_SDP_DIFF_PRESS_INST = 1,  // 0x361E (Differential pressure, T-comp, unavg)
    DPM_SDP_MASS_FLOW_AVG = 2     // 0x3603 (Mass flow, T-comp, avg)
} DpmSdpMode_t;

typedef enum {
    DPM_LOG_MODE_PRESSURE = 0,
    DPM_LOG_MODE_LIGHT = 1,
    DPM_LOG_MODE_COMBINED = 2,
    DPM_LOG_MODE_COUNT = 3
} DpmLogMode_t;

typedef enum {
    DPM_BEEP_NONE = 0,
    DPM_BEEP_CLICK,
    DPM_BEEP_ZERO_OK,
    DPM_BEEP_ALARM,
    DPM_BEEP_SNAPSHOT,
    DPM_BEEP_SHOT_OK,
    DPM_BEEP_SHOT_ERR,
    DPM_BEEP_BOOT_OK
} DpmBeepPattern_t;

// 10-step bidirectional pressure range ladder (Pa)
#define DPM_NUM_RANGES 10U
#define DPM_NUM_TAGS_PER_PRESET 6U

// =========================================================================
// Persistent Settings (settings.json schema v1)
// =========================================================================
typedef struct {
    uint16_t schema_version;
    uint8_t  preset;               // DpmPreset_t
    uint8_t  pressure_unit;        // DpmPressureUnit_t (primary)
    uint8_t  secondary_unit;       // DpmPressureUnit_t (secondary readout)
    bool     temp_unit_f;          // true = deg F, false = deg C
    uint8_t  range_index;          // 0..DPM_NUM_RANGES-1
    bool     auto_range;
    float    ema_tau_s;            // 0.05..10.0 s
    uint8_t  sample_rate_hz;       // 10, 20, 50
    uint8_t  sdp_mode;             // DpmSdpMode_t
    float    zero_offset_pa;
    bool     persist_zero;
    bool     alarm_enabled;
    float    alarm_low_pa;
    float    alarm_high_pa;
    float    pitot_k_factor;       // 0.50..1.50
    float    duct_area_cm2;        // e.g. 6-in round = 182.4 cm^2
    bool     flow_metric;          // false = FPM/CFM, true = m/s & m^3/h
    float    tilt_tare_pitch_deg;
    float    tilt_tare_roll_deg;
    uint8_t  brightness;           // 10..100 %
    uint16_t dim_timeout_s;        // 0 = never dim, else 30..600 s
    bool     buzzer_click;
    bool     buzzer_alarm;
    float    bat_cal_factor;       // default 0.992857
    uint16_t bat_capacity_mah;     // default 3000
    int16_t  utc_offset_min;       // Canonical minutesOffsetToUTC, e.g. -300 = EST
    char     timezone_label[16];   // Canonical timezone_label, e.g. "EST" / "EDT"
    bool     dst_enabled;          // +60 min when true
    uint8_t  log_mode;             // DpmLogMode_t
    uint8_t  log_rate_hz;          // 1, 2, 5, 10, 20, 50
    bool     auto_log_boot;
    bool     serial_log_enabled;
    uint8_t  active_tag_idx;       // 0..5
    bool     as7341_led_enabled;
    bool     remote_cmd_enabled;   // Gate Wi-Fi HTTP /api/cmd remote control
    char     remote_cmd_token[32]; // Optional X-FIC-Token secret
    char     wifi_ssid[64];
    char     wifi_password[64];
    char     ap_ssid[32];
    char     ap_password[64];
} DpmSettings_t;

// =========================================================================
// Live Sensor & Instrument Snapshot Structures
// =========================================================================
typedef struct {
    bool     online;
    bool     valid;
    bool     clipped;
    uint32_t product_num;
    char     serial_hex[20];
    int16_t  scale_factor;         // LSB/Pa (60 for SDP810-500Pa, 240 for 125Pa)
    float    raw_pa;
    float    tared_pa;
    float    ema_pa;
    float    min_pa;
    float    max_pa;
    float    mean_pa;
    float    stddev_pa;
    float    rms_pa;
    float    peak_to_peak_pa;
    float    temp_c;
    float    vel_mps;
    float    flow_cfm;
    float    flow_m3h;
    uint32_t sample_count;
    uint32_t clip_count;
    uint32_t session_start_ms;
    uint32_t read_errors;
    uint32_t last_update_ms;
    int8_t   alarm_state;          // -1 = below low, 0 = normal, +1 = above high
} DpmPressureData_t;

typedef struct {
    bool     online;
    bool     valid;
    bool     saturated;
    bool     rel_active;
    float    lux;
    float    lux_linear;
    float    fc;
    float    rel_ref_lux;
    float    min_lux;
    float    max_lux;
    float    avg_lux;
    uint16_t als_raw;
    uint16_t white_raw;
    uint8_t  gain_idx;             // 0:1/8, 1:1/4, 2:1, 3:2
    float    gain_val;
    uint8_t  it_idx;               // 0:25, 1:50, 2:100, 3:200, 4:400, 5:800
    uint16_t it_ms;
    uint32_t sample_count;
    uint32_t last_update_ms;
} DpmVemlData_t;

typedef struct {
    bool     online;
    bool     valid;
    bool     saturated;
    bool     led_on;
    uint16_t ch[8];                // F1(415),F2(445),F3(480),F4(515),F5(555),F6(590),F7(630),F8(680)
    uint16_t clear_ch;
    uint16_t nir_ch;
    uint8_t  gain_code;            // 0..10 (0.5x .. 512x)
    float    gain_x;
    uint8_t  atime;
    uint16_t astep;
    float    cct_est_k;            // Approximate uncalibrated CCT (K), 0 if invalid
    uint16_t flicker_hz;           // 0, 100, or 120
    uint32_t sample_count;
    uint32_t last_update_ms;
} DpmAs7341Data_t;

typedef struct {
    bool             online;
    float            acc_g[3];
    float            gyro_dps[3];
    float            temp_c;
    float            pitch_deg;
    float            roll_deg;
    float            bubble_x_deg;
    float            bubble_y_deg;
    FicDisplayPose_t pose;
} DpmImuData_t;

typedef struct {
    float   voltage_v;
    uint8_t pct;
    float   est_hours;
    bool    low_warn;
    bool    crit_warn;
    bool    usb_likely;
} DpmBatteryData_t;

typedef struct {
    uint32_t t_ms;
    float    dp_pa;
    float    ema_pa;
    float    min_pa;
    float    max_pa;
} DpmChartPoint_t;

typedef struct {
    DpmPressureData_t pressure;
    DpmVemlData_t     veml;
    DpmAs7341Data_t   as7341;
    DpmImuData_t      imu;
    DpmBatteryData_t  battery;
    bool              tca9554_online;
    bool              gt911_online;
    bool              rtc_online;
    bool              rtc_time_valid;   // false if PCF85063 OS flag was set or year < 2025
    FicRtcTime_t      rtc_local;
    bool              sd_mounted;
    bool              ffat_mounted;
    uint64_t          sd_free_mb;
    uint64_t          sd_total_mb;
    uint64_t          ffat_free_kb;
    bool              log_active;
    uint8_t           log_mode;
    uint32_t          log_samples;
    uint32_t          log_bytes;
    uint32_t          log_drops;
    uint32_t          snapshot_count;
    char              log_filename[80];
    bool              serial_log_active;
    uint32_t          serial_log_bytes;
    bool              wifi_active;
    bool              wifi_softap;
    bool              wifi_starting;
    bool              wifi_busy;
    bool              remote_cmd_armed;
    uint32_t          remote_cmd_rx_ms;
    char              wifi_ip[24];
    char              wifi_status[48];
    bool              hold_active;
    bool              light_hold_active;
    uint8_t           active_range_idx;
    float             active_range_pa;
    uint32_t          i2c0_errors;
    uint32_t          dram_free_bytes;
    uint32_t          dram_largest_bytes;
    uint32_t          psram_free_bytes;
    uint32_t          uptime_ms;
} DpmSnapshot_t;

typedef struct {
    const char *name;
    const char *short_name;
    uint8_t     default_unit;
    uint8_t     secondary_unit;
    uint8_t     default_range_idx;
    bool        default_auto_range;
    float       target_low_pa;
    float       target_high_pa;
    bool        has_target_zone;
    float       alarm_low_pa;
    float       alarm_high_pa;
    float       ema_tau_s;
    const char *tags[DPM_NUM_TAGS_PER_PRESET];
} DpmPresetSpec_t;

// =========================================================================
// Cross-Module Logging & Runtime Control API
// =========================================================================
extern DpmSettings_t g_dpm_settings;

int  dpm_log_printf(const char *fmt, ...);
void dpm_get_snapshot(DpmSnapshot_t *out);
size_t dpm_get_pressure_history(DpmChartPoint_t *out, size_t max_points, uint32_t window_sec);
size_t dpm_get_lux_history(float *out, size_t max_points);

// Settings thread-safety & deferred persistence (always saved on loop())
bool dpm_settings_lock(uint32_t timeout_ms);
void dpm_settings_unlock(void);
void dpm_mark_settings_dirty(void);

// Non-blocking UI-to-backend command requests
void dpm_request_zero_tare(void);
void dpm_request_clear_tare(void);
void dpm_request_stats_reset(void);
void dpm_request_light_stats_reset(void);
void dpm_request_light_rel_toggle(void);
void dpm_request_toggle_hold(void);
void dpm_request_toggle_light_hold(void);
void dpm_request_step_range(int delta);
void dpm_request_toggle_auto_range(void);
void dpm_request_apply_preset(uint8_t preset_idx);
void dpm_request_sdp_mode_change(uint8_t sdp_mode);
void dpm_request_as7341_led(bool enable);
void dpm_request_tilt_tare(void);
void dpm_request_tilt_tare_clear(void);
void dpm_request_toggle_log(void);
void dpm_request_snapshot_point(void);
void dpm_request_toggle_serial_log(void);
void dpm_request_i2c_rescan(void);
void dpm_request_screenshot(void);
void dpm_request_wifi_toggle(void);
void dpm_request_set_rtc_local(uint16_t year, uint8_t month, uint8_t day,
                               uint8_t hour, uint8_t minute, uint8_t second);
void dpm_set_backlight_pwm(uint8_t brightness_pct);
void dpm_beep(DpmBeepPattern_t pattern);
bool dpm_is_hold_active(void);
bool dpm_is_screen_dimmed(void);

// Toast feedback banner on LVGL top layer (thread-safe flag polled by UI task)
void dpm_post_toast(const char *msg, uint32_t duration_ms);

#ifdef __cplusplus
}
#endif

#endif // DPM_API_H
