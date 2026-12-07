#ifndef DPM_AS7341_DRIVER_H
#define DPM_AS7341_DRIVER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t ch[8];       // F1(415)..F8(680) nm
    uint16_t clear_ch;    // Broadband clear diode
    uint16_t nir_ch;      // NIR (~910 nm)
    uint8_t  gain_code;   // 0..10 -> 0.5x .. 512x
    float    gain_x;
    uint8_t  atime;
    uint16_t astep;
    uint16_t flicker_hz;  // 0 (none), 100 (50 Hz mains), or 120 (60 Hz mains)
    bool     saturated;
    bool     led_on;
} As7341Sample_t;

bool as7341_init(void);
bool as7341_rescan(void);

/**
 * @brief Non-blocking async SMUX state machine (F1-F4 -> F5-F8 -> optional flicker).
 *        Returns true when a complete 10-channel frame is ready in *out.
 */
bool as7341_poll(uint32_t now_ms, As7341Sample_t *out);
bool as7341_set_led(bool enable, uint8_t current_ma);
bool as7341_is_online(void);
float as7341_gain_multiplier(uint8_t gain_code);

#ifdef __cplusplus
}
#endif

#endif // DPM_AS7341_DRIVER_H
