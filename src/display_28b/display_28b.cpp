#include "display_28b.h"
#include "../../user_config.h"
#include "../dpm_api.h"

#include <Arduino.h>
#include <string.h>
#include <lvgl.h>
#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <esp_heap_caps.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>
#include <esp_rom_sys.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <bus/fic_i2c_bsp.h>
#include <diag/fic_log_ctrl.h>
#include <diag/fic_ui_sim.h>

// GT911 16-bit big-endian register addresses
#define GT911_REG_CONFIG_VER   0x8047U
#define GT911_REG_CFG_RES      0x8048U
#define GT911_REG_INT_MODE     0x804DU
#define GT911_REG_PRODUCT_ID   0x8140U
#define GT911_REG_RESOLUTION   0x8146U
#define GT911_REG_STATUS       0x814EU
#define GT911_MAX_POINTS       5U

static esp_lcd_panel_handle_t   s_panel_handle      = NULL;
static void                    *s_panel_fb0         = NULL;
static esp_io_expander_handle_t s_io_exp            = NULL;
static spi_device_handle_t      s_spi_dev           = NULL;
static SemaphoreHandle_t        s_lvgl_mux          = NULL;
static TaskHandle_t             s_lvgl_task_h       = NULL;
static lv_display_t            *s_lv_disp           = NULL;
static lv_indev_t              *s_lv_indev          = NULL;
static esp_timer_handle_t       s_tick_timer        = NULL;
static uint8_t                 *s_draw_buf1         = NULL;
static uint8_t                 *s_draw_buf2         = NULL;

static bool                     s_rotate_180        = false;
static bool                     s_touch_online      = false;
static bool                     s_touch_debug       = false;
static uint32_t                 s_touch_backoff_ms  = 0U;
static uint32_t                 s_last_touch_poll   = 0U;
static uint32_t                 s_last_touch_act_ms = 0U;
static uint32_t                 s_touch_press_count = 0U;
static uint16_t                 s_touch_x_max       = DPM_LCD_H_RES;
static uint16_t                 s_touch_y_max       = DPM_LCD_V_RES;
static bool                     s_touch_pressed     = false;
static int32_t                  s_touch_x           = 0;
static int32_t                  s_touch_y           = 0;
static int32_t                  s_last_raw_x        = 0;
static int32_t                  s_last_raw_y        = 0;
static volatile uint32_t        s_last_activity_ms  = 0U;
static volatile uint32_t        s_vsync_count       = 0U;
static volatile uint32_t        s_bb_finish_count   = 0U;
static volatile int64_t         s_bb_finish_us      = 0;
static volatile int32_t         s_last_vsync_dt_us  = 0;
static volatile int32_t         s_base_vsync_dt_us  = 0;
static volatile uint8_t         s_phase_warmup      = 6U;
static volatile uint8_t         s_bad_vsync_streak  = 0U;
static volatile uint32_t        s_prev_bb_at_vsync  = 0U;
static volatile bool            s_rgb_desync_flag   = false;
static volatile uint32_t        s_rgb_heal_count    = 0U;

// Lock-free screenshot framebuffer capture handshake
static uint8_t * volatile       s_fb_capture_dst    = NULL;
static volatile size_t          s_fb_capture_bytes  = 0;
static SemaphoreHandle_t        s_fb_capture_sem    = NULL;
static portMUX_TYPE             s_fb_capture_spin   = portMUX_INITIALIZER_UNLOCKED;

// =========================================================================
// ST7701S 3-Wire SPI Command Helpers (SPI2_HOST, freed after init!)
// =========================================================================
static void st7701_write_cmd(uint8_t cmd)
{
    spi_transaction_t t;
    memset(&t, 0, sizeof(t));
    t.cmd = 0;
    t.addr = cmd;
    spi_device_transmit(s_spi_dev, &t);
}

static void st7701_write_data(uint8_t data)
{
    spi_transaction_t t;
    memset(&t, 0, sizeof(t));
    t.cmd = 1;
    t.addr = data;
    spi_device_transmit(s_spi_dev, &t);
}

static void st7701_write_seq(uint8_t cmd, const uint8_t *data, size_t len)
{
    st7701_write_cmd(cmd);
    for (size_t i = 0; i < len; i++) {
        st7701_write_data(data[i]);
    }
}

