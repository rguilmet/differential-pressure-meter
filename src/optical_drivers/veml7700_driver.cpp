#include "veml7700_driver.h"
#include "../../user_config.h"
#include "../dpm_api.h"

#include <Arduino.h>
#include <bus/fic_i2c_bsp.h>

// Vishay VEML7700 command registers (16-bit little-endian)
#define VEML_REG_ALS_CONF   0x00U
#define VEML_REG_PSM        0x03U
#define VEML_REG_ALS_DATA   0x04U
#define VEML_REG_WHITE_DATA 0x05U

// Register code tables ordered monotonically from lowest to highest sensitivity
static const uint8_t  kGainCodes[4] = { 0x02U, 0x03U, 0x00U, 0x01U }; // 1/8, 1/4, 1, 2
static const float    kGainVals[4]  = { 0.125f, 0.25f, 1.0f, 2.0f };
static const uint8_t  kItCodes[6]   = { 0x0CU, 0x08U, 0x00U, 0x01U, 0x02U, 0x03U };
static const uint16_t kItMs[6]      = { 25U, 50U, 100U, 200U, 400U, 800U };

static i2c_master_dev_handle_t s_veml_dev      = NULL;
static bool                    s_hooks_reg     = false;
static bool                    s_online        = false;
static bool                    s_need_reconf   = false;
static uint8_t                 s_gain_idx      = 0U;   // Start at 1/8x, 100 ms per AN84323
static uint8_t                 s_it_idx        = 2U;
static uint32_t                s_ready_at_ms   = 0U;
static uint8_t                 s_consec_err    = 0U;

static void veml_on_bus_detach(i2c_master_bus_handle_t bus_handle, void *ctx)
{
    (void)bus_handle;
    (void)ctx;
    if (s_veml_dev != NULL) {
        i2c_master_bus_rm_device(s_veml_dev);
        s_veml_dev = NULL;
    }
}

static void veml_on_bus_reattach(i2c_master_bus_handle_t bus_handle, void *ctx)
{
    (void)bus_handle;
    (void)ctx;
    if (s_veml_dev == NULL) {
        if (fic_i2c_add_i2c0_device(DPM_ADDR_VEML7700, DPM_I2C0_SPEED_HZ, &s_veml_dev)) {
            if (s_online) {
                s_need_reconf = true;
            }
        }
    }
}

static bool veml_write_u16(uint8_t reg, uint16_t val)
{
    uint8_t tx[3] = { reg, (uint8_t)(val & 0xFFU), (uint8_t)(val >> 8) };
    esp_err_t err = ESP_FAIL;
    if (fic_i2c_lock(50)) {
        if (s_veml_dev != NULL) {
            err = i2c_master_transmit(s_veml_dev, tx, 3U, pdMS_TO_TICKS(25));
        }
        fic_i2c_unlock();
    }
    return err == ESP_OK;
}

static bool veml_read_u16(uint8_t reg, uint16_t *out)
{
    uint8_t rx[2] = {0};
    esp_err_t err = ESP_FAIL;
    if (fic_i2c_lock(50)) {
        if (s_veml_dev != NULL) {
            err = i2c_master_transmit_receive(s_veml_dev, &reg, 1U, rx, 2U, pdMS_TO_TICKS(25));
        }
        fic_i2c_unlock();
    }
    if (err != ESP_OK) return false;
    *out = (uint16_t)(((uint16_t)rx[1] << 8) | rx[0]);
    return true;
}

static bool veml_apply_config(uint32_t now_ms, uint16_t prev_it_ms)
{
    // ALS_CONF bit fields: [12:11]=GAIN, [9:6]=IT, [5:4]=PERS(0), [1]=INT_EN(0), [0]=SD(0)
    const uint16_t conf = (uint16_t)(((uint16_t)kGainCodes[s_gain_idx] << 11) |
                                     ((uint16_t)kItCodes[s_it_idx] << 6));
    if (!veml_write_u16(VEML_REG_ALS_CONF, conf)) {
        return false;
    }
    // Wait old cycle + new integration cycle + small margin so data is settled without blocking
    uint32_t settle_ms = (uint32_t)prev_it_ms + (uint32_t)kItMs[s_it_idx] + 20U;
    if (settle_ms < 80U) settle_ms = 80U;
    s_ready_at_ms = now_ms + settle_ms;
    return true;
}

extern "C" float veml7700_compute_lux(uint16_t als_raw, float gain_val, uint16_t it_ms, bool apply_correction)
{
    if (gain_val <= 0.0f || it_ms == 0U) return 0.0f;
    // Vishay AN84323: max resolution = 0.0036 lux/count at gain=2x, IT=800ms
    const double res = 0.0036 * (800.0 / (double)it_ms) * (2.0 / (double)gain_val);
    double lux = res * (double)als_raw;
    if (apply_correction && lux > 100.0) {
        lux = (((6.0135e-13 * lux - 9.3924e-9) * lux + 8.1488e-5) * lux + 1.0023) * lux;
    }
    return (lux < 0.0) ? 0.0f : (float)lux;
}

