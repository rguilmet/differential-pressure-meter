#include "dpm_math.h"
#include "../../user_config.h"

#include <math.h>
#include <stdio.h>

static const float kRangesPa[DPM_NUM_RANGES] = {
    1.0f, 2.0f, 4.0f, 8.0f, 16.0f, 32.0f, 64.0f, 128.0f, 256.0f, 500.0f
};

static const char *kUnitLabels[DPM_UNIT_COUNT] = {
    "Pa", "inH2O", "mmH2O", "hPa", "mbar", "PSI", "mmHg"
};

static const DpmPresetSpec_t kPresets[DPM_PRESET_COUNT] = {
    {
        .name = "STOVE DRAFT",
        .short_name = "STOVE",
        .default_unit = DPM_UNIT_INH2O,
        .secondary_unit = DPM_UNIT_PA,
        .default_range_idx = 6U,  // +/-64 Pa (+/-0.257 inH2O)
        .default_auto_range = true,
        .target_low_pa = -25.0f,
        .target_high_pa = -12.0f,
        .has_target_zone = true,
        .alarm_low_pa = -35.0f,
        .alarm_high_pa = -10.0f,
        .ema_tau_s = 1.5f,
        .tags = { "COLD", "IGNITE", "CRUISE", "DAMPER", "RELOAD", "GUST" }
    },
    {
        .name = "HOUSE / ENV",
        .short_name = "HOUSE",
        .default_unit = DPM_UNIT_PA,
        .secondary_unit = DPM_UNIT_INH2O,
        .default_range_idx = 5U,  // +/-32 Pa
        .default_auto_range = true,
        .target_low_pa = -2.0f,
        .target_high_pa = 5.0f,
        .has_target_zone = true,
        .alarm_low_pa = -5.0f,    // Potential combustion appliance backdraft warning
        .alarm_high_pa = 20.0f,
        .ema_tau_s = 1.0f,
        .tags = { "BASE", "EXHAUST", "DRYER", "RANGE", "WINDOW", "STOVE" }
    },
    {
        .name = "RADON FAN",
        .short_name = "RADON",
        .default_unit = DPM_UNIT_INH2O,
        .secondary_unit = DPM_UNIT_PA,
        .default_range_idx = 9U,  // +/-500 Pa (+/-2.007 inH2O)
        .default_auto_range = false,
        .target_low_pa = -450.0f, // ~ -1.8 inH2O
        .target_high_pa = -125.0f,// ~ -0.5 inH2O
        .has_target_zone = true,
        .alarm_low_pa = -495.0f,  // Near 500 Pa clip
        .alarm_high_pa = -87.0f,  // < 0.35 inH2O low suction warning
        .ema_tau_s = 1.0f,
        .tags = { "NORMAL", "SUMP", "CRACK", "FAN_CHK", "WINTER", "SUMMER" }
    },
    {
        .name = "FLOW / PITOT",
        .short_name = "PITOT",
        .default_unit = DPM_UNIT_PA,
        .secondary_unit = DPM_UNIT_INH2O,
        .default_range_idx = 7U,  // +/-128 Pa
        .default_auto_range = true,
        .target_low_pa = 0.0f,
        .target_high_pa = 0.0f,
        .has_target_zone = false,
        .alarm_low_pa = -500.0f,
        .alarm_high_pa = 500.0f,
        .ema_tau_s = 0.5f,
        .tags = { "SUPPLY", "RETURN", "FLT_PRE", "FLT_PST", "TRAV", "DUCT" }
    },
    {
        .name = "GENERAL",
        .short_name = "GEN",
        .default_unit = DPM_UNIT_PA,
        .secondary_unit = DPM_UNIT_INH2O,
        .default_range_idx = 6U,  // +/-64 Pa
        .default_auto_range = true,
        .target_low_pa = 0.0f,
        .target_high_pa = 0.0f,
        .has_target_zone = false,
        .alarm_low_pa = -500.0f,
        .alarm_high_pa = 500.0f,
        .ema_tau_s = 0.3f,
        .tags = { "BASE", "TEST_1", "TEST_2", "TEST_3", "ZERO", "NOTE" }
    }
};

