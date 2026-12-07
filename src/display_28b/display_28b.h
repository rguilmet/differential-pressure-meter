#ifndef DPM_DISPLAY_28B_H
#define DPM_DISPLAY_28B_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <io/esp_io_expander.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*dpm_ui_create_cb_t)(void);
typedef void (*dpm_backlight_init_cb_t)(void);

typedef struct {
    esp_io_expander_handle_t io_expander;
    uint32_t                 pclk_hz;
    bool                     rotate_180;
    dpm_backlight_init_cb_t  init_backlight_cb;
    dpm_ui_create_cb_t       create_ui_cb;
} DpmDisplay28bCfg_t;

/**
 * @brief Step 1 (MUST run BEFORE SD_MMC.begin()):
 *        Resets ST7701S via EXIO1, runs 3-wire SPI init on SPI2_HOST (GPIO 1/2),
 *        deasserts EXIO3 (LCD_CS HIGH), frees SPI2_HOST so SD_MMC can share GPIO 1/2,
 *        creates the 16-bit parallel RGB panel (480x640, single PSRAM FB + DMA bounce),
 *        and resets/probes GT911 touch (0x5D via GPIO 16 strap + EXIO2 reset).
 */
bool display_28b_init_panel_and_touch(const DpmDisplay28bCfg_t *cfg);

/**
 * @brief Step 2 (runs AFTER storage/settings init):
 *        Initializes LVGL v9.6 display + GT911 indev, wraps create_ui_cb() with
 *        heap_caps_malloc_extmem_enable(64) -> (4096), starts 2 ms tick timer and
 *        Core 1 Priority-3 lvgl_port_task.
 */
bool display_28b_start_lvgl(const DpmDisplay28bCfg_t *cfg);

bool     display_28b_lvgl_lock(int timeout_ms);
void     display_28b_lvgl_unlock(void);
bool     display_28b_is_touch_online(void);
uint32_t display_28b_get_last_activity_ms(void);
void     display_28b_note_activity(void);

/**
 * @brief Resyncs RGB GDMA scanout on the next VSYNC after any FFat flash write/erase.
 */
void     display_28b_restart_rgb(void);

/**
 * @brief Dynamically adjusts RGB pixel clock (8..24 MHz) and restarts GDMA scanout.
 */
bool     display_28b_set_pclk(uint32_t pclk_hz);

/**
 * @brief Logs live GT911 register state, IRQ count, and last decoded coordinates.
 */
void     display_28b_log_touch_diag(void);

/**
 * @brief Enables/disables serial transition logging on GT911 press and release.
 */
void     display_28b_set_touch_debug(bool enable);

/**
 * @brief Scans PSRAM framebuffer rows [y0..y1] and reports non-background pixels per row.
 */
void     display_28b_fb_check_rows(uint16_t y0, uint16_t y1);

/**
 * @brief Returns LVGL task minimum free stack (high-water mark) in bytes.
 */
uint32_t display_28b_get_lvgl_stack_hwm(void);

/**
 * @brief Returns monotonic VSYNC frame counter incremented in hardware VSYNC ISR.
 */
uint32_t display_28b_get_vsync_count(void);

/**
 * @brief Returns RGB phase-guard diagnostics (VSYNC count, bb_finish count, dt/base us, heals).
 */
void     display_28b_get_rgb_diag(uint32_t *vsync_cnt, uint32_t *bb_cnt,
                                  int32_t *dt_us, int32_t *base_us, uint32_t *heal_cnt);

/**
 * @brief Lock-free RGB565 (little-endian) framebuffer capture handshake for fic_screenshot.
 *        Safe to invoke from Priority-1 loopTask without calling display_28b_lvgl_lock().
 */
bool display_28b_capture_framebuffer(uint8_t *dst_rgb565_le, size_t dst_bytes);

#ifdef __cplusplus
}
#endif

#endif // DPM_DISPLAY_28B_H
