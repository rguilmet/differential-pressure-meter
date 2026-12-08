#ifndef DPM_UI_H
#define DPM_UI_H

#include <stdint.h>
#include "../dpm_api.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Creates the entire 7-tile 480x640 portrait LVGL 9 UI.
 *        Called inside heap_caps_malloc_extmem_enable(64) -> (4096) in display_28b_start_lvgl().
 */
void dpm_ui_create(void);

/**
 * @brief Updates the active tile, status bar, and toast overlay from snapshot.
 *        Caller MUST hold display_28b_lvgl_lock().
 */
void dpm_ui_update(const DpmSnapshot_t *snap);

/**
 * @brief Programmatically select tile 0..6. Caller MUST hold display_28b_lvgl_lock().
 */
void dpm_ui_select_tile(uint8_t tile_idx, bool animate);

/**
 * @brief Return active tile index (0..6).
 */
uint8_t dpm_ui_get_active_tile(void);

#ifdef __cplusplus
}
#endif

#endif // DPM_UI_H