static bool st7701_run_init_sequence(bool rotate_180)
{
    // Hardware reset via TCA9554 EXIO1 (bit 0)
    esp_io_expander_set_level(s_io_exp, FIC_WS28B_EXIO_LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    esp_io_expander_set_level(s_io_exp, FIC_WS28B_EXIO_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(50));

    // Keep SD_CS (EXIO4) HIGH and select LCD_CS (EXIO3) LOW during 3-wire SPI init
    esp_io_expander_set_level(s_io_exp, FIC_WS28B_EXIO_SD_CS, 1);
    esp_io_expander_set_level(s_io_exp, FIC_WS28B_EXIO_LCD_CS, 1);

    spi_bus_config_t buscfg;
    memset(&buscfg, 0, sizeof(buscfg));
    buscfg.mosi_io_num = FIC_WS28B_LCD_SPI_MOSI;
    buscfg.miso_io_num = -1;
    buscfg.sclk_io_num = FIC_WS28B_LCD_SPI_CLK;
    buscfg.quadwp_io_num = -1;
    buscfg.quadhd_io_num = -1;
    buscfg.max_transfer_sz = 64;

    esp_err_t err = spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_DISABLED);
    if (err != ESP_OK) {
        dpm_log_printf("[LCD ERR] spi_bus_initialize failed (0x%x)\n", (unsigned)err);
        return false;
    }

    spi_device_interface_config_t devcfg;
    memset(&devcfg, 0, sizeof(devcfg));
    devcfg.command_bits = 1;
    devcfg.address_bits = 8;
    devcfg.mode = 0;
    devcfg.clock_speed_hz = 4 * 1000 * 1000;   // Conservative 4 MHz (matches Waveshare ESP-IDF ST7701S)
    devcfg.spics_io_num = -1;
    devcfg.queue_size = 1;

    err = spi_bus_add_device(SPI2_HOST, &devcfg, &s_spi_dev);
    if (err != ESP_OK) {
        dpm_log_printf("[LCD ERR] spi_bus_add_device failed (0x%x)\n", (unsigned)err);
        spi_bus_free(SPI2_HOST);
        return false;
    }

    esp_io_expander_set_level(s_io_exp, FIC_WS28B_EXIO_LCD_CS, 0);
    vTaskDelay(pdMS_TO_TICKS(10));

    // Waveshare ESP32-S3-Touch-LCD-2.8B (ST7701S 480x640) verified register table
    static const uint8_t b13[] = {0x77, 0x01, 0x00, 0x00, 0x13};
    static const uint8_t b10[] = {0x77, 0x01, 0x00, 0x00, 0x10};
    static const uint8_t b11[] = {0x77, 0x01, 0x00, 0x00, 0x11};
    static const uint8_t b00[] = {0x77, 0x01, 0x00, 0x00, 0x00};

    static const uint8_t c0_10[] = {0x4F, 0x00};
    static const uint8_t c1_10[] = {0x10, 0x02};
    static const uint8_t c2_10[] = {0x07, 0x02};
    static const uint8_t b0_10[] = {
        0x00, 0x10, 0x17, 0x0D, 0x11, 0x06, 0x05, 0x08,
        0x07, 0x1F, 0x04, 0x11, 0x0E, 0x29, 0x30, 0x1F
    };
    static const uint8_t b1_10[] = {
        0x00, 0x0D, 0x14, 0x0E, 0x11, 0x06, 0x04, 0x08,
        0x08, 0x20, 0x05, 0x13, 0x13, 0x26, 0x30, 0x1F
    };
    static const uint8_t e0_11[] = {0x00, 0x00, 0x02};
    static const uint8_t e1_11[] = {0x04, 0xA0, 0x06, 0xA0, 0x05, 0xA0, 0x07, 0xA0, 0x00, 0x44, 0x44};
    static const uint8_t e2_11[] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    static const uint8_t e3_11[] = {0x00, 0x00, 0x22, 0x22};
    static const uint8_t e4_11[] = {0x44, 0x44};
    static const uint8_t e5_11[] = {
        0x0C, 0x90, 0xA0, 0xA0, 0x0E, 0x92, 0xA0, 0xA0,
        0x08, 0x8C, 0xA0, 0xA0, 0x0A, 0x8E, 0xA0, 0xA0
    };
    static const uint8_t e6_11[] = {0x00, 0x00, 0x22, 0x22};
    static const uint8_t e7_11[] = {0x44, 0x44};
    static const uint8_t e8_11[] = {
        0x0D, 0x91, 0xA0, 0xA0, 0x0F, 0x93, 0xA0, 0xA0,
        0x09, 0x8D, 0xA0, 0xA0, 0x0B, 0x8F, 0xA0, 0xA0
    };
    static const uint8_t eb_11[] = {0x00, 0x00, 0xE4, 0xE4, 0x44, 0x00, 0x40};
    static const uint8_t ed_11[] = {
        0xFF, 0xF5, 0x47, 0x6F, 0x0B, 0xA1, 0xAB, 0xFF,
        0xFF, 0xBA, 0x1A, 0xB0, 0xF6, 0x74, 0x5F, 0xFF
    };
    static const uint8_t ef_11[] = {0x08, 0x08, 0x08, 0x40, 0x3F, 0x64};
    static const uint8_t e6_13[] = {0x16, 0x7C};
    static const uint8_t e8_13a[] = {0x00, 0x0E};
    static const uint8_t e8_13b[] = {0x00, 0x0C};
    static const uint8_t e8_13c[] = {0x00, 0x00};

    st7701_write_seq(0xFF, b13, sizeof(b13));
    st7701_write_cmd(0xEF); st7701_write_data(0x08);

    st7701_write_seq(0xFF, b10, sizeof(b10));
    st7701_write_seq(0xC0, c0_10, sizeof(c0_10));
    st7701_write_seq(0xC1, c1_10, sizeof(c1_10));
    st7701_write_seq(0xC2, c2_10, sizeof(c2_10));
    st7701_write_cmd(0xCC); st7701_write_data(0x10);
    // Optional 180-deg scan flip via Command2 BK0 SDIR (0xC7) + Command1 MADCTL below
    if (rotate_180) {
        st7701_write_cmd(0xC7); st7701_write_data(0x04);
    }
    st7701_write_seq(0xB0, b0_10, sizeof(b0_10));
    st7701_write_seq(0xB1, b1_10, sizeof(b1_10));

    st7701_write_seq(0xFF, b11, sizeof(b11));
    st7701_write_cmd(0xB0); st7701_write_data(0x65);
    st7701_write_cmd(0xB1); st7701_write_data(0x71);
    st7701_write_cmd(0xB2); st7701_write_data(0x82);
    st7701_write_cmd(0xB3); st7701_write_data(0x80);
    st7701_write_cmd(0xB5); st7701_write_data(0x42);
    st7701_write_cmd(0xB7); st7701_write_data(0x85);
    st7701_write_cmd(0xB8); st7701_write_data(0x20);
    st7701_write_cmd(0xC0); st7701_write_data(0x09);
    st7701_write_cmd(0xC1); st7701_write_data(0x78);
    st7701_write_cmd(0xC2); st7701_write_data(0x78);
    st7701_write_cmd(0xD0); st7701_write_data(0x88);
    st7701_write_cmd(0xEE); st7701_write_data(0x42);

    st7701_write_seq(0xE0, e0_11, sizeof(e0_11));
    st7701_write_seq(0xE1, e1_11, sizeof(e1_11));
    st7701_write_seq(0xE2, e2_11, sizeof(e2_11));
    st7701_write_seq(0xE3, e3_11, sizeof(e3_11));
    st7701_write_seq(0xE4, e4_11, sizeof(e4_11));
    st7701_write_seq(0xE5, e5_11, sizeof(e5_11));
    st7701_write_seq(0xE6, e6_11, sizeof(e6_11));
    st7701_write_seq(0xE7, e7_11, sizeof(e7_11));
    st7701_write_seq(0xE8, e8_11, sizeof(e8_11));
    st7701_write_seq(0xEB, eb_11, sizeof(eb_11));
    st7701_write_seq(0xED, ed_11, sizeof(ed_11));
    st7701_write_seq(0xEF, ef_11, sizeof(ef_11));

    st7701_write_seq(0xFF, b00, sizeof(b00));
    st7701_write_seq(0xFF, b13, sizeof(b13));
    st7701_write_seq(0xE6, e6_13, sizeof(e6_13));
    st7701_write_seq(0xE8, e8_13a, sizeof(e8_13a));

    st7701_write_seq(0xFF, b00, sizeof(b00));
    st7701_write_cmd(0x11); st7701_write_data(0x00);
    vTaskDelay(pdMS_TO_TICKS(200));

    st7701_write_seq(0xFF, b13, sizeof(b13));
    st7701_write_seq(0xE8, e8_13b, sizeof(e8_13b));
    vTaskDelay(pdMS_TO_TICKS(150));
    st7701_write_seq(0xE8, e8_13c, sizeof(e8_13c));

    st7701_write_seq(0xFF, b00, sizeof(b00));
    if (rotate_180) {
        st7701_write_cmd(0x36); st7701_write_data(0x10);  // Vertical ML flip paired w/ SDIR
    }
    st7701_write_cmd(0x29); st7701_write_data(0x00);      // Display ON
    st7701_write_cmd(0x35); st7701_write_data(0x00);      // TE on
    st7701_write_cmd(0x11); st7701_write_data(0x00);      // Sleep out
    vTaskDelay(pdMS_TO_TICKS(200));
    st7701_write_cmd(0x29); st7701_write_data(0x00);      // Display ON
    st7701_write_cmd(0x29); st7701_write_data(0x00);
    vTaskDelay(pdMS_TO_TICKS(100));

    // Release LCD_CS HIGH and free SPI2_HOST so SD_MMC 1-bit can claim GPIO 1 & 2!
    esp_io_expander_set_level(s_io_exp, FIC_WS28B_EXIO_LCD_CS, 1);
    vTaskDelay(pdMS_TO_TICKS(10));

    spi_bus_remove_device(s_spi_dev);
    s_spi_dev = NULL;
    spi_bus_free(SPI2_HOST);
    gpio_reset_pin((gpio_num_t)FIC_WS28B_LCD_SPI_CLK);
    gpio_reset_pin((gpio_num_t)FIC_WS28B_LCD_SPI_MOSI);

    dpm_log_printf("[LCD] ST7701S 3-wire SPI init OK (SPI2_HOST released for SD_MMC)\n");
    return true;
}

