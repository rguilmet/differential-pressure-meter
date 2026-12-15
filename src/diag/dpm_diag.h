#ifndef DPM_DIAG_H
#define DPM_DIAG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#ifdef __cplusplus
extern "C" {
#endif

void     dpm_diag_init_router(TaskHandle_t sensor_task_h, TaskHandle_t uifeed_task_h);
bool     dpm_diag_run_screenshot(char *path_out, size_t path_sz, uint32_t *bytes_out, uint32_t *ms_out);
void     dpm_diag_note_remote_cmd_rx(void);
uint32_t dpm_diag_get_remote_cmd_rx_ms(void);

#ifdef __cplusplus
}
#endif

#endif // DPM_DIAG_H
