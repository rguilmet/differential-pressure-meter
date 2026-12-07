#include "dpm_sensors.h"
#include "../../user_config.h"

#include <Arduino.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <esp_rom_sys.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <bus/fic_i2c_bsp.h>
#include <rtc/fic_pcf85063.h>
#include <sensors/fic_qmi8658.h>

// PCF85063A register 0x04 SECONDS bit 7 = OS (Oscillator Stop / coin-cell loss flag)
#define PCF85063_REG_SECONDS 0x04U

static bool  s_rtc_online    = false;
static bool  s_rtc_valid     = false;
static bool  s_imu_online    = false;
static float s_bat_ema_v     = 0.0f;
static bool  s_bat_ema_init  = false;

static int16_t rtc_utc_offset_provider(void)
{
    int16_t off = g_dpm_settings.utc_offset_min;
    if (g_dpm_settings.dst_enabled) {
        off = (int16_t)(off + 60);
    }
    return off;
}

// 11-point LiPo single-cell open-circuit voltage LUT (resting discharge curve)
static uint8_t lipo_voltage_to_pct(float v)
{
    static const float kV[11] = {
        3.27f, 3.61f, 3.69f, 3.73f, 3.77f, 3.80f, 3.84f, 3.87f, 3.95f, 4.02f, 4.18f
    };
    static const uint8_t kP[11] = {
        0, 5, 10, 20, 30, 40, 50, 60, 75, 88, 100
    };
    if (v <= kV[0]) return 0U;
    if (v >= kV[10]) return 100U;
    for (int i = 0; i < 10; i++) {
        if (v <= kV[i + 1]) {
            float frac = (v - kV[i]) / (kV[i + 1] - kV[i]);
            float pct = (float)kP[i] + frac * (float)(kP[i + 1] - kP[i]);
            if (pct < 0.0f) pct = 0.0f;
            if (pct > 100.0f) pct = 100.0f;
            return (uint8_t)(pct + 0.5f);
        }
    }
    return 100U;
}

extern "C" void dpm_sensors_log_i2c0_scan(void)
{
    char line[160];
    size_t pos = (size_t)snprintf(line, sizeof(line), "[I2C0 SCAN] Found:");
    int count = 0;
    for (uint8_t addr = 0x08U; addr <= 0x77U; addr++) {
        if (fic_i2c_probe_optional_addr(addr)) {
            if (pos + 8U < sizeof(line)) {
                pos += (size_t)snprintf(line + pos, sizeof(line) - pos, " 0x%02X", (unsigned)addr);
            }
            count++;
        }
        esp_rom_delay_us(150);
        if ((addr & 0x0FU) == 0x0FU) {
            vTaskDelay(1);
        }
    }
    if (count == 0) {
        dpm_log_printf("[I2C0 SCAN] No devices responded!\n");
    } else {
        dpm_log_printf("%s (%d device%s)\n", line, count, (count == 1) ? "" : "s");
    }
}

extern "C" void dpm_sensors_log_known_i2c0_probe(void)
{
    static const uint8_t kKnownAddrs[7] = {
        DPM_ADDR_VEML7700, 0x20U, DPM_ADDR_SDP810, DPM_ADDR_AS7341, 0x51U, 0x5DU, 0x6BU
    };
    if (fic_i2c0_bus == NULL) {
        dpm_log_printf("[I2C0 SCAN] Bus not initialized!\n");
        return;
    }

    char line[160];
    size_t pos = (size_t)snprintf(line, sizeof(line), "[I2C0 SCAN] Found:");
    int count = 0;

    if (fic_i2c_lock(500)) {
        for (size_t i = 0; i < (sizeof(kKnownAddrs) / sizeof(kKnownAddrs[0])); i++) {
            const uint8_t addr = kKnownAddrs[i];
            if (i2c_master_probe(fic_i2c0_bus, addr, 25) == ESP_OK) {
                if (pos + 8U < sizeof(line)) {
                    pos += (size_t)snprintf(line + pos, sizeof(line) - pos, " 0x%02X", (unsigned)addr);
                }
                count++;
            }
            esp_rom_delay_us(100);
        }
        fic_i2c_unlock();
    } else {
        dpm_log_printf("[I2C0 SCAN] Mutex busy\n");
        return;
    }

    if (count == 0) {
        dpm_log_printf("[I2C0 SCAN] No devices responded!\n");
    } else {
        dpm_log_printf("%s (%d device%s)\n", line, count, (count == 1) ? "" : "s");
    }
}