// =========================================================================
// GT911 Capacitive Touch Controller (I2C0 0x5D, INT = GPIO 16, RST = EXIO2)
// =========================================================================
// GT911 requires a STOP + brief settle between the 16-bit register pointer write and data read
// (matching Waveshare Wire.endTransmission(true) + Wire.requestFrom()).
static bool gt911_read_reg(uint16_t reg, uint8_t *buf, uint8_t len)
{
    if (buf == NULL || len == 0U || !fic_i2c_lock_port(0U, 50U)) {
        return false;
    }
    i2c_master_dev_handle_t dev = fic_touch_dev;
    if (dev == NULL || fic_i2c0_bus == NULL) {
        fic_i2c_unlock_port(0U);
        return false;
    }
    uint8_t addr_be[2] = { (uint8_t)(reg >> 8), (uint8_t)(reg & 0xFFU) };
    esp_err_t err = i2c_master_transmit(dev, addr_be, 2U, 40);
    if (err == ESP_OK) {
        esp_rom_delay_us(50);
        err = i2c_master_receive(dev, buf, len, 40);
    }
    fic_i2c_report_status(dev, "GT911Read", (int)err);
    fic_i2c_unlock_port(0U);
    return (err == ESP_OK);
}

static bool gt911_write_reg_byte(uint16_t reg, uint8_t val)
{
    uint8_t tx[3] = { (uint8_t)(reg >> 8), (uint8_t)(reg & 0xFFU), val };
    return fic_i2c_write_buff_ptr_port(0U, &fic_touch_dev, -1, tx, 3U) == 0U;
}

