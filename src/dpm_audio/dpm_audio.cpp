#include "dpm_audio.h"
#include "../../user_config.h"

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <boards/fic_board_types.h>
#include <bus/fic_i2c_bsp.h>

static esp_io_expander_handle_t s_io_exp     = NULL;
static QueueHandle_t            s_beep_queue = NULL;

static void buzzer_set_level_locked(uint8_t level)
{
    if (s_io_exp == NULL) return;
    // TCA9554PWR (0x20) shares I2C0 with IMU/RTC/GT911/SDP810: always serialize under fic_i2c_lock()
    if (fic_i2c_lock(50)) {
        esp_io_expander_set_level(s_io_exp, FIC_WS28B_EXIO_BUZZER, level);
        fic_i2c_unlock();
    }
}

static void buzzer_pulse(uint16_t on_ms, uint16_t off_ms)
{
    if (s_io_exp == NULL) return;
    buzzer_set_level_locked(1);
    vTaskDelay(pdMS_TO_TICKS(on_ms));
    buzzer_set_level_locked(0);
    if (off_ms > 0U) {
        vTaskDelay(pdMS_TO_TICKS(off_ms));
    }
}

static void buzzer_task(void *arg)
{
    (void)arg;
    DpmBeepPattern_t pat = DPM_BEEP_NONE;
    for (;;) {
        if (xQueueReceive(s_beep_queue, &pat, portMAX_DELAY) == pdTRUE) {
            switch (pat) {
                case DPM_BEEP_CLICK:
                    buzzer_pulse(14U, 0U);
                    break;
                case DPM_BEEP_ZERO_OK:
                    buzzer_pulse(28U, 35U);
                    buzzer_pulse(45U, 0U);
                    break;
                case DPM_BEEP_SNAPSHOT:
                    buzzer_pulse(35U, 0U);
                    break;
                case DPM_BEEP_SHOT_OK:
                    buzzer_pulse(30U, 40U);
                    buzzer_pulse(30U, 0U);
                    break;
                case DPM_BEEP_SHOT_ERR:
                    buzzer_pulse(120U, 60U);
                    buzzer_pulse(120U, 0U);
                    break;
                case DPM_BEEP_ALARM:
                    buzzer_pulse(70U, 55U);
                    buzzer_pulse(70U, 55U);
                    buzzer_pulse(70U, 0U);
                    break;
                case DPM_BEEP_BOOT_OK:
                    buzzer_pulse(25U, 30U);
                    buzzer_pulse(55U, 0U);
                    break;
                case DPM_BEEP_NONE:
                default:
                    break;
            }
        }
    }
}

extern "C" bool dpm_audio_init(esp_io_expander_handle_t io_expander)
{
    s_io_exp = io_expander;
    buzzer_set_level_locked(0);

    s_beep_queue = xQueueCreate(8, sizeof(DpmBeepPattern_t));
    if (s_beep_queue == NULL) {
        return false;
    }

    BaseType_t ok = xTaskCreatePinnedToCore(
        buzzer_task,
        "DpmBuzzer",
        DPM_BUZZER_TASK_STACK_BYTES,
        NULL,
        FIC_PRIO_AUDIO,
        NULL,
        FIC_CORE_UI);
    return ok == pdPASS;
}

extern "C" void dpm_audio_play(DpmBeepPattern_t pattern)
{
    if (s_beep_queue == NULL || s_io_exp == NULL || pattern == DPM_BEEP_NONE) {
        return;
    }
    if (pattern == DPM_BEEP_CLICK && !g_dpm_settings.buzzer_click) {
        return;
    }
    if (pattern == DPM_BEEP_ALARM && !g_dpm_settings.buzzer_alarm) {
        return;
    }
    xQueueSend(s_beep_queue, &pattern, 0);
}