extern "C" void dpm_sensors_init(void)
{
    // Battery ADC (GPIO 4, 12-bit, 200K/100K +/-1% divider = 3.0x)
    analogReadResolution(12);
    analogSetPinAttenuation(FIC_WS28B_BAT_ADC_PIN, ADC_11db);

    // PCF85063 RTC (0x51): check raw OS flag BEFORE rtc.begin() possibly clears it
    uint8_t sec_reg = 0x80U;
    bool os_flag = false;
    if (fic_rtc_dev != NULL &&
        fic_i2c_read_buff_ptr_port(0U, &fic_rtc_dev, PCF85063_REG_SECONDS, &sec_reg, 1U) == 0U) {
        os_flag = ((sec_reg & 0x80U) != 0U);
    }

    fic_rtc_set_log_callback(dpm_log_printf);
    fic_rtc_set_utc_offset_callback(rtc_utc_offset_provider);
    s_rtc_online = fic_rtc_init();
    if (s_rtc_online) {
        FicRtcTime_t utc = fic_rtc_get_time();
        // Upper bound 2049 also catches legacy +30 yr (1970 vs 2000) RTC offset automatically
        s_rtc_valid = (!os_flag && utc.year >= 2025U && utc.year <= 2049U);
        dpm_log_printf("[RTC] UTC=%04u-%02u-%02u %02u:%02u:%02u (OS=%d, valid=%s)\n",
                       (unsigned)utc.year, (unsigned)utc.month, (unsigned)utc.day,
                       (unsigned)utc.hour, (unsigned)utc.minute, (unsigned)utc.second,
                       os_flag ? 1 : 0, s_rtc_valid ? "YES" : "NO-SET-TIME");
    } else {
        s_rtc_valid = false;
    }

    // QMI8658C 6-DOF IMU (0x6B) using FIC syncSmpl shadow-lock driver
    fic_qmi8658_set_log_callback(dpm_log_printf);
    s_imu_online = fic_i2c_probe_optional_addr(0x6BU);
    if (s_imu_online) {
        fic_qmi8658_init();
        fic_qmi8658_tare_pose(g_dpm_settings.tilt_tare_pitch_deg,
                              g_dpm_settings.tilt_tare_roll_deg);
        dpm_log_printf("[IMU] QMI8658C ONLINE at 0x6B (syncSmpl 31.25 Hz)\n");
    } else {
        dpm_log_printf("[IMU WARN] QMI8658C not found at 0x6B\n");
    }
}

extern "C" bool dpm_sensors_rtc_is_online(void) { return s_rtc_online; }
extern "C" bool dpm_sensors_rtc_is_valid(void)  { return s_rtc_online && s_rtc_valid; }
extern "C" void dpm_sensors_rtc_mark_valid(bool valid) { s_rtc_valid = valid; }

extern "C" void dpm_sensors_rtc_get_local(FicRtcTime_t *out)
{
    if (out == NULL) return;
    if (s_rtc_online) {
        fic_rtc_get_local_datetime(out);
    } else {
        memset(out, 0, sizeof(*out));
        out->year = 2026;
        out->month = 1;
        out->day = 1;
    }
}

extern "C" void dpm_sensors_rtc_set_local(uint16_t year, uint8_t month, uint8_t day,
                                          uint8_t hour, uint8_t minute, uint8_t second)
{
    if (!s_rtc_online) return;
    // Convert entered local datetime to UTC using active offset before storing in PCF85063
    struct tm tmv;
    memset(&tmv, 0, sizeof(tmv));
    tmv.tm_year = (int)year - 1900;
    tmv.tm_mon  = (int)month - 1;
    tmv.tm_mday = (int)day;
    tmv.tm_hour = (int)hour;
    tmv.tm_min  = (int)minute;
    tmv.tm_sec  = (int)second;
    time_t local_epoch = mktime(&tmv);
    int32_t offset_sec = (int32_t)rtc_utc_offset_provider() * 60;
    time_t utc_epoch = local_epoch - offset_sec;
    struct tm utc_tm;
    gmtime_r(&utc_epoch, &utc_tm);

    fic_rtc_set_from_utc((uint16_t)(utc_tm.tm_year + 1900),
                         (uint8_t)(utc_tm.tm_mon + 1),
                         (uint8_t)utc_tm.tm_mday,
                         (uint8_t)utc_tm.tm_hour,
                         (uint8_t)utc_tm.tm_min,
                         (uint8_t)utc_tm.tm_sec,
                         true);
    s_rtc_valid = true;
    dpm_log_printf("[RTC] Set local %04u-%02u-%02u %02u:%02u:%02u -> UTC %04d-%02d-%02d %02d:%02d:%02d\n",
                   (unsigned)year, (unsigned)month, (unsigned)day,
                   (unsigned)hour, (unsigned)minute, (unsigned)second,
                   utc_tm.tm_year + 1900, utc_tm.tm_mon + 1, utc_tm.tm_mday,
                   utc_tm.tm_hour, utc_tm.tm_min, utc_tm.tm_sec);
}

