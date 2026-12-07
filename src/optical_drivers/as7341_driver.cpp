#include "as7341_driver.h"
#include "../../user_config.h"
#include "../dpm_api.h"

#include <Arduino.h>
#include <string.h>
#include <bus/fic_i2c_bsp.h>

// ams OSRAM AS7341 Register Addresses (DS000504 v3-00)
#define AS_REG_LED        0x74U  // Requires REG_BANK = 1 in CFG0 (0xA9)
#define AS_REG_ENABLE     0x80U  // bit6=FDEN, bit4=SMUXEN, bit1=SP_EN, bit0=PON
#define AS_REG_ATIME      0x81U
#define AS_REG_ID         0x92U  // bits [7:2] = 0x09 (raw 0x24)
#define AS_REG_ASTATUS    0x94U  // Reading 0x94..0xA0 latches all 6 ADC channels
#define AS_REG_STATUS2    0xA3U  // bit6=AVALID, bit4=ASAT_DIG, bit3=ASAT_ANA
#define AS_REG_CFG0       0xA9U  // bit4=REG_BANK (0: >=0x80, 1: 0x60..0x74)
#define AS_REG_CFG1       0xAAU  // bits [4:0] = AGAIN (0..10)
#define AS_REG_CFG6       0xAFU  // bits [4:3] = SMUX_CMD (2 = write RAM to SMUX)
#define AS_REG_ASTEP_L    0xCAU
#define AS_REG_ASTEP_H    0xCBU
#define AS_REG_FD_STATUS  0xDBU  // bit5=FD_VALID, bit3=120V, bit2=100V, bit1=120Hz, bit0=100Hz

#define AS_EN_PON         (1U << 0)
#define AS_EN_SP_EN       (1U << 1)
#define AS_EN_SMUXEN      (1U << 4)
#define AS_EN_FDEN        (1U << 6)
#define AS_ST2_AVALID     (1U << 6)
#define AS_ST2_ASAT_MASK  ((1U << 4) | (1U << 3))
#define AS_CHIP_ID_EXPECT 0x09U

// Default exposure: (ATIME+1) * (ASTEP+1) * 2.78 us = 30 * 1000 * 2.78 us ~= 83.4 ms per bank
#define AS_DEFAULT_ATIME  29U
#define AS_DEFAULT_ASTEP  999U

// Verified 20-byte SMUX RAM configurations (registers 0x00..0x13)
static const uint8_t kSmuxF1F4[20] = {
    0x30, 0x01, 0x00, 0x00, 0x00, 0x42, 0x00, 0x00, 0x50, 0x00,
    0x00, 0x00, 0x20, 0x04, 0x00, 0x30, 0x01, 0x50, 0x00, 0x06
};
static const uint8_t kSmuxF5F8[20] = {
    0x00, 0x00, 0x00, 0x40, 0x02, 0x00, 0x10, 0x03, 0x50, 0x10,
    0x03, 0x00, 0x00, 0x00, 0x24, 0x00, 0x00, 0x50, 0x00, 0x06
};
static const uint8_t kSmuxFlicker[20] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x60
};

typedef enum {
    AS_ST_IDLE = 0,
    AS_ST_WAIT_LOW,
    AS_ST_WAIT_HIGH,
    AS_ST_WAIT_FLICKER
} AsState_t;

static i2c_master_dev_handle_t s_as_dev       = NULL;
static bool                    s_hooks_reg    = false;
static bool                    s_online       = false;
static bool                    s_need_reinit  = false;
static AsState_t               s_state        = AS_ST_IDLE;
static uint8_t                 s_gain_code    = 5U;    // 16x default (0.5..512x)
static uint32_t                s_state_ts_ms  = 0U;
static uint8_t                 s_cycle_ctr    = 0U;
static uint8_t                 s_consec_err   = 0U;
static bool                    s_led_on       = false;
static uint16_t                s_last_flicker = 0U;
static As7341Sample_t          s_accum        = {};

static void as_on_bus_detach(i2c_master_bus_handle_t bus_handle, void *ctx)
{
    (void)bus_handle;
    (void)ctx;
    if (s_as_dev != NULL) {
        i2c_master_bus_rm_device(s_as_dev);
        s_as_dev = NULL;
    }
}

static void as_on_bus_reattach(i2c_master_bus_handle_t bus_handle, void *ctx)
{
    (void)bus_handle;
    (void)ctx;
    if (s_as_dev == NULL) {
        if (fic_i2c_add_i2c0_device(DPM_ADDR_AS7341, DPM_I2C0_SPEED_HZ, &s_as_dev)) {
            if (s_online) s_need_reinit = true;
        }
    }
}

