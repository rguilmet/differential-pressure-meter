#ifndef DPM_MATH_H
#define DPM_MATH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../dpm_api.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t count;
    double   mean;
    double   m2;
    double   sum_sq;
    float    min_val;
    float    max_val;
} DpmWelford_t;

// Range ladder (10 bidirectional full-scale values in Pa)
float dpm_math_range_pa(uint8_t idx);
uint8_t dpm_math_update_auto_range(uint8_t cur_idx, float abs_pa, uint32_t now_ms,
                                   uint32_t *low_since_ms);

// Presets & tags
const DpmPresetSpec_t *dpm_math_get_preset(uint8_t preset_idx);
const char *dpm_math_get_tag(uint8_t preset_idx, uint8_t tag_idx);

// Pressure unit conversions & pure-ASCII labels/formatting
const char *dpm_math_unit_label(uint8_t unit_idx);
float       dpm_math_pa_to_unit(float pa, uint8_t unit_idx);
float       dpm_math_unit_to_pa(float val, uint8_t unit_idx);
void        dpm_math_format_pressure(char *buf, size_t buf_sz, float pa, uint8_t unit_idx,
                                     bool show_sign, bool compact);
void        dpm_math_format_range(char *buf, size_t buf_sz, float range_pa, uint8_t unit_idx);
void        dpm_math_format_temp(char *buf, size_t buf_sz, float temp_c, bool fahrenheit);

// Welford streaming stats (64-bit double accumulators)
void  dpm_welford_reset(DpmWelford_t *w);
void  dpm_welford_push(DpmWelford_t *w, float x);
float dpm_welford_mean(const DpmWelford_t *w);
float dpm_welford_stddev(const DpmWelford_t *w);
float dpm_welford_rms(const DpmWelford_t *w);

// Exponential moving average step from sample interval dt_s and time constant tau_s
float dpm_math_ema_step(float prev, float sample, float dt_s, float tau_s, bool is_first);

// Air density & Pitot tube velocity / volumetric flow
float dpm_math_air_density_kgm3(float temp_c, float atm_pa);
void  dpm_math_compute_pitot_flow(float dp_pa, float temp_c, float k_factor, float duct_area_cm2,
                                  float *vel_mps_out, float *flow_cfm_out, float *flow_m3h_out);

// Approximate uncalibrated CCT (K) from AS7341 F1..F8 counts via McCamy formula (0 if invalid)
float dpm_math_as7341_estimate_cct_k(const uint16_t ch[8], bool saturated);

#ifdef __cplusplus
}
#endif

#endif // DPM_MATH_H