extern "C" void dpm_sensors_format_iso_timestamp(char *buf, size_t max_len)
{
    if (buf == NULL || max_len == 0U) return;
    if (s_rtc_online && s_rtc_valid) {
        FicRtcTime_t dt;
        fic_rtc_get_local_datetime(&dt);
        snprintf(buf, max_len, "%04u-%02u-%02uT%02u:%02u:%02u",
                 (unsigned)dt.year, (unsigned)dt.month, (unsigned)dt.day,
                 (unsigned)dt.hour, (unsigned)dt.minute, (unsigned)dt.second);
    } else {
        uint32_t s = millis() / 1000U;
        snprintf(buf, max_len, "UP+%02lu:%02lu:%02lu",
                 (unsigned long)(s / 3600U),
                 (unsigned long)((s / 60U) % 60U),
                 (unsigned long)(s % 60U));
    }
}

extern "C" void dpm_sensors_format_filename_timestamp(char *buf, size_t max_len)
{
    if (buf == NULL || max_len == 0U) return;
    if (s_rtc_online && s_rtc_valid) {
        FicRtcTime_t dt;
        fic_rtc_get_local_datetime(&dt);
        snprintf(buf, max_len, "%04u%02u%02u_%02u%02u%02u",
                 (unsigned)dt.year, (unsigned)dt.month, (unsigned)dt.day,
                 (unsigned)dt.hour, (unsigned)dt.minute, (unsigned)dt.second);
    } else {
        snprintf(buf, max_len, "up_%08lu", (unsigned long)millis());
    }
}

extern "C" bool dpm_sensors_imu_is_online(void) { return s_imu_online; }

extern "C" void dpm_sensors_imu_read(DpmImuData_t *out)
{
    if (out == NULL) return;
    out->online = s_imu_online;
    if (!s_imu_online) return;

    FicQmi8658Data_t d;
    memset(&d, 0, sizeof(d));
    fic_qmi8658_read_tilt(&d);

    out->acc_g[0] = d.acc_g[0];
    out->acc_g[1] = d.acc_g[1];
    out->acc_g[2] = d.acc_g[2];
    out->gyro_dps[0] = d.gyro_dps[0];
    out->gyro_dps[1] = d.gyro_dps[1];
    out->gyro_dps[2] = d.gyro_dps[2];
    out->temp_c = (float)d.temp_raw / 256.0f;
    out->pitch_deg = d.pitch_deg;
    out->roll_deg = d.roll_deg;
    out->bubble_x_deg = d.bubble_x_deg;
    out->bubble_y_deg = d.bubble_y_deg;
    out->pose = d.pose;
}

extern "C" void dpm_sensors_imu_set_tare(float pitch_deg, float roll_deg)
{
    fic_qmi8658_tare_pose(pitch_deg, roll_deg);
}

extern "C" void dpm_sensors_battery_sample(float cal_factor, uint16_t capacity_mah,
                                           uint8_t brightness_pct, bool wifi_active,
                                           DpmBatteryData_t *out)
{
    if (out == NULL) return;
    if (cal_factor < 0.70f || cal_factor > 1.30f) {
        cal_factor = DPM_BAT_DEFAULT_CAL;
    }

    // 9-sample insertion-sorted median rejects Wi-Fi/RGB switching spikes
    int mv[9];
    for (int i = 0; i < 9; i++) {
        mv[i] = analogReadMilliVolts(FIC_WS28B_BAT_ADC_PIN);
    }
    for (int i = 1; i < 9; i++) {
        int key = mv[i];
        int j = i - 1;
        while (j >= 0 && mv[j] > key) {
            mv[j + 1] = mv[j];
            j--;
        }
        mv[j + 1] = key;
    }

    const float v_raw = ((float)mv[4] * FIC_WS28B_BAT_DIV_RATIO / 1000.0f) / cal_factor;
    if (!s_bat_ema_init) {
        s_bat_ema_v = v_raw;
        s_bat_ema_init = true;
    } else {
        s_bat_ema_v = s_bat_ema_v * 0.85f + v_raw * 0.15f;
    }

    const uint8_t pct = lipo_voltage_to_pct(s_bat_ema_v);
    // Approximate load model for Waveshare 2.8B RGB panel:
    // ~140 mA MCU/PSRAM/sensors + up to ~160 mA backlight + ~110 mA Wi-Fi portal
    float load_ma = 140.0f + ((float)brightness_pct * 1.6f) + (wifi_active ? 110.0f : 0.0f);
    float usable_mah = (float)(capacity_mah ? capacity_mah : DPM_BAT_DEFAULT_MAH) * 0.90f;
    float est_hrs = (load_ma > 1.0f) ? (usable_mah * ((float)pct / 100.0f) / load_ma) : 0.0f;

    out->voltage_v = s_bat_ema_v;
    out->pct = pct;
    out->est_hours = est_hrs;
    out->usb_likely = (s_bat_ema_v >= DPM_BAT_USB_LIKELY_V);
    out->low_warn = (!out->usb_likely && s_bat_ema_v > 1.5f && s_bat_ema_v <= DPM_BAT_LOW_V);
    out->crit_warn = (!out->usb_likely && s_bat_ema_v > 1.5f && s_bat_ema_v <= DPM_BAT_CRIT_V);
}