static bool as_write_reg(uint8_t reg, uint8_t val)
{
    uint8_t tx[2] = { reg, val };
    esp_err_t err = ESP_FAIL;
    if (fic_i2c_lock(50)) {
        if (s_as_dev != NULL) {
            err = i2c_master_transmit(s_as_dev, tx, 2U, pdMS_TO_TICKS(25));
        }
        fic_i2c_unlock();
    }
    return err == ESP_OK;
}

static bool as_write_block(uint8_t start_reg, const uint8_t *data, size_t len)
{
    uint8_t tx[24];
    if (len > 22U) return false;
    tx[0] = start_reg;
    memcpy(&tx[1], data, len);
    esp_err_t err = ESP_FAIL;
    if (fic_i2c_lock(50)) {
        if (s_as_dev != NULL) {
            err = i2c_master_transmit(s_as_dev, tx, len + 1U, pdMS_TO_TICKS(30));
        }
        fic_i2c_unlock();
    }
    return err == ESP_OK;
}

static bool as_read_block(uint8_t start_reg, uint8_t *buf, size_t len)
{
    esp_err_t err = ESP_FAIL;
    if (fic_i2c_lock(50)) {
        if (s_as_dev != NULL) {
            err = i2c_master_transmit_receive(s_as_dev, &start_reg, 1U, buf, len, pdMS_TO_TICKS(25));
        }
        fic_i2c_unlock();
    }
    return err == ESP_OK;
}

static bool as_load_smux(const uint8_t table[20])
{
    // Stop active measurements before updating SMUX
    if (!as_write_reg(AS_REG_ENABLE, AS_EN_PON)) return false;
    // CFG6.SMUX_CMD = 2 (0x10): write I2C RAM (0x00..0x13) to SMUX chain
    if (!as_write_reg(AS_REG_CFG6, 0x10U)) return false;
    if (!as_write_block(0x00U, table, 20U)) return false;
    if (!as_write_reg(AS_REG_ENABLE, (uint8_t)(AS_EN_PON | AS_EN_SMUXEN))) return false;

    // SMUX transfer completes in < 1 ms
    for (int i = 0; i < 10; i++) {
        uint8_t en = 0;
        if (!as_read_block(AS_REG_ENABLE, &en, 1U)) return false;
        if ((en & AS_EN_SMUXEN) == 0U) return true;
        delayMicroseconds(200);
    }
    return false;
}

static bool as_configure_base(void)
{
    if (!as_write_reg(AS_REG_CFG0, 0x00U)) return false; // Bank 0 (>= 0x80)
    if (!as_write_reg(AS_REG_ENABLE, AS_EN_PON)) return false;
    if (!as_write_reg(AS_REG_ATIME, AS_DEFAULT_ATIME)) return false;
    if (!as_write_reg(AS_REG_ASTEP_L, (uint8_t)(AS_DEFAULT_ASTEP & 0xFFU))) return false;
    if (!as_write_reg(AS_REG_ASTEP_H, (uint8_t)(AS_DEFAULT_ASTEP >> 8))) return false;
    if (!as_write_reg(AS_REG_CFG1, s_gain_code)) return false;
    return true;
}

static void as_note_error(void)
{
    s_consec_err++;
    s_state = AS_ST_IDLE;
    if (s_consec_err >= DPM_SENSOR_RESCAN_ERR_LIMIT) {
        s_online = false;
        dpm_log_printf("[AS7341 WARN] Disconnected (%u errors)\n", (unsigned)s_consec_err);
    }
}

extern "C" float as7341_gain_multiplier(uint8_t gain_code)
{
    if (gain_code == 0U) return 0.5f;
    if (gain_code > 10U) gain_code = 10U;
    return (float)(1U << (gain_code - 1U));
}

