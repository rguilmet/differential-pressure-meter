#ifndef DPM_AUDIO_H
#define DPM_AUDIO_H

#include <stdbool.h>
#include <io/esp_io_expander.h>
#include "../dpm_api.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initializes the non-blocking Priority-4 Core 1 active buzzer task (TCA9554 EXIO8).
 *        Waveshare 2.8B has no ES8311 I2S codec; EXIO8 drives the onboard active buzzer.
 */
bool dpm_audio_init(esp_io_expander_handle_t io_expander);

/**
 * @brief Enqueues a non-blocking beep pattern (respects click/alarm mute settings).
 */
void dpm_audio_play(DpmBeepPattern_t pattern);

#ifdef __cplusplus
}
#endif

#endif // DPM_AUDIO_H