static bool gt911_init(void)
{
    s_touch_online = false;

    // Strap GPIO 16 (TP_INT) LOW while releasing TP_RST (EXIO2) -> selects 7-bit addr 0x5D.
    // Match Waveshare Touch_GT911.cpp timing: 20 ms LOW, 200 ms HIGH before driving INT HIGH -> INPUT.
    pinMode(FIC_WS28B_TP_INT_PIN, OUTPUT);
    digitalWrite(FIC_WS28B_TP_INT_PIN, LOW);

    esp_io_expander_set_level(s_io_exp, FIC_WS28B_EXIO_TP_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    esp_io_expander_set_level(s_io_exp, FIC_WS28B_EXIO_TP_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(200));

    digitalWrite(FIC_WS28B_TP_INT_PIN, HIGH);
    pinMode(FIC_WS28B_TP_INT_PIN, INPUT);
    vTaskDelay(pdMS_TO_TICKS(50));

    uint8_t pid[4] = {0};
    if (!gt911_read_reg(GT911_REG_PRODUCT_ID, pid, 4U)) {
        dpm_log_printf("[TOUCH WARN] GT911 did not respond at 0x5D\n");
        return false;
    }

    uint8_t cfg_ver = 0U;
    uint8_t int_reg = 0U;
    (void)gt911_read_reg(GT911_REG_CONFIG_VER, &cfg_ver, 1U);
    (void)gt911_read_reg(GT911_REG_INT_MODE, &int_reg, 1U);

    uint8_t cfg_buf[4] = {0};
    uint16_t cfg_x = 0U, cfg_y = 0U;
    if (gt911_read_reg(GT911_REG_CFG_RES, cfg_buf, 4U)) {
        cfg_x = (uint16_t)(((uint16_t)cfg_buf[1] << 8) | cfg_buf[0]);
        cfg_y = (uint16_t)(((uint16_t)cfg_buf[3] << 8) | cfg_buf[2]);
    }

    uint8_t live_buf[4] = {0};
    uint16_t live_x = 0U, live_y = 0U;
    if (gt911_read_reg(GT911_REG_RESOLUTION, live_buf, 4U)) {
        live_x = (uint16_t)(((uint16_t)live_buf[1] << 8) | live_buf[0]);
        live_y = (uint16_t)(((uint16_t)live_buf[3] << 8) | live_buf[2]);
    }

    if (cfg_x >= 100U && cfg_y >= 100U) {
        s_touch_x_max = cfg_x;
        s_touch_y_max = cfg_y;
    } else if (live_x >= 100U && live_y >= 100U) {
        s_touch_x_max = live_x;
        s_touch_y_max = live_y;
    } else {
        s_touch_x_max = (uint16_t)DPM_LCD_H_RES;
        s_touch_y_max = (uint16_t)DPM_LCD_V_RES;
    }

    // Clear any stale touch ready flag (GT911 polled cleanly at 33 Hz without GPIO IRQ storms)
    gt911_write_reg_byte(GT911_REG_STATUS, 0x00U);

    s_touch_online = true;
    dpm_log_printf("[TOUCH] GT911 ONLINE at 0x5D (ID=%c%c%c, cfg_ver=%u, cfg=%ux%u, live=%ux%u, int_mode=%u)\n",
                   (pid[0] >= 32 && pid[0] < 127) ? (char)pid[0] : '?',
                   (pid[1] >= 32 && pid[1] < 127) ? (char)pid[1] : '?',
                   (pid[2] >= 32 && pid[2] < 127) ? (char)pid[2] : '?',
                   (unsigned)cfg_ver, (unsigned)cfg_x, (unsigned)cfg_y,
                   (unsigned)live_x, (unsigned)live_y, (unsigned)(int_reg & 0x03U));
    return true;
}

static void lvgl_touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    const uint32_t now = millis();
    int16_t sim_x = 0;
    int16_t sim_y = 0;
    bool sim_pressed = false;
    if (fic_ui_sim_poll_touch(now, &sim_x, &sim_y, &sim_pressed)) {
        if (sim_x < 0) sim_x = 0;
        if (sim_y < 0) sim_y = 0;
        if (sim_x >= (int16_t)DPM_LCD_H_RES) sim_x = (int16_t)DPM_LCD_H_RES - 1;
        if (sim_y >= (int16_t)DPM_LCD_V_RES) sim_y = (int16_t)DPM_LCD_V_RES - 1;
        s_touch_x = sim_x;
        s_touch_y = sim_y;
        s_touch_pressed = sim_pressed;
        s_last_activity_ms = now;
        data->point.x = sim_x;
        data->point.y = sim_y;
        data->state = sim_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
        return;
    }

    if (!s_touch_online) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }

    if ((int32_t)(now - s_touch_backoff_ms) < 0) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }

    // Poll cleanly every 30 ms (~33 Hz) without hammering I2C0 on idle interrupts
    const bool due = ((now - s_last_touch_poll) >= 30U);
    if (due) {
        s_last_touch_poll = now;

        uint8_t status = 0U;
        if (!gt911_read_reg(GT911_REG_STATUS, &status, 1U)) {
            s_touch_pressed = false;
            s_touch_backoff_ms = now + DPM_TOUCH_FAULT_BACKOFF_MS;
            data->state = LV_INDEV_STATE_RELEASED;
            return;
        }

        const bool was_pressed = s_touch_pressed;
        if ((status & 0x80U) == 0U) {
            if (status != 0x00U) {
                gt911_write_reg_byte(GT911_REG_STATUS, 0x00U);
            }
            if (s_touch_pressed && (now - s_last_touch_act_ms) > 120U) {
                s_touch_pressed = false;
            }
        } else {
            uint8_t pts = status & 0x0FU;
            if (pts > 0U && pts <= GT911_MAX_POINTS) {
                uint8_t pt_buf[8] = {0};
                if (gt911_read_reg(GT911_REG_STATUS + 1U, pt_buf, 8U) &&
                    !fic_i2c_has_sentinel_run(pt_buf, 8U, 6U)) {
                    int32_t raw_x = (int32_t)(((uint16_t)pt_buf[2] << 8) | pt_buf[1]);
                    int32_t raw_y = (int32_t)(((uint16_t)pt_buf[4] << 8) | pt_buf[3]);
                    int32_t rx = raw_x;
                    int32_t ry = raw_y;
                    if (s_touch_x_max >= 100U && s_touch_x_max != DPM_LCD_H_RES) {
                        rx = (rx * (int32_t)DPM_LCD_H_RES) / (int32_t)s_touch_x_max;
                    }
                    if (s_touch_y_max >= 100U && s_touch_y_max != DPM_LCD_V_RES) {
                        ry = (ry * (int32_t)DPM_LCD_V_RES) / (int32_t)s_touch_y_max;
                    }
                    if (rx < 0) rx = 0;
                    if (rx >= (int32_t)DPM_LCD_H_RES) rx = (int32_t)DPM_LCD_H_RES - 1;
                    if (ry < 0) ry = 0;
                    if (ry >= (int32_t)DPM_LCD_V_RES) ry = (int32_t)DPM_LCD_V_RES - 1;

                    if (s_rotate_180) {
                        rx = (int32_t)(DPM_LCD_H_RES - 1U) - rx;
                        ry = (int32_t)(DPM_LCD_V_RES - 1U) - ry;
                    }
                    s_last_raw_x = raw_x;
                    s_last_raw_y = raw_y;
                    s_touch_x = rx;
                    s_touch_y = ry;
                    s_touch_pressed = true;
                    s_last_touch_act_ms = now;
                    s_last_activity_ms = now;
                    if (!was_pressed) {
                        s_touch_press_count++;
                        if (s_touch_debug) {
                            dpm_log_printf("[TOUCH] PRESS x=%ld y=%ld raw=(%ld,%ld) pts=%u\n",
                                           (long)rx, (long)ry, (long)raw_x, (long)raw_y, (unsigned)pts);
                        }
                    }
                }
            } else {
                s_touch_pressed = false;
            }
            gt911_write_reg_byte(GT911_REG_STATUS, 0x00U);
        }

        if (was_pressed && !s_touch_pressed && s_touch_debug) {
            dpm_log_printf("[TOUCH] REL x=%ld y=%ld\n", (long)s_touch_x, (long)s_touch_y);
        }
    }

    data->point.x = s_touch_x;
    data->point.y = s_touch_y;
    data->state = s_touch_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

