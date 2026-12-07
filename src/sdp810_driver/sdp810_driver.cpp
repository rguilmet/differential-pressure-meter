#include "sdp810_driver.h"
#include "../../user_config.h"

#include <stdio.h>
#include <string.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <bus/fic_i2c_bsp.h>

// Sensirion SDP8xx I2C commands (datasheet section 5.3)
#define SDP_CMD_START_MF_AVG      0x3603U  // Mass flow T-comp, average till read
#define SDP_CMD_START_DP_AVG      0x3615U  // Diff pressure T-comp, average till read
#define SDP_CMD_START_DP_INST     0x361EU  // Diff pressure T-comp, unaveraged
#define SDP_CMD_STOP_CONT         0x3FF9U  // Stop continuous measurement
#define SDP_CMD_READ_ID_PREP      0x367CU  // Prepare product ID readout
#define SDP_CMD_READ_ID_EXEC      0xE102U  // Trigger 18-byte product ID readout

static i2c_master_dev_handle_t s_sdp_dev        = NULL;
static bool                    s_hooks_reg      = false;
static bool                    s_online         = false;
static bool                    s_need_restart   = false;
static DpmSdpMode_t            s_mode           = DPM_SDP_DIFF_PRESS_AVG;
static uint32_t                s_product_num    = 0;
static char                    s_serial_hex[20] = "N/A";
static int16_t                 s_last_scale     = 60;  // Default SDP810-500Pa
static uint8_t                 s_consec_err     = 0;
static uint32_t                s_total_err      = 0;

static uint16_t mode_to_cmd(DpmSdpMode_t mode)
{
    switch (mode) {
        case DPM_SDP_DIFF_PRESS_INST: return SDP_CMD_START_DP_INST;
        case DPM_SDP_MASS_FLOW_AVG:   return SDP_CMD_START_MF_AVG;
        case DPM_SDP_DIFF_PRESS_AVG:
        default:                      return SDP_CMD_START_DP_AVG;
    }
}