extern "C" bool veml7700_init(void)
{
    s_online = false;
    s_need_reconf = false;
    s_consec_err = 0U;

    if (!fic_i2c_probe_optional_addr(DPM_ADDR_VEML7700)) {
        dpm_log_printf("[VEML7700] Not detected at 0x%02X\n", (unsigned)DPM_ADDR_VEML7700);
        return false;
    }
    if (!s_hooks_reg) {
        fic_i2c_register_bus_hooks(veml_on_bus_detach, veml_on_bus_reattach, (void *)&s_veml_dev);
        s_hooks_reg = true;
    }
    if (s_veml_dev == NULL) {
        if (!fic_i2c_add_i2c0_device(DPM_ADDR_VEML7700, DPM_I2C0_SPEED_HZ, &s_veml_dev)) {
            return false;
        }
    }

    // Power-save disabled, start at 1/8x & 100 ms
    s_gain_idx = 0U;
    s_it_idx = 2U;
    if (!veml_write_u16(VEML_REG_PSM, 0x0000U)) {
        return false;
    }
    if (!veml_apply_config(millis(), 100U)) {
        return false;
    }
    s_online = true;
    dpm_log_printf("[VEML7700] ONLINE at 0x%02X (async auto-gain/IT)\n", (unsigned)DPM_ADDR_VEML7700);
    return true;
}

extern "C" bool veml7700_rescan(void)
{
    return veml7700_init();
}

extern "C" bool veml7700_poll(uint32_t now_ms, Veml7700Sample_t *out)
{
    if (!s_online || out == NULL || s_veml_dev == NULL) {
        return false;
    }
    if (s_need_reconf) {
        s_need_reconf = false;
        if (!veml_write_u16(VEML_REG_PSM, 0x0000U) || !veml_apply_config(now_ms, kItMs[s_it_idx])) {
            s_consec_err++;
            if (s_consec_err >= DPM_SENSOR_RESCAN_ERR_LIMIT) s_online = false;
            return false;
        }
        return false;
    }

    if ((int32_t)(now_ms - s_ready_at_ms) < 0) {
        return false;
    }

    uint16_t als_raw = 0;
    uint16_t white_raw = 0;
    if (!veml_read_u16(VEML_REG_ALS_DATA, &als_raw) ||
        !veml_read_u16(VEML_REG_WHITE_DATA, &white_raw)) {
        s_consec_err++;
        if (s_consec_err >= DPM_SENSOR_RESCAN_ERR_LIMIT) {
            s_online = false;
            dpm_log_printf("[VEML7700 WARN] Disconnected (%u errors)\n", (unsigned)s_consec_err);
        }
        s_ready_at_ms = now_ms + 100U;
        return false;
    }
    s_consec_err = 0U;

    const uint8_t  cur_g  = s_gain_idx;
    const uint8_t  cur_it = s_it_idx;
    const uint16_t it_ms  = kItMs[cur_it];
    const float    g_val  = kGainVals[cur_g];
    const bool     use_corr = (cur_g <= 1U);  // AN84323: apply polynomial on low-gain high-lux range
    const bool     sat      = (als_raw >= 65500U) && (cur_g == 0U) && (cur_it == 0U);

    // Non-blocking step adjustment for the NEXT exposure (hysteresis: <=120 up, >12000 down)
    bool range_changed = false;
    if (als_raw <= 120U && !(s_gain_idx == 3U && s_it_idx == 5U)) {
        if (s_gain_idx < 3U) {
            s_gain_idx++;
            range_changed = true;
        } else if (s_it_idx < 5U) {
            s_it_idx++;
            range_changed = true;
        }
    } else if (als_raw > 12000U && !(s_gain_idx == 0U && s_it_idx == 0U)) {
        if (s_gain_idx > 0U) {
            s_gain_idx--;
            range_changed = true;
        } else if (s_it_idx > 0U) {
            s_it_idx--;
            range_changed = true;
        }
    }

    if (range_changed) {
        veml_apply_config(now_ms, it_ms);
        // Only suppress emitting sample when hard-clipped during range-down
        if (als_raw >= 60000U) {
            return false;
        }
    } else {
        s_ready_at_ms = now_ms + (uint32_t)it_ms + 25U;
    }

    const float lux_lin = veml7700_compute_lux(als_raw, g_val, it_ms, false);
    const float lux_cor = veml7700_compute_lux(als_raw, g_val, it_ms, use_corr);
    out->lux = lux_cor;
    out->lux_linear = lux_lin;
    out->fc = lux_cor / DPM_LUX_PER_FC;
    out->als_raw = als_raw;
    out->white_raw = white_raw;
    out->gain_idx = cur_g;
    out->gain_val = g_val;
    out->it_idx = cur_it;
    out->it_ms = it_ms;
    out->saturated = sat;
    return true;
}

extern "C" bool veml7700_is_online(void)
{
    return s_online;
}
