#ifndef DPM_SDP810_DRIVER_H
#define DPM_SDP810_DRIVER_H

#include <stdbool.h>
#include <stdint.h>
#include "../dpm_api.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float   pressure_pa;
    float   temperature_c;
    int16_t raw_pressure;
    int16_t raw_temperature;
    int16_t scale_factor;
} Sdp810Sample_t;

bool     sdp810_init(DpmSdpMode_t mode);
void     sdp810_stop(void);
bool     sdp810_rescan(DpmSdpMode_t mode);
bool     sdp810_set_mode(DpmSdpMode_t mode);
bool     sdp810_read(Sdp810Sample_t *out);
bool     sdp810_is_online(void);
uint32_t sdp810_get_product_number(void);
void     sdp810_get_serial_hex(char *buf, size_t buf_sz);
uint32_t sdp810_get_error_count(void);
uint8_t  sdp810_crc8(const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif

#endif // DPM_SDP810_DRIVER_H