// =========================================================================
// LVGL v9 Display Flush, Tick & Core 1 Priority-3 Task
// =========================================================================
static void lvgl_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    if (s_panel_handle != NULL) {
        esp_lcd_panel_draw_bitmap(s_panel_handle,
                                  area->x1, area->y1,
                                  area->x2 + 1, area->y2 + 1,
                                  px_map);
    }
    lv_display_flush_ready(disp);
}

static void lvgl_tick_timer_cb(void *arg)
{
    (void)arg;
    lv_tick_inc(DPM_LVGL_TICK_MS);
}

static void lvgl_port_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t wait_ms = 10U;
        if (display_28b_lvgl_lock(50)) {
            wait_ms = lv_timer_handler();
            display_28b_lvgl_unlock();
        }

        // Service any pending lock-free screenshot copy right after a clean render pass
        uint8_t *cap_dst = NULL;
        size_t cap_bytes = 0;
        portENTER_CRITICAL(&s_fb_capture_spin);
        if (s_fb_capture_dst != NULL) {
            cap_dst = s_fb_capture_dst;
            cap_bytes = s_fb_capture_bytes;
            s_fb_capture_dst = NULL;
            s_fb_capture_bytes = 0;
        }
        portEXIT_CRITICAL(&s_fb_capture_spin);

        if (cap_dst != NULL && s_panel_fb0 != NULL) {
            const size_t expected = (size_t)DPM_LCD_H_RES * (size_t)DPM_LCD_V_RES * 2U;
            if (cap_bytes >= expected) {
                memcpy(cap_dst, s_panel_fb0, expected);
            }
            if (s_fb_capture_sem != NULL) {
                xSemaphoreGive(s_fb_capture_sem);
            }
        }

        if (s_rgb_desync_flag) {
            int32_t dt_snap = s_last_vsync_dt_us;
            int32_t base_snap = s_base_vsync_dt_us;
            s_rgb_heal_count = s_rgb_heal_count + 1U;
            display_28b_restart_rgb();
            FIC_LOG_FLT(FIC_LVL_WARN, FIC_CAT_DISP,
                        "ev=RGB_HEAL;dt_us=%ld;base_us=%ld;heals=%lu",
                        (long)dt_snap, (long)base_snap, (unsigned long)s_rgb_heal_count);
        }

        // Guarantee >= 10 ms yield so Priority-1 loop() (CLI, SD/FFat, shots, Wi-Fi) is never starved
        if (wait_ms < 10U) wait_ms = 10U;
        if (wait_ms > 25U) wait_ms = 25U;
        vTaskDelay(pdMS_TO_TICKS(wait_ms));
    }
}

static bool IRAM_ATTR rgb_on_bb_finish_cb(esp_lcd_panel_handle_t panel,
                                          const esp_lcd_rgb_panel_event_data_t *edata,
                                          void *user_ctx)
{
    (void)panel;
    (void)edata;
    (void)user_ctx;
    s_bb_finish_us = esp_timer_get_time();
    s_bb_finish_count = s_bb_finish_count + 1U;
    return false;
}

static bool IRAM_ATTR rgb_on_vsync_cb(esp_lcd_panel_handle_t panel,
                                      const esp_lcd_rgb_panel_event_data_t *edata,
                                      void *user_ctx)
{
    (void)panel;
    (void)edata;
    (void)user_ctx;
    const int64_t now_us = esp_timer_get_time();
    s_vsync_count = s_vsync_count + 1U;
    const uint32_t cur_bb = s_bb_finish_count;
    if (cur_bb > 0U) {
        const int32_t dt = (int32_t)(now_us - s_bb_finish_us);
        s_last_vsync_dt_us = dt;
        if (s_phase_warmup > 0U) {
            s_phase_warmup = (uint8_t)(s_phase_warmup - 1U);
            if (s_phase_warmup == 0U) {
                s_base_vsync_dt_us = dt;
            }
            s_bad_vsync_streak = 0U;
        } else {
            const uint32_t bb_delta = cur_bb - s_prev_bb_at_vsync;
            int32_t diff = dt - s_base_vsync_dt_us;
            if (diff < 0) diff = -diff;
            if (bb_delta != 1U || diff > 500) {
                if (s_bad_vsync_streak < 250U) {
                    s_bad_vsync_streak = (uint8_t)(s_bad_vsync_streak + 1U);
                }
                if (s_bad_vsync_streak >= 2U) {
                    s_rgb_desync_flag = true;
                }
            } else {
                s_bad_vsync_streak = 0U;
            }
        }
    }
    s_prev_bb_at_vsync = cur_bb;
    return false;
}