extern "C" float dpm_math_range_pa(uint8_t idx)
{
    if (idx >= DPM_NUM_RANGES) idx = DPM_NUM_RANGES - 1U;
    return kRangesPa[idx];
}

extern "C" uint8_t dpm_math_update_auto_range(uint8_t cur_idx, float abs_pa, uint32_t now_ms,
                                              uint32_t *low_since_ms)
{
    if (cur_idx >= DPM_NUM_RANGES) cur_idx = DPM_NUM_RANGES - 1U;
    if (abs_pa < 0.0f) abs_pa = -abs_pa;

    // Immediate step UP if reading exceeds 90% of current range
    while (cur_idx + 1U < DPM_NUM_RANGES && abs_pa > kRangesPa[cur_idx] * DPM_AUTO_RANGE_UP_FRAC) {
        cur_idx++;
        if (low_since_ms) *low_since_ms = 0U;
    }

    // Hysteresis step DOWN only if sustained below 32% of current range for >= 1.5 s
    if (cur_idx > 0U && abs_pa < kRangesPa[cur_idx] * DPM_AUTO_RANGE_DN_FRAC) {
        if (low_since_ms != NULL) {
            if (*low_since_ms == 0U) {
                *low_since_ms = now_ms ? now_ms : 1U;
            } else if ((now_ms - *low_since_ms) >= DPM_AUTO_RANGE_HOLD_MS) {
                cur_idx--;
                *low_since_ms = 0U;
            }
        }
    } else if (low_since_ms != NULL) {
        *low_since_ms = 0U;
    }
    return cur_idx;
}

extern "C" const DpmPresetSpec_t *dpm_math_get_preset(uint8_t preset_idx)
{
    if (preset_idx >= DPM_PRESET_COUNT) preset_idx = DPM_PRESET_GENERAL;
    return &kPresets[preset_idx];
}

extern "C" const char *dpm_math_get_tag(uint8_t preset_idx, uint8_t tag_idx)
{
    const DpmPresetSpec_t *p = dpm_math_get_preset(preset_idx);
    if (tag_idx >= DPM_NUM_TAGS_PER_PRESET) tag_idx = 0U;
    return p->tags[tag_idx];
}

extern "C" const char *dpm_math_unit_label(uint8_t unit_idx)
{
    if (unit_idx >= DPM_UNIT_COUNT) unit_idx = DPM_UNIT_PA;
    return kUnitLabels[unit_idx];
}

extern "C" float dpm_math_pa_to_unit(float pa, uint8_t unit_idx)
{
    switch ((DpmPressureUnit_t)unit_idx) {
        case DPM_UNIT_INH2O: return pa / DPM_PA_PER_INH2O;
        case DPM_UNIT_MMH2O: return pa / DPM_PA_PER_MMH2O;
        case DPM_UNIT_HPA:   return pa / DPM_PA_PER_HPA;
        case DPM_UNIT_MBAR:  return pa / DPM_PA_PER_MBAR;
        case DPM_UNIT_PSI:   return pa / DPM_PA_PER_PSI;
        case DPM_UNIT_MMHG:  return pa / DPM_PA_PER_MMHG;
        case DPM_UNIT_PA:
        default:             return pa;
    }
}

extern "C" float dpm_math_unit_to_pa(float val, uint8_t unit_idx)
{
    switch ((DpmPressureUnit_t)unit_idx) {
        case DPM_UNIT_INH2O: return val * DPM_PA_PER_INH2O;
        case DPM_UNIT_MMH2O: return val * DPM_PA_PER_MMH2O;
        case DPM_UNIT_HPA:   return val * DPM_PA_PER_HPA;
        case DPM_UNIT_MBAR:  return val * DPM_PA_PER_MBAR;
        case DPM_UNIT_PSI:   return val * DPM_PA_PER_PSI;
        case DPM_UNIT_MMHG:  return val * DPM_PA_PER_MMHG;
        case DPM_UNIT_PA:
        default:             return val;
    }
}