extern "C" uint8_t sdp810_crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0xFFU;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (uint8_t b = 0; b < 8U; b++) {
            crc = (crc & 0x80U) ? (uint8_t)((crc << 1) ^ 0x31U) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

static bool sdp_send_cmd(uint16_t cmd)
{
    uint8_t tx[2] = { (uint8_t)(cmd >> 8), (uint8_t)(cmd & 0xFFU) };
    return fic_i2c_write_buff_ptr_port(0U, &s_sdp_dev, -1, tx, 2U) == 0U;
}

static void sdp_on_bus_detach(i2c_master_bus_handle_t bus_handle, void *ctx)
{
    (void)bus_handle;
    (void)ctx;
    if (s_sdp_dev != NULL) {
        i2c_master_bus_rm_device(s_sdp_dev);
        s_sdp_dev = NULL;
    }
}

static void sdp_on_bus_reattach(i2c_master_bus_handle_t bus_handle, void *ctx)
{
    (void)bus_handle;
    (void)ctx;
    if (s_sdp_dev == NULL) {
        if (fic_i2c_add_i2c0_device(DPM_ADDR_SDP810, DPM_I2C0_SPEED_HZ, &s_sdp_dev)) {
            if (s_online) {
                s_need_restart = true;
            }
        }
    }
}

static bool sdp_ensure_handle(void)
{
    if (!s_hooks_reg) {
        fic_i2c_register_bus_hooks(sdp_on_bus_detach, sdp_on_bus_reattach, (void *)&s_sdp_dev);
        s_hooks_reg = true;
    }
    if (s_sdp_dev == NULL) {
        return fic_i2c_add_i2c0_device(DPM_ADDR_SDP810, DPM_I2C0_SPEED_HZ, &s_sdp_dev);
    }
    return true;
}

static bool sdp_read_product_id(void)
{
    if (!sdp_send_cmd(SDP_CMD_READ_ID_PREP)) return false;
    if (!sdp_send_cmd(SDP_CMD_READ_ID_EXEC)) return false;
    vTaskDelay(pdMS_TO_TICKS(2));

    uint8_t rx[18] = {0};
    if (fic_i2c_read_buff_ptr_port(0U, &s_sdp_dev, -1, rx, 18U) != 0U) {
        return false;
    }
    for (int w = 0; w < 6; w++) {
        if (sdp810_crc8(&rx[w * 3], 2U) != rx[w * 3 + 2]) {
            return false;
        }
    }
    s_product_num = ((uint32_t)rx[0] << 24) | ((uint32_t)rx[1] << 16) |
                    ((uint32_t)rx[3] << 8)  | (uint32_t)rx[4];
    snprintf(s_serial_hex, sizeof(s_serial_hex), "%02X%02X%02X%02X%02X%02X%02X%02X",
             rx[6], rx[7], rx[9], rx[10], rx[12], rx[13], rx[15], rx[16]);
    return true;
}

extern "C" bool sdp810_init(DpmSdpMode_t mode)
{
    s_mode = mode;
    s_online = false;
    s_need_restart = false;
    s_consec_err = 0;

    if (!fic_i2c_probe_optional_addr(DPM_ADDR_SDP810)) {
        dpm_log_printf("[SDP810] Not detected at 0x%02X (continuing without pressure sensor)\n",
                       (unsigned)DPM_ADDR_SDP810);
        return false;
    }
    if (!sdp_ensure_handle()) {
        dpm_log_printf("[SDP810 ERR] Failed to attach I2C0 handle\n");
        return false;
    }

    // Stop any prior continuous session (ignore NACK if already idle)
    uint8_t stop_tx[2] = { (uint8_t)(SDP_CMD_STOP_CONT >> 8), (uint8_t)(SDP_CMD_STOP_CONT & 0xFFU) };
    if (fic_i2c_lock(100)) {
        if (s_sdp_dev != NULL) {
            i2c_master_transmit(s_sdp_dev, stop_tx, 2U, pdMS_TO_TICKS(25));
        }
        fic_i2c_unlock();
    }
    vTaskDelay(pdMS_TO_TICKS(5));

    if (!sdp_read_product_id()) {
        dpm_log_printf("[SDP810 WARN] Product ID CRC/read failed; attempting continuous start\n");
        s_product_num = 0;
        snprintf(s_serial_hex, sizeof(s_serial_hex), "UNKNOWN");
    }

    if (!sdp_send_cmd(mode_to_cmd(s_mode))) {
        dpm_log_printf("[SDP810 ERR] Failed to start continuous mode 0x%04X\n",
                       (unsigned)mode_to_cmd(s_mode));
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(12));  // Datasheet: first sample ready after ~8 ms

    s_online = true;
    dpm_log_printf("[SDP810] ONLINE at 0x%02X (PN=0x%08lX SN=%s mode=0x%04X)\n",
                   (unsigned)DPM_ADDR_SDP810,
                   (unsigned long)s_product_num,
                   s_serial_hex,
                   (unsigned)mode_to_cmd(s_mode));
    return true;
}

extern "C" void sdp810_stop(void)
{
    if (s_sdp_dev == NULL || !s_online) {
        return;
    }
    uint8_t stop_tx[2] = { (uint8_t)(SDP_CMD_STOP_CONT >> 8), (uint8_t)(SDP_CMD_STOP_CONT & 0xFFU) };
    if (fic_i2c_lock(100)) {
        if (s_sdp_dev != NULL) {
            i2c_master_transmit(s_sdp_dev, stop_tx, 2U, pdMS_TO_TICKS(25));
        }
        fic_i2c_unlock();
    }
    s_online = false;
    vTaskDelay(pdMS_TO_TICKS(5));
}

extern "C" bool sdp810_rescan(DpmSdpMode_t mode)
{
    return sdp810_init(mode);
}

extern "C" bool sdp810_set_mode(DpmSdpMode_t mode)
{
    s_mode = mode;
    if (!s_online) {
        return false;
    }
    sdp_send_cmd(SDP_CMD_STOP_CONT);
    vTaskDelay(pdMS_TO_TICKS(5));
    if (!sdp_send_cmd(mode_to_cmd(s_mode))) {
        s_online = false;
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(12));
    dpm_log_printf("[SDP810] Mode switched to 0x%04X\n", (unsigned)mode_to_cmd(s_mode));
    return true;
}

extern "C" bool sdp810_read(Sdp810Sample_t *out)
{
    if (!s_online || out == NULL || s_sdp_dev == NULL) {
        return false;
    }

    if (s_need_restart) {
        s_need_restart = false;
        if (!sdp_send_cmd(mode_to_cmd(s_mode))) {
            s_total_err++;
            s_consec_err++;
            if (s_consec_err >= DPM_SENSOR_RESCAN_ERR_LIMIT) {
                s_online = false;
                dpm_log_printf("[SDP810 WARN] Marked OFFLINE after bus reinit restart failure\n");
            }
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    // Use direct i2c_master_receive under lock so unplugging probe marks OFFLINE cleanly
    // instead of hammering Tier-2 I2C0 recovery affecting onboard display touch/RTC/IMU.
    uint8_t rx[9] = {0};
    esp_err_t err = ESP_FAIL;
    if (fic_i2c_lock(50)) {
        if (s_sdp_dev != NULL) {
            err = i2c_master_receive(s_sdp_dev, rx, 9U, pdMS_TO_TICKS(25));
        }
        fic_i2c_unlock();
    }

    if (err != ESP_OK) {
        s_total_err++;
        s_consec_err++;
        if (s_consec_err >= DPM_SENSOR_RESCAN_ERR_LIMIT) {
            s_online = false;
            dpm_log_printf("[SDP810 WARN] Disconnected / %u consecutive read errors (last=0x%x)\n",
                           (unsigned)s_consec_err, (unsigned)err);
        }
        return false;
    }

    if (sdp810_crc8(&rx[0], 2U) != rx[2] ||
        sdp810_crc8(&rx[3], 2U) != rx[5] ||
        sdp810_crc8(&rx[6], 2U) != rx[8]) {
        s_total_err++;
        s_consec_err++;
        return false;
    }

    int16_t raw_dp = (int16_t)(((uint16_t)rx[0] << 8) | rx[1]);
    int16_t raw_t  = (int16_t)(((uint16_t)rx[3] << 8) | rx[4]);
    int16_t scale  = (int16_t)(((uint16_t)rx[6] << 8) | rx[7]);
    if (scale <= 0) {
        scale = s_last_scale;
    } else {
        s_last_scale = scale;
    }

    s_consec_err = 0;
    out->raw_pressure = raw_dp;
    out->raw_temperature = raw_t;
    out->scale_factor = scale;
    out->pressure_pa = (float)raw_dp / (float)scale;
    out->temperature_c = (float)raw_t / 200.0f;
    return true;
}

extern "C" bool sdp810_is_online(void)
{
    return s_online;
}

extern "C" uint32_t sdp810_get_product_number(void)
{
    return s_product_num;
}

extern "C" void sdp810_get_serial_hex(char *buf, size_t buf_sz)
{
    if (buf != NULL && buf_sz > 0U) {
        snprintf(buf, buf_sz, "%s", s_serial_hex);
    }
}

extern "C" uint32_t sdp810_get_error_count(void)
{
    return s_total_err;
}