extern "C" bool as7341_init(void)
{
    s_online = false;
    s_need_reinit = false;
    s_state = AS_ST_IDLE;
    s_consec_err = 0U;
    s_last_flicker = 0U;
    memset(&s_accum, 0, sizeof(s_accum));

    if (!fic_i2c_probe_optional_addr(DPM_ADDR_AS7341)) {
        dpm_log_printf("[AS7341] Not detected at 0x%02X\n", (unsigned)DPM_ADDR_AS7341);
        return false;
    }
    if (!s_hooks_reg) {
        fic_i2c_register_bus_hooks(as_on_bus_detach, as_on_bus_reattach, (void *)&s_as_dev);
        s_hooks_reg = true;
    }
    if (s_as_dev == NULL) {
        if (!fic_i2c_add_i2c0_device(DPM_ADDR_AS7341, DPM_I2C0_SPEED_HZ, &s_as_dev)) {
            return false;
        }
    }

    // Ensure bank 0 and verify WHOAMI (0x92 bits [7:2] == 0x09)
    as_write_reg(AS_REG_CFG0, 0x00U);
    uint8_t id_reg = 0;
    if (!as_read_block(AS_REG_ID, &id_reg, 1U) || ((id_reg >> 2) != AS_CHIP_ID_EXPECT)) {
        dpm_log_printf("[AS7341 WARN] Unexpected ID at 0x39 (raw=0x%02X)\n", (unsigned)id_reg);
        return false;
    }

    s_gain_code = 5U; // 16x initial gain
    if (!as_configure_base()) {
        return false;
    }
    s_online = true;
    as7341_set_led(s_led_on, 10U);
    dpm_log_printf("[AS7341] ONLINE at 0x%02X (ID=0x%02X, async 2-bank SMUX)\n",
                   (unsigned)DPM_ADDR_AS7341, (unsigned)(id_reg >> 2));
    return true;
}

extern "C" bool as7341_rescan(void)
{
    return as7341_init();
}

extern "C" bool as7341_set_led(bool enable, uint8_t current_ma)
{
    s_led_on = enable;
    if (!s_online || s_as_dev == NULL) return false;
    if (current_ma < 4U) current_ma = 4U;
    if (current_ma > 60U) current_ma = 60U;  // Conservative limit for breakout heat/current
    uint8_t drive = (uint8_t)((current_ma - 4U) / 2U) & 0x7FU;
    uint8_t led_val = enable ? (uint8_t)(0x80U | drive) : 0x00U;

    bool ok = as_write_reg(AS_REG_CFG0, 0x10U); // REG_BANK = 1 (0x60..0x74)
    if (ok) ok = as_write_reg(AS_REG_LED, led_val);
    as_write_reg(AS_REG_CFG0, 0x00U);           // Always restore REG_BANK = 0
    return ok;
}