// =========================================================================
// Public API
// =========================================================================
extern "C" bool display_28b_init_panel_and_touch(const DpmDisplay28bCfg_t *cfg)
{
    if (cfg == NULL || cfg->io_expander == NULL) {
        return false;
    }
    s_io_exp = cfg->io_expander;
    s_rotate_180 = cfg->rotate_180;
    s_last_activity_ms = millis();

    if (!st7701_run_init_sequence(s_rotate_180)) {
        return false;
    }

    const uint32_t pclk_hz = cfg->pclk_hz ? cfg->pclk_hz : DPM_RGB_PCLK_HZ;
    esp_lcd_rgb_panel_config_t rgb_cfg;
    memset(&rgb_cfg, 0, sizeof(rgb_cfg));
    rgb_cfg.clk_src = LCD_CLK_SRC_PLL240M;  // Exact integer divider 240M/20 = 12.0 MHz
    rgb_cfg.timings.pclk_hz = pclk_hz;
    rgb_cfg.timings.h_res = DPM_LCD_H_RES;
    rgb_cfg.timings.v_res = DPM_LCD_V_RES;
    rgb_cfg.timings.hsync_pulse_width = FIC_WS28B_RGB_HPW;
    rgb_cfg.timings.hsync_back_porch = FIC_WS28B_RGB_HBP;
    rgb_cfg.timings.hsync_front_porch = FIC_WS28B_RGB_HFP;
    rgb_cfg.timings.vsync_pulse_width = FIC_WS28B_RGB_VPW;
    rgb_cfg.timings.vsync_back_porch = FIC_WS28B_RGB_VBP;
    rgb_cfg.timings.vsync_front_porch = FIC_WS28B_RGB_VFP;
    rgb_cfg.timings.flags.pclk_active_neg = 0;
    rgb_cfg.data_width = 16;
    rgb_cfg.bits_per_pixel = 16;
    rgb_cfg.num_fbs = 1;
    rgb_cfg.bounce_buffer_size_px = (size_t)DPM_LCD_H_RES * (size_t)DPM_RGB_BOUNCE_LINES;
    rgb_cfg.dma_burst_size = 64;
    rgb_cfg.hsync_gpio_num = FIC_WS28B_RGB_HSYNC;
    rgb_cfg.vsync_gpio_num = FIC_WS28B_RGB_VSYNC;
    rgb_cfg.de_gpio_num = FIC_WS28B_RGB_DE;
    rgb_cfg.pclk_gpio_num = FIC_WS28B_RGB_PCLK;
    rgb_cfg.disp_gpio_num = FIC_WS28B_RGB_DISP;
    rgb_cfg.data_gpio_nums[0]  = FIC_WS28B_RGB_DATA0;
    rgb_cfg.data_gpio_nums[1]  = FIC_WS28B_RGB_DATA1;
    rgb_cfg.data_gpio_nums[2]  = FIC_WS28B_RGB_DATA2;
    rgb_cfg.data_gpio_nums[3]  = FIC_WS28B_RGB_DATA3;
    rgb_cfg.data_gpio_nums[4]  = FIC_WS28B_RGB_DATA4;
    rgb_cfg.data_gpio_nums[5]  = FIC_WS28B_RGB_DATA5;
    rgb_cfg.data_gpio_nums[6]  = FIC_WS28B_RGB_DATA6;
    rgb_cfg.data_gpio_nums[7]  = FIC_WS28B_RGB_DATA7;
    rgb_cfg.data_gpio_nums[8]  = FIC_WS28B_RGB_DATA8;
    rgb_cfg.data_gpio_nums[9]  = FIC_WS28B_RGB_DATA9;
    rgb_cfg.data_gpio_nums[10] = FIC_WS28B_RGB_DATA10;
    rgb_cfg.data_gpio_nums[11] = FIC_WS28B_RGB_DATA11;
    rgb_cfg.data_gpio_nums[12] = FIC_WS28B_RGB_DATA12;
    rgb_cfg.data_gpio_nums[13] = FIC_WS28B_RGB_DATA13;
    rgb_cfg.data_gpio_nums[14] = FIC_WS28B_RGB_DATA14;
    rgb_cfg.data_gpio_nums[15] = FIC_WS28B_RGB_DATA15;
    rgb_cfg.flags.fb_in_psram = true;

    esp_err_t err = esp_lcd_new_rgb_panel(&rgb_cfg, &s_panel_handle);
    if (err != ESP_OK || s_panel_handle == NULL) {
        dpm_log_printf("[LCD ERR] esp_lcd_new_rgb_panel failed (0x%x)\n", (unsigned)err);
        return false;
    }
    esp_lcd_rgb_panel_event_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_vsync = rgb_on_vsync_cb;
    cbs.on_frame_buf_complete = rgb_on_bb_finish_cb;
    (void)esp_lcd_rgb_panel_register_event_callbacks(s_panel_handle, &cbs, NULL);

    esp_lcd_panel_reset(s_panel_handle);
    err = esp_lcd_panel_init(s_panel_handle);
    if (err != ESP_OK) {
        dpm_log_printf("[LCD ERR] esp_lcd_panel_init failed (0x%x)\n", (unsigned)err);
        return false;
    }
    esp_lcd_rgb_panel_get_frame_buffer(s_panel_handle, 1, &s_panel_fb0);
    if (s_panel_fb0 != NULL) {
        memset(s_panel_fb0, 0, (size_t)DPM_LCD_H_RES * (size_t)DPM_LCD_V_RES * 2U);
    }

    dpm_log_printf("[LCD] 480x640 RGB565 panel ready (pclk=%.1f MHz, H=%u/%u/%u V=%u/%u/%u, bounce=%u px, phase-guard, rot180=%d)\n",
                   (double)pclk_hz / 1000000.0,
                   (unsigned)FIC_WS28B_RGB_HPW, (unsigned)FIC_WS28B_RGB_HBP, (unsigned)FIC_WS28B_RGB_HFP,
                   (unsigned)FIC_WS28B_RGB_VPW, (unsigned)FIC_WS28B_RGB_VBP, (unsigned)FIC_WS28B_RGB_VFP,
                   (unsigned)rgb_cfg.bounce_buffer_size_px,
                   s_rotate_180 ? 1 : 0);

    gt911_init();
    return true;
}

