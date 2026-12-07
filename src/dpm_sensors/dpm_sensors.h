#ifndef DPM_SENSORS_H
#define DPM_SENSORS_H

#include <stdbool.h>
#include <stdint.h>
#include "../dpm_api.h"

#ifdef __cplusplus
extern "C" {
#endif

// Initializes onboard PCF85063 RTC (checking OS coin-cell flag), QMI8658C IMU, and GPIO 4 ADC
void dpm_sensors_init(void);

bool dpm_sensors_rtc_is_online(void);
bool dpm_sensors_rtc_is_valid(void);
void dpm_sensors_rtc_mark_valid(bool valid);
void dpm_sensors_rtc_get_local(FicRtcTime_t *out);
void dpm_sensors_rtc_set_local(uint16_t year, uint8_t month, uint8_t day,
                               uint8_t hour, uint8_t minute, uint8_t second);
void dpm_sensors_format_iso_timestamp(char *buf, size_t max_len);
void dpm_sensors_format_filename_timestamp(char *buf, size_t max_len);

bool dpm_sensors_imu_is_online(void);
void dpm_sensors_imu_read(DpmImuData_t *out);
void dpm_sensors_imu_set_tare(float pitch_deg, float roll_deg);

void dpm_sensors_battery_sample(float cal_factor, uint16_t capacity_mah,
                                uint8_t brightness_pct, bool wifi_active,
                                DpmBatteryData_t *out);

// Scans I2C0 0x08..0x77 once at boot and logs detected addresses
void dpm_sensors_log_i2c0_scan(void);

// Atomic-locked runtime probe of known onboard + pluggable I2C0 addresses
void dpm_sensors_log_known_i2c0_probe(void);

#ifdef __cplusplus
}
#endif

#endif // DPM_SENSORS_H