extern "C" void dpm_math_format_pressure(char *buf, size_t buf_sz, float pa, uint8_t unit_idx,
                                         bool show_sign, bool compact)
{
    if (buf == NULL || buf_sz == 0U) return;
    float v = dpm_math_pa_to_unit(pa, unit_idx);
    // Avoid "-0.00" jitter display around zero
    if (fabsf(v) < 1e-6f) v = 0.0f;

    int decimals = 2;
    switch ((DpmPressureUnit_t)unit_idx) {
        case DPM_UNIT_PA:
            decimals = (fabsf(v) >= 100.0f) ? 1 : 2;
            break;
        case DPM_UNIT_INH2O:
            decimals = compact ? 3 : 3;
            if (compact && fabsf(v) >= 1.0f) decimals = 2;
            break;
        case DPM_UNIT_MMH2O:
            decimals = (fabsf(v) >= 10.0f) ? 2 : 3;
            break;
        case DPM_UNIT_HPA:
        case DPM_UNIT_MBAR:
            decimals = 3;
            break;
        case DPM_UNIT_PSI:
            decimals = 4;
            break;
        case DPM_UNIT_MMHG:
            decimals = 3;
            break;
        default:
            decimals = 2;
            break;
    }

    if (show_sign) {
        snprintf(buf, buf_sz, "%+.*f", decimals, (double)v);
    } else {
        snprintf(buf, buf_sz, "%.*f", decimals, (double)v);
    }
}

extern "C" void dpm_math_format_range(char *buf, size_t buf_sz, float range_pa, uint8_t unit_idx)
{
    if (buf == NULL || buf_sz == 0U) return;
    float v = dpm_math_pa_to_unit(range_pa, unit_idx);
    const char *u = dpm_math_unit_label(unit_idx);
    switch ((DpmPressureUnit_t)unit_idx) {
        case DPM_UNIT_PA:
            snprintf(buf, buf_sz, "+/-%.0f %s", (double)v, u);
            break;
        case DPM_UNIT_INH2O:
            snprintf(buf, buf_sz, "+/-%.2f %s", (double)v, u);
            break;
        case DPM_UNIT_PSI:
            snprintf(buf, buf_sz, "+/-%.3f %s", (double)v, u);
            break;
        default:
            snprintf(buf, buf_sz, "+/-%.2f %s", (double)v, u);
            break;
    }
}

extern "C" void dpm_math_format_temp(char *buf, size_t buf_sz, float temp_c, bool fahrenheit)
{
    if (buf == NULL || buf_sz == 0U) return;
    if (fahrenheit) {
        float tf = temp_c * 1.8f + 32.0f;
        snprintf(buf, buf_sz, "%.1f F", (double)tf);
    } else {
        snprintf(buf, buf_sz, "%.1f C", (double)temp_c);
    }
}

extern "C" void dpm_welford_reset(DpmWelford_t *w)
{
    if (w == NULL) return;
    w->count = 0U;
    w->mean = 0.0;
    w->m2 = 0.0;
    w->sum_sq = 0.0;
    w->min_val = 0.0f;
    w->max_val = 0.0f;
}

extern "C" void dpm_welford_push(DpmWelford_t *w, float x)
{
    if (w == NULL) return;
    const double dx = (double)x;
    if (w->count == 0U) {
        w->min_val = x;
        w->max_val = x;
    } else {
        if (x < w->min_val) w->min_val = x;
        if (x > w->max_val) w->max_val = x;
    }
    w->count++;
    const double delta = dx - w->mean;
    w->mean += delta / (double)w->count;
    const double delta2 = dx - w->mean;
    w->m2 += delta * delta2;
    w->sum_sq += dx * dx;
}

extern "C" float dpm_welford_mean(const DpmWelford_t *w)
{
    return (w && w->count > 0U) ? (float)w->mean : 0.0f;
}

extern "C" float dpm_welford_stddev(const DpmWelford_t *w)
{
    if (!w || w->count < 2U) return 0.0f;
    double var = w->m2 / (double)(w->count - 1U);
    return (var > 0.0) ? (float)sqrt(var) : 0.0f;
}