extern "C" bool display_28b_start_lvgl(const DpmDisplay28bCfg_t *cfg)
{
    if (cfg == NULL || s_panel_handle == NULL) {
        return false;
    }

    s_lvgl_mux = xSemaphoreCreateRecursiveMutex();
    s_fb_capture_sem = xSemaphoreCreateBinary();
    if (s_lvgl_mux == NULL || s_fb_capture_sem == NULL) {
        dpm_log_printf("[LVGL ERR] Failed to create sync primitives\n");
        return false;
    }

    // Single fast internal SRAM draw buffer eliminates multi-pass PSRAM overdraw contention
    // with the synchronous esp_lcd_panel_draw_bitmap() RGB flush (PSRAM fallback if tight).
    const size_t draw_bytes = (size_t)DPM_LCD_H_RES * (size_t)DPM_LVGL_DRAW_BUF_LINES * 2U;
    bool draw_in_sram = true;
    s_draw_buf1 = (uint8_t *)heap_caps_malloc(draw_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_draw_buf2 = NULL;
    if (s_draw_buf1 == NULL) {
        draw_in_sram = false;
        s_draw_buf1 = (uint8_t *)heap_caps_malloc(draw_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (s_draw_buf1 == NULL) {
        dpm_log_printf("[LVGL ERR] Draw buffer alloc failed (%u B)\n", (unsigned)draw_bytes);
        return false;
    }

    // Route LVGL object/style allocations >= 64 B into Octal PSRAM during UI creation
    heap_caps_malloc_extmem_enable(64);
    lv_init();

    s_lv_disp = lv_display_create((int32_t)DPM_LCD_H_RES, (int32_t)DPM_LCD_V_RES);
    lv_display_set_color_format(s_lv_disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_flush_cb(s_lv_disp, lvgl_flush_cb);
    lv_display_set_buffers(s_lv_disp, s_draw_buf1, s_draw_buf2,
                           (uint32_t)draw_bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);

    // Apply LVGL native dark theme with cyan primary & amber secondary (matches RTK_Rover/MFS)
    lv_theme_t *th = lv_theme_default_init(s_lv_disp,
                                           lv_color_hex(0x00D8FF),
                                           lv_color_hex(0xD97706),
                                           true,
                                           &lv_font_montserrat_16);
    if (th != NULL) {
        lv_display_set_theme(s_lv_disp, th);
    }

    s_lv_indev = lv_indev_create();
    lv_indev_set_type(s_lv_indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(s_lv_indev, lvgl_touch_read_cb);
    lv_indev_set_display(s_lv_indev, s_lv_disp);

    if (cfg->create_ui_cb != NULL) {
        cfg->create_ui_cb();
    }
    // Immediately restore default internal DMA threshold (4096 B) for Wi-Fi / SD_MMC / FFat
    heap_caps_malloc_extmem_enable(4096);

    const esp_timer_create_args_t tick_args = {
        .callback = lvgl_tick_timer_cb,
        .arg = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "dpm_lv_tick",
        .skip_unhandled_events = true,
    };
    esp_timer_create(&tick_args, &s_tick_timer);
    esp_timer_start_periodic(s_tick_timer, (uint64_t)DPM_LVGL_TICK_MS * 1000ULL);

    // Paint initial frame before turning backlight ON to avoid power-on snow
    lv_timer_handler();
    if (cfg->init_backlight_cb != NULL) {
        cfg->init_backlight_cb();
    }

    BaseType_t ok = xTaskCreatePinnedToCore(
        lvgl_port_task,
        "DpmLvgl",
        DPM_LVGL_TASK_STACK_BYTES,
        NULL,
        FIC_PRIO_LVGL,
        &s_lvgl_task_h,
        FIC_CORE_UI);
    if (ok != pdPASS) {
        dpm_log_printf("[LVGL ERR] Failed to spawn DpmLvgl task\n");
        return false;
    }

    dpm_log_printf("[LVGL] v9 port started (Core %d, Prio %u, draw=%u KB %s)\n",
                   FIC_CORE_UI, (unsigned)FIC_PRIO_LVGL,
                   (unsigned)(draw_bytes / 1024U), draw_in_sram ? "SRAM" : "PSRAM");
    return true;
}

extern "C" uint32_t display_28b_get_lvgl_stack_hwm(void)
{
    if (s_lvgl_task_h == NULL) return 0U;
    return (uint32_t)uxTaskGetStackHighWaterMark(s_lvgl_task_h);
}

extern "C" uint32_t display_28b_get_vsync_count(void)
{
    return s_vsync_count;
}

extern "C" void display_28b_get_rgb_diag(uint32_t *vsync_cnt, uint32_t *bb_cnt,
                                         int32_t *dt_us, int32_t *base_us, uint32_t *heal_cnt)
{
    if (vsync_cnt) *vsync_cnt = s_vsync_count;
    if (bb_cnt)    *bb_cnt    = s_bb_finish_count;
    if (dt_us)     *dt_us     = s_last_vsync_dt_us;
    if (base_us)   *base_us   = s_base_vsync_dt_us;
    if (heal_cnt)  *heal_cnt  = s_rgb_heal_count;
}

extern "C" bool display_28b_lvgl_lock(int timeout_ms)
{
    if (s_lvgl_mux == NULL) return false;
    TickType_t ticks = (timeout_ms < 0) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    return xSemaphoreTakeRecursive(s_lvgl_mux, ticks) == pdTRUE;
}

extern "C" void display_28b_lvgl_unlock(void)
{
    if (s_lvgl_mux != NULL) {
        xSemaphoreGiveRecursive(s_lvgl_mux);
    }
}

extern "C" bool display_28b_is_touch_online(void)
{
    return s_touch_online;
}

extern "C" uint32_t display_28b_get_last_activity_ms(void)
{
    return s_last_activity_ms;
}

extern "C" void display_28b_note_activity(void)
{
    s_last_activity_ms = millis();
}

extern "C" void display_28b_restart_rgb(void)
{
    if (s_panel_handle != NULL) {
        s_phase_warmup = 6U;
        s_bad_vsync_streak = 0U;
        s_rgb_desync_flag = false;
        esp_lcd_rgb_panel_restart(s_panel_handle);
    }
}

extern "C" bool display_28b_set_pclk(uint32_t pclk_hz)
{
    if (s_panel_handle == NULL || pclk_hz < 8000000U || pclk_hz > 24000000U) {
        dpm_log_printf("[LCD ERR] Invalid PCLK %lu Hz (valid 8000000..24000000)\n",
                       (unsigned long)pclk_hz);
        return false;
    }
    esp_err_t err = esp_lcd_rgb_panel_set_pclk(s_panel_handle, pclk_hz);
    esp_lcd_rgb_panel_restart(s_panel_handle);
    dpm_log_printf("[LCD] PCLK set to %.1f MHz (err=0x%X)\n",
                   (double)pclk_hz / 1000000.0, (unsigned)err);
    return (err == ESP_OK);
}

extern "C" void display_28b_set_touch_debug(bool enable)
{
    s_touch_debug = enable;
    dpm_log_printf("[TOUCH] Live debug logging %s\n", enable ? "ON" : "OFF");
}

extern "C" void display_28b_log_touch_diag(void)
{
    uint8_t pid[4] = {0};
    uint8_t cfg_ver = 0U;
    uint8_t int_reg = 0U;
    uint8_t status = 0U;
    uint8_t cfg_res[4] = {0};
    uint8_t live_res[4] = {0};

    bool ok_pid  = gt911_read_reg(GT911_REG_PRODUCT_ID, pid, 4U);
    bool ok_cver = gt911_read_reg(GT911_REG_CONFIG_VER, &cfg_ver, 1U);
    bool ok_cres = gt911_read_reg(GT911_REG_CFG_RES, cfg_res, 4U);
    bool ok_lres = gt911_read_reg(GT911_REG_RESOLUTION, live_res, 4U);
    bool ok_int  = gt911_read_reg(GT911_REG_INT_MODE, &int_reg, 1U);
    bool ok_st   = gt911_read_reg(GT911_REG_STATUS, &status, 1U);

    uint16_t cx = (uint16_t)(((uint16_t)cfg_res[1] << 8) | cfg_res[0]);
    uint16_t cy = (uint16_t)(((uint16_t)cfg_res[3] << 8) | cfg_res[2]);
    uint16_t lx = (uint16_t)(((uint16_t)live_res[1] << 8) | live_res[0]);
    uint16_t ly = (uint16_t)(((uint16_t)live_res[3] << 8) | live_res[2]);

    dpm_log_printf("[TOUCH DIAG] online=%d dbg=%d GPIO16=%d presses=%lu last=(%ld,%ld) raw=(%ld,%ld)\n",
                   s_touch_online ? 1 : 0, s_touch_debug ? 1 : 0,
                   digitalRead(FIC_WS28B_TP_INT_PIN),
                   (unsigned long)s_touch_press_count,
                   (long)s_touch_x, (long)s_touch_y,
                   (long)s_last_raw_x, (long)s_last_raw_y);
    dpm_log_printf("[TOUCH DIAG] ID=%c%c%c(%d) cfg_ver=%u(%d) cfg=%ux%u(%d) live=%ux%u(%d) int_mode=%u(%d) status=0x%02X(%d)\n",
                   (pid[0] >= 32 && pid[0] < 127) ? (char)pid[0] : '?',
                   (pid[1] >= 32 && pid[1] < 127) ? (char)pid[1] : '?',
                   (pid[2] >= 32 && pid[2] < 127) ? (char)pid[2] : '?',
                   ok_pid ? 1 : 0,
                   (unsigned)cfg_ver, ok_cver ? 1 : 0,
                   (unsigned)cx, (unsigned)cy, ok_cres ? 1 : 0,
                   (unsigned)lx, (unsigned)ly, ok_lres ? 1 : 0,
                   (unsigned)(int_reg & 0x03U), ok_int ? 1 : 0,
                   (unsigned)status, ok_st ? 1 : 0);
}

extern "C" void display_28b_fb_check_rows(uint16_t y0, uint16_t y1)
{
    if (s_panel_fb0 == NULL) {
        dpm_log_printf("[FBCHK ERR] Framebuffer NULL\n");
        return;
    }
    if (y0 >= DPM_LCD_V_RES) y0 = (uint16_t)(DPM_LCD_V_RES - 1U);
    if (y1 >= DPM_LCD_V_RES) y1 = (uint16_t)(DPM_LCD_V_RES - 1U);
    if (y1 < y0) y1 = y0;

    // DPM_COL_BG (#121417) in RGB565 LE = ((0x12>>3)<<11)|((0x14>>2)<<5)|(0x17>>3) = 0x10A2
    const uint16_t bg_rgb565 = 0x10A2U;
    const uint16_t *fb = (const uint16_t *)s_panel_fb0;

    dpm_log_printf("[FBCHK] Scanning rows %u..%u (bg=0x%04X):\n",
                   (unsigned)y0, (unsigned)y1, (unsigned)bg_rgb565);
    for (uint16_t y = y0; y <= y1; y++) {
        const uint16_t *row = fb + ((size_t)y * (size_t)DPM_LCD_H_RES);
        uint16_t count = 0U;
        uint16_t x_min = 0xFFFFU;
        uint16_t x_max = 0U;
        for (uint16_t x = 0U; x < DPM_LCD_H_RES; x++) {
            if (row[x] != bg_rgb565) {
                if (x < x_min) x_min = x;
                x_max = x;
                count++;
            }
        }
        if (count > 0U) {
            dpm_log_printf("  y=%3u: non_bg=%3u x=%u..%u\n",
                           (unsigned)y, (unsigned)count, (unsigned)x_min, (unsigned)x_max);
        } else {
            dpm_log_printf("  y=%3u: non_bg=0\n", (unsigned)y);
        }
    }
}

extern "C" bool display_28b_capture_framebuffer(uint8_t *dst_rgb565_le, size_t dst_bytes)
{
    const size_t expected = (size_t)DPM_LCD_H_RES * (size_t)DPM_LCD_V_RES * 2U;
    if (dst_rgb565_le == NULL || dst_bytes < expected || s_panel_fb0 == NULL || s_fb_capture_sem == NULL) {
        return false;
    }

    // Drain any stale completion token
    xSemaphoreTake(s_fb_capture_sem, 0);

    portENTER_CRITICAL(&s_fb_capture_spin);
    s_fb_capture_dst = dst_rgb565_le;
    s_fb_capture_bytes = dst_bytes;
    portEXIT_CRITICAL(&s_fb_capture_spin);

    if (xSemaphoreTake(s_fb_capture_sem, pdMS_TO_TICKS(1500)) != pdTRUE) {
        portENTER_CRITICAL(&s_fb_capture_spin);
        s_fb_capture_dst = NULL;
        s_fb_capture_bytes = 0;
        portEXIT_CRITICAL(&s_fb_capture_spin);
        return false;
    }
    return true;
}