extern "C" bool as7341_poll(uint32_t now_ms, As7341Sample_t *out)
{
    if (!s_online || out == NULL || s_as_dev == NULL) {
        return false;
    }
    if (s_need_reinit) {
        s_need_reinit = false;
        s_state = AS_ST_IDLE;
        if (!as_configure_base()) {
            as_note_error();
            return false;
        }
    }

    switch (s_state) {
        case AS_ST_IDLE: {
            if (!as_write_reg(AS_REG_CFG1, s_gain_code) ||
                !as_load_smux(kSmuxF1F4) ||
                !as_write_reg(AS_REG_ENABLE, (uint8_t)(AS_EN_PON | AS_EN_SP_EN))) {
                as_note_error();
                return false;
            }
            s_accum.saturated = false;
            s_state = AS_ST_WAIT_LOW;
            s_state_ts_ms = now_ms;
            return false;
        }

        case AS_ST_WAIT_LOW: {
            if ((now_ms - s_state_ts_ms) < 85U) return false;
            uint8_t st2 = 0;
            if (!as_read_block(AS_REG_STATUS2, &st2, 1U)) {
                as_note_error();
                return false;
            }
            if ((st2 & AS_ST2_AVALID) == 0U) {
                if ((now_ms - s_state_ts_ms) > 400U) s_state = AS_ST_IDLE;
                return false;
            }
            uint8_t raw[13] = {0}; // 0x94 ASTATUS + 6 x uint16 LE
            if (!as_read_block(AS_REG_ASTATUS, raw, 13U)) {
                as_note_error();
                return false;
            }
            s_accum.ch[0] = (uint16_t)(((uint16_t)raw[2]  << 8) | raw[1]);  // F1 415
            s_accum.ch[1] = (uint16_t)(((uint16_t)raw[4]  << 8) | raw[3]);  // F2 445
            s_accum.ch[2] = (uint16_t)(((uint16_t)raw[6]  << 8) | raw[5]);  // F3 480
            s_accum.ch[3] = (uint16_t)(((uint16_t)raw[8]  << 8) | raw[7]);  // F4 515
            s_accum.clear_ch = (uint16_t)(((uint16_t)raw[10] << 8) | raw[9]);
            s_accum.nir_ch   = (uint16_t)(((uint16_t)raw[12] << 8) | raw[11]);
            if ((st2 & AS_ST2_ASAT_MASK) != 0U || (raw[0] & 0x80U) != 0U) {
                s_accum.saturated = true;
            }

            // Launch F5-F8 bank immediately
            if (!as_load_smux(kSmuxF5F8) ||
                !as_write_reg(AS_REG_ENABLE, (uint8_t)(AS_EN_PON | AS_EN_SP_EN))) {
                as_note_error();
                return false;
            }
            s_state = AS_ST_WAIT_HIGH;
            s_state_ts_ms = now_ms;
            return false;
        }

        case AS_ST_WAIT_HIGH: {
            if ((now_ms - s_state_ts_ms) < 85U) return false;
            uint8_t st2 = 0;
            if (!as_read_block(AS_REG_STATUS2, &st2, 1U)) {
                as_note_error();
                return false;
            }
            if ((st2 & AS_ST2_AVALID) == 0U) {
                if ((now_ms - s_state_ts_ms) > 400U) s_state = AS_ST_IDLE;
                return false;
            }
            uint8_t raw[13] = {0};
            if (!as_read_block(AS_REG_ASTATUS, raw, 13U)) {
                as_note_error();
                return false;
            }
            s_accum.ch[4] = (uint16_t)(((uint16_t)raw[2]  << 8) | raw[1]);  // F5 555
            s_accum.ch[5] = (uint16_t)(((uint16_t)raw[4]  << 8) | raw[3]);  // F6 590
            s_accum.ch[6] = (uint16_t)(((uint16_t)raw[6]  << 8) | raw[5]);  // F7 630
            s_accum.ch[7] = (uint16_t)(((uint16_t)raw[8]  << 8) | raw[7]);  // F8 680
            uint16_t clr2 = (uint16_t)(((uint16_t)raw[10] << 8) | raw[9]);
            uint16_t nir2 = (uint16_t)(((uint16_t)raw[12] << 8) | raw[11]);
            s_accum.clear_ch = (uint16_t)(((uint32_t)s_accum.clear_ch + clr2) / 2U);
            s_accum.nir_ch   = (uint16_t)(((uint32_t)s_accum.nir_ch + nir2) / 2U);
            if ((st2 & AS_ST2_ASAT_MASK) != 0U || (raw[0] & 0x80U) != 0U) {
                s_accum.saturated = true;
            }

            s_accum.gain_code = s_gain_code;
            s_accum.gain_x = as7341_gain_multiplier(s_gain_code);
            s_accum.atime = AS_DEFAULT_ATIME;
            s_accum.astep = AS_DEFAULT_ASTEP;
            s_accum.flicker_hz = s_last_flicker;
            s_accum.led_on = s_led_on;
            s_consec_err = 0U;

            // Smooth auto-gain for the next full frame using peak visible channel
            uint16_t peak = 0;
            for (int i = 0; i < 8; i++) {
                if (s_accum.ch[i] > peak) peak = s_accum.ch[i];
            }
            if ((s_accum.saturated || peak > 24000U) && s_gain_code > 0U) {
                s_gain_code--;
            } else if (peak < 1200U && s_gain_code < 10U) {
                s_gain_code++;
            }

            *out = s_accum;

            // Sample AC flicker every 4th cycle (~1 s) so spectral rate stays responsive
            s_cycle_ctr++;
            if ((s_cycle_ctr & 0x03U) == 0U) {
                if (as_load_smux(kSmuxFlicker) &&
                    as_write_reg(AS_REG_FD_STATUS, 0x3CU) &&
                    as_write_reg(AS_REG_ENABLE, (uint8_t)(AS_EN_PON | AS_EN_FDEN))) {
                    s_state = AS_ST_WAIT_FLICKER;
                    s_state_ts_ms = now_ms;
                    return true;
                }
            }
            as_write_reg(AS_REG_ENABLE, AS_EN_PON);
            s_state = AS_ST_IDLE;
            return true;
        }

        case AS_ST_WAIT_FLICKER: {
            if ((now_ms - s_state_ts_ms) < 220U) return false;
            uint8_t fd = 0;
            if (as_read_block(AS_REG_FD_STATUS, &fd, 1U)) {
                if ((fd & 0x20U) != 0U) { // FD_VALID
                    if ((fd & 0x08U) != 0U && (fd & 0x02U) != 0U) {
                        s_last_flicker = 120U;
                    } else if ((fd & 0x04U) != 0U && (fd & 0x01U) != 0U) {
                        s_last_flicker = 100U;
                    } else {
                        s_last_flicker = 0U;
                    }
                }
            }
            as_write_reg(AS_REG_ENABLE, AS_EN_PON);
            s_state = AS_ST_IDLE;
            return false;
        }
    }
    return false;
}

extern "C" bool as7341_is_online(void)
{
    return s_online;
}