extern "C" float dpm_welford_rms(const DpmWelford_t *w)
{
    if (!w || w->count == 0U) return 0.0f;
    double ms = w->sum_sq / (double)w->count;
    return (ms > 0.0) ? (float)sqrt(ms) : 0.0f;
}

extern "C" float dpm_math_ema_step(float prev, float sample, float dt_s, float tau_s, bool is_first)
{
    if (is_first || tau_s <= 0.01f || dt_s <= 0.0f) {
        return sample;
    }
    float alpha = 1.0f - expf(-dt_s / tau_s);
    if (alpha < 0.001f) alpha = 0.001f;
    if (alpha > 1.0f) alpha = 1.0f;
    return prev + alpha * (sample - prev);
}

extern "C" float dpm_math_air_density_kgm3(float temp_c, float atm_pa)
{
    if (atm_pa < 50000.0f || atm_pa > 120000.0f) atm_pa = DPM_STD_ATM_PA;
    float temp_k = temp_c + 273.15f;
    if (temp_k < 200.0f) temp_k = 293.15f;
    return atm_pa / (DPM_DRY_AIR_R_SPEC * temp_k);
}

extern "C" void dpm_math_compute_pitot_flow(float dp_pa, float temp_c, float k_factor, float duct_area_cm2,
                                            float *vel_mps_out, float *flow_cfm_out, float *flow_m3h_out)
{
    float mag_pa = fabsf(dp_pa);
    float sign = (dp_pa < 0.0f) ? -1.0f : 1.0f;
    if (k_factor < 0.1f || k_factor > 2.0f) k_factor = 1.0f;
    if (duct_area_cm2 < 0.0f) duct_area_cm2 = 0.0f;

    float rho = dpm_math_air_density_kgm3(temp_c, DPM_STD_ATM_PA);
    float vel_mps = (mag_pa > 0.02f) ? (sign * k_factor * sqrtf(2.0f * mag_pa / rho)) : 0.0f;
    float area_m2 = duct_area_cm2 * 1e-4f;
    float q_m3s = vel_mps * area_m2;
    float q_m3h = q_m3s * 3600.0f;
    float q_cfm = q_m3s * 2118.8800f;  // 1 m^3/s = 2118.88 CFM

    if (vel_mps_out)  *vel_mps_out  = vel_mps;
    if (flow_cfm_out) *flow_cfm_out = q_cfm;
    if (flow_m3h_out) *flow_m3h_out = q_m3h;
}

extern "C" float dpm_math_as7341_estimate_cct_k(const uint16_t ch[8], bool saturated)
{
    if (ch == NULL || saturated) return 0.0f;
    double sum = 0.0;
    for (int i = 0; i < 8; i++) sum += (double)ch[i];
    if (sum < 80.0) return 0.0f;

    // Approximate CIE 1931 2-deg color matching weights at F1..F8 centers
    // (415, 445, 480, 515, 555, 590, 630, 680 nm) - uncalibrated estimate!
    static const double kWX[8] = { 0.078, 0.348, 0.096, 0.029, 0.512, 1.026, 0.642, 0.047 };
    static const double kWY[8] = { 0.002, 0.030, 0.139, 0.608, 1.000, 0.757, 0.265, 0.017 };
    static const double kWZ[8] = { 0.371, 1.783, 0.813, 0.112, 0.006, 0.001, 0.000, 0.000 };

    double X = 0.0, Y = 0.0, Z = 0.0;
    for (int i = 0; i < 8; i++) {
        double c = (double)ch[i];
        X += c * kWX[i];
        Y += c * kWY[i];
        Z += c * kWZ[i];
    }
    double denom = X + Y + Z;
    if (denom <= 1e-6) return 0.0f;
    double x = X / denom;
    double y = Y / denom;
    if (fabs(y - 0.1858) < 1e-4) return 0.0f;

    // McCamy (1992) cubic approximation
    double n = (x - 0.3320) / (0.1858 - y);
    double cct = ((449.0 * n + 3525.0) * n + 6823.3) * n + 5520.33;
    if (cct < 1500.0 || cct > 25000.0 || !isfinite(cct)) {
        return 0.0f;
    }
    return (float)cct;
}
