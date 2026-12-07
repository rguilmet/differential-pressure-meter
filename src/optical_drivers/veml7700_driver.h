#ifndef DPM_VEML7700_DRIVER_H
#define DPM_VEML7700_DRIVER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float    lux;          // High-lux polynomial-corrected when applicable
    float    lux_linear;   // Raw resolution * ALS_DATA
    float    fc;           // Foot-candles (lux / 10.76391)
    uint16_t als_raw;
    uint16_t white_raw;
    uint8_t  gain_idx;     // 0:1/8x, 1:1/4x, 2:1x, 3:2x
    float    gain_val;
    uint8_t  it_idx;       // 0:25ms, 1:50ms, 2:100ms, 3:200ms, 4:400ms, 5:800ms
    uint16_t it_ms;
    bool     saturated;
} Veml7700Sample_t;

bool veml7700_init(void);
bool veml7700_rescan(void);

/**
 * @brief Non-blocking poll implementing Vishay AN84323 auto-gain/auto-IT stepping.
 *        Returns true only when a fresh settled sample has been written to *out.
 */
bool veml7700_poll(uint32_t now_ms, Veml7700Sample_t *out);
bool veml7700_is_online(void);

/**
 * @brief Pure helper: applies Vishay AN84323 resolution and high-lux 4th-order polynomial.
 */
float veml7700_compute_lux(uint16_t als_raw, float gain_val, uint16_t it_ms, bool apply_correction);

#ifdef __cplusplus
}
#endif

#endif // DPM_VEML7700_DRIVER_H
