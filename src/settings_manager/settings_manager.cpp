#include "settings_manager.h"
#include "../../user_config.h"
#include "../dpm_math/dpm_math.h"
#include "../display_28b/display_28b.h"
#include "../storage/dpm_storage.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <FFat.h>
#include <SD_MMC.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <stdio.h>
#include <string.h>
#include <storage/fic_settings_json.h>

DpmSettings_t g_dpm_settings;

static SemaphoreHandle_t s_settings_mux        = NULL;
static volatile uint32_t s_last_change_ms      = 0U;
static volatile bool     s_settings_dirty      = false;

static void copy_str_safe(char *dst, size_t dst_sz, const char *src)
{
    if (dst == NULL || dst_sz == 0U) return;
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    snprintf(dst, dst_sz, "%s", src);
}

extern "C" void dpm_settings_init_mutex(void)
{
    if (s_settings_mux == NULL) {
        s_settings_mux = xSemaphoreCreateRecursiveMutex();
    }
}

extern "C" bool dpm_settings_lock(uint32_t timeout_ms)
{
    if (s_settings_mux == NULL) return true;
    TickType_t t = (timeout_ms == 0U) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    return xSemaphoreTakeRecursive(s_settings_mux, t) == pdTRUE;
}

extern "C" void dpm_settings_unlock(void)
{
    if (s_settings_mux != NULL) {
        xSemaphoreGiveRecursive(s_settings_mux);
    }
}

extern "C" void dpm_mark_settings_dirty(void)
{
    // Always store timestamp BEFORE raising dirty flag (prevents signed-window race on loop())
    s_last_change_ms = millis();
    s_settings_dirty = true;
}

extern "C" void dpm_settings_apply_preset_fields(DpmSettings_t *s, uint8_t preset_idx)
{
    if (s == NULL) return;
    if (preset_idx >= DPM_PRESET_COUNT) preset_idx = DPM_PRESET_GENERAL;
    const DpmPresetSpec_t *p = dpm_math_get_preset(preset_idx);
    s->preset = preset_idx;
    s->pressure_unit = p->default_unit;
    s->secondary_unit = p->secondary_unit;
    s->range_index = p->default_range_idx;
    s->auto_range = p->default_auto_range;
    s->alarm_low_pa = p->alarm_low_pa;
    s->alarm_high_pa = p->alarm_high_pa;
    s->ema_tau_s = p->ema_tau_s;
    s->active_tag_idx = 0U;
}

extern "C" void dpm_settings_set_defaults(DpmSettings_t *s)
{
    if (s == NULL) return;
    memset(s, 0, sizeof(*s));
    s->schema_version = DPM_SETTINGS_SCHEMA_VERSION;
    dpm_settings_apply_preset_fields(s, DPM_PRESET_STOVE_DRAFT);
    s->temp_unit_f = true;
    s->sample_rate_hz = 10U;
    s->sdp_mode = DPM_SDP_DIFF_PRESS_AVG;
    s->zero_offset_pa = 0.0f;
    s->persist_zero = false;
    s->alarm_enabled = false;
    s->pitot_k_factor = 1.0f;
    s->duct_area_cm2 = 182.4f;   // 6-inch round stove/HVAC pipe default
    s->flow_metric = false;
    s->tilt_tare_pitch_deg = 0.0f;
    s->tilt_tare_roll_deg = 0.0f;
    s->brightness = 85U;
    s->dim_timeout_s = 0U;
    s->buzzer_click = true;
    s->buzzer_alarm = true;
    s->bat_cal_factor = DPM_BAT_DEFAULT_CAL;
    s->bat_capacity_mah = DPM_BAT_DEFAULT_MAH;
    s->utc_offset_min = -300;    // EST (-05:00)
    copy_str_safe(s->timezone_label, sizeof(s->timezone_label), "EST");
    s->dst_enabled = false;
    s->log_mode = DPM_LOG_MODE_PRESSURE;
    s->log_rate_hz = 2U;
    s->auto_log_boot = false;
    s->serial_log_enabled = false;  // Only enable on MicroSD; avoid FFat SPI flash stalls on RGB panel
    s->active_tag_idx = 0U;
    s->as7341_led_enabled = false;
    s->remote_cmd_enabled = false;
    s->remote_cmd_token[0] = '\0';
    s->wifi_ssid[0] = '\0';
    s->wifi_password[0] = '\0';
    copy_str_safe(s->ap_ssid, sizeof(s->ap_ssid), DPM_DEFAULT_AP_SSID);
    s->ap_password[0] = '\0';
}

static void parse_doc_into_settings(const JsonDocument &doc, DpmSettings_t *s)
{
    if (doc["preset"].is<int>()) {
        int v = doc["preset"].as<int>();
        if (v >= 0 && v < (int)DPM_PRESET_COUNT) s->preset = (uint8_t)v;
    }
    if (doc["pressure_unit"].is<int>()) {
        int v = doc["pressure_unit"].as<int>();
        if (v >= 0 && v < (int)DPM_UNIT_COUNT) s->pressure_unit = (uint8_t)v;
    }
    if (doc["secondary_unit"].is<int>()) {
        int v = doc["secondary_unit"].as<int>();
        if (v >= 0 && v < (int)DPM_UNIT_COUNT) s->secondary_unit = (uint8_t)v;
    }
    if (doc["temp_unit_f"].is<bool>()) s->temp_unit_f = doc["temp_unit_f"].as<bool>();
    if (doc["range_index"].is<int>()) {
        int v = doc["range_index"].as<int>();
        if (v >= 0 && v < (int)DPM_NUM_RANGES) s->range_index = (uint8_t)v;
    }
    if (doc["auto_range"].is<bool>()) s->auto_range = doc["auto_range"].as<bool>();
    fic_json_clamp_float(doc, "ema_tau_s", &s->ema_tau_s, 0.0f, 10.0f);
    if (doc["sample_rate_hz"].is<int>()) {
        int v = doc["sample_rate_hz"].as<int>();
        if (v == 10 || v == 20 || v == 50) s->sample_rate_hz = (uint8_t)v;
    }
    if (doc["sdp_mode"].is<int>()) {
        int v = doc["sdp_mode"].as<int>();
        if (v >= 0 && v <= 2) s->sdp_mode = (uint8_t)v;
    }
    if (doc["persist_zero"].is<bool>()) s->persist_zero = doc["persist_zero"].as<bool>();
    if (s->persist_zero) {
        fic_json_clamp_float(doc, "zero_offset_pa", &s->zero_offset_pa, -250.0f, 250.0f);
    } else {
        s->zero_offset_pa = 0.0f;
    }
    if (doc["alarm_enabled"].is<bool>()) s->alarm_enabled = doc["alarm_enabled"].as<bool>();
    fic_json_clamp_float(doc, "alarm_low_pa", &s->alarm_low_pa, -500.0f, 500.0f);
    fic_json_clamp_float(doc, "alarm_high_pa", &s->alarm_high_pa, -500.0f, 500.0f);
    fic_json_clamp_float(doc, "pitot_k_factor", &s->pitot_k_factor, 0.50f, 1.50f);
    fic_json_clamp_float(doc, "duct_area_cm2", &s->duct_area_cm2, 1.0f, 50000.0f);
    if (doc["flow_metric"].is<bool>()) s->flow_metric = doc["flow_metric"].as<bool>();
    fic_json_clamp_float(doc, "tilt_tare_pitch_deg", &s->tilt_tare_pitch_deg, -45.0f, 45.0f);
    fic_json_clamp_float(doc, "tilt_tare_roll_deg", &s->tilt_tare_roll_deg, -45.0f, 45.0f);
    if (doc["brightness"].is<int>()) {
        int v = doc["brightness"].as<int>();
        if (v < 10) v = 10;
        if (v > 100) v = 100;
        s->brightness = (uint8_t)v;
    }
    if (doc["dim_timeout_s"].is<int>()) {
        int v = doc["dim_timeout_s"].as<int>();
        if (v < 0) v = 0;
        if (v > 600) v = 600;
        s->dim_timeout_s = (uint16_t)v;
    }
    if (doc["buzzer_click"].is<bool>()) s->buzzer_click = doc["buzzer_click"].as<bool>();
    if (doc["buzzer_alarm"].is<bool>()) s->buzzer_alarm = doc["buzzer_alarm"].as<bool>();
    fic_json_clamp_float(doc, "bat_cal_factor", &s->bat_cal_factor, 0.70f, 1.30f);
    if (doc["bat_capacity_mah"].is<int>()) {
        int v = doc["bat_capacity_mah"].as<int>();
        if (v >= 200 && v <= 20000) s->bat_capacity_mah = (uint16_t)v;
    }
    const char *tz_off_keys[] = { "minutesOffsetToUTC", "offsetToUTCminutes", "utc_offset_min" };
    for (size_t i = 0U; i < 3U; i++) {
        if (doc[tz_off_keys[i]].is<int>()) {
            int v = doc[tz_off_keys[i]].as<int>();
            if (v >= -720 && v <= 840) {
                s->utc_offset_min = (int16_t)v;
                break;
            }
        }
    }
    const char *tz_lbl_keys[] = { "timezone_label", "timezonelabel" };
    const char *tz_lbl = fic_json_pick_first_str(doc, tz_lbl_keys, 2U);
    if (tz_lbl != NULL && tz_lbl[0] != '\0') {
        copy_str_safe(s->timezone_label, sizeof(s->timezone_label), tz_lbl);
    }
    if (doc["dst_enabled"].is<bool>()) s->dst_enabled = doc["dst_enabled"].as<bool>();
    if (doc["remote_cmd_enabled"].is<bool>()) s->remote_cmd_enabled = doc["remote_cmd_enabled"].as<bool>();
    if (doc["remote_cmd_token"].is<const char *>()) {
        copy_str_safe(s->remote_cmd_token, sizeof(s->remote_cmd_token), doc["remote_cmd_token"].as<const char *>());
    }
    if (doc["log_mode"].is<int>()) {
        int v = doc["log_mode"].as<int>();
        if (v >= 0 && v < (int)DPM_LOG_MODE_COUNT) s->log_mode = (uint8_t)v;
    }
    if (doc["log_rate_hz"].is<int>()) {
        int v = doc["log_rate_hz"].as<int>();
        if (v == 1 || v == 2 || v == 5 || v == 10 || v == 20 || v == 50) {
            s->log_rate_hz = (uint8_t)v;
        }
    }
    if (doc["auto_log_boot"].is<bool>()) s->auto_log_boot = doc["auto_log_boot"].as<bool>();
    if (doc["serial_log_enabled"].is<bool>()) s->serial_log_enabled = doc["serial_log_enabled"].as<bool>();
    if (doc["active_tag_idx"].is<int>()) {
        int v = doc["active_tag_idx"].as<int>();
        if (v >= 0 && v < (int)DPM_NUM_TAGS_PER_PRESET) s->active_tag_idx = (uint8_t)v;
    }
    if (doc["as7341_led_enabled"].is<bool>()) s->as7341_led_enabled = doc["as7341_led_enabled"].as<bool>();

    const char *ssid_keys[] = { "wifi_ssid", "ssid" };
    const char *pass_keys[] = { "wifi_password", "password" };
    const char *w_ssid = fic_json_pick_first_str(doc, ssid_keys, 2U);
    const char *w_pass = fic_json_pick_first_str(doc, pass_keys, 2U);
    if (w_ssid != NULL && !fic_json_is_placeholder_ssid(w_ssid)) {
        copy_str_safe(s->wifi_ssid, sizeof(s->wifi_ssid), w_ssid);
    }
    if (w_pass != NULL) {
        copy_str_safe(s->wifi_password, sizeof(s->wifi_password), w_pass);
    }
    if (doc["ap_ssid"].is<const char *>()) {
        const char *ap = doc["ap_ssid"].as<const char *>();
        if (ap && ap[0] != '\0') copy_str_safe(s->ap_ssid, sizeof(s->ap_ssid), ap);
    }
    if (doc["ap_password"].is<const char *>()) {
        copy_str_safe(s->ap_password, sizeof(s->ap_password), doc["ap_password"].as<const char *>());
    }
    s->schema_version = DPM_SETTINGS_SCHEMA_VERSION;
}

static String serialize_settings(const DpmSettings_t &s)
{
    JsonDocument doc;
    doc["schema_version"] = s.schema_version;
    doc["preset"] = s.preset;
    doc["pressure_unit"] = s.pressure_unit;
    doc["secondary_unit"] = s.secondary_unit;
    doc["temp_unit_f"] = s.temp_unit_f;
    doc["range_index"] = s.range_index;
    doc["auto_range"] = s.auto_range;
    doc["ema_tau_s"] = s.ema_tau_s;
    doc["sample_rate_hz"] = s.sample_rate_hz;
    doc["sdp_mode"] = s.sdp_mode;
    doc["zero_offset_pa"] = s.persist_zero ? s.zero_offset_pa : 0.0f;
    doc["persist_zero"] = s.persist_zero;
    doc["alarm_enabled"] = s.alarm_enabled;
    doc["alarm_low_pa"] = s.alarm_low_pa;
    doc["alarm_high_pa"] = s.alarm_high_pa;
    doc["pitot_k_factor"] = s.pitot_k_factor;
    doc["duct_area_cm2"] = s.duct_area_cm2;
    doc["flow_metric"] = s.flow_metric;
    doc["tilt_tare_pitch_deg"] = s.tilt_tare_pitch_deg;
    doc["tilt_tare_roll_deg"] = s.tilt_tare_roll_deg;
    doc["brightness"] = s.brightness;
    doc["dim_timeout_s"] = s.dim_timeout_s;
    doc["buzzer_click"] = s.buzzer_click;
    doc["buzzer_alarm"] = s.buzzer_alarm;
    doc["bat_cal_factor"] = s.bat_cal_factor;
    doc["bat_capacity_mah"] = s.bat_capacity_mah;
    doc["minutesOffsetToUTC"] = s.utc_offset_min;
    doc["timezone_label"] = s.timezone_label;
    doc["dst_enabled"] = s.dst_enabled;
    doc["log_mode"] = s.log_mode;
    doc["log_rate_hz"] = s.log_rate_hz;
    doc["auto_log_boot"] = s.auto_log_boot;
    doc["serial_log_enabled"] = s.serial_log_enabled;
    doc["active_tag_idx"] = s.active_tag_idx;
    doc["as7341_led_enabled"] = s.as7341_led_enabled;
    doc["remote_cmd_enabled"] = s.remote_cmd_enabled;
    doc["remote_cmd_token"] = s.remote_cmd_token;
    doc["wifi_ssid"] = s.wifi_ssid;
    doc["wifi_password"] = s.wifi_password;
    doc["ap_ssid"] = s.ap_ssid;
    doc["ap_password"] = s.ap_password;

    String out;
    serializeJsonPretty(doc, out);
    out += "\n";
    return out;
}

extern "C" bool dpm_settings_load(void)
{
    dpm_settings_init_mutex();
    DpmSettings_t tmp;
    dpm_settings_set_defaults(&tmp);

    bool loaded = false;
    const char *src_name = "DEFAULTS";
    JsonDocument doc;

    if (g_dpm_fs_mux && xSemaphoreTake(g_dpm_fs_mux, pdMS_TO_TICKS(2000)) == pdTRUE) {
        if (dpm_storage_is_sd_mounted() &&
            fic_json_load_with_recovery(SD_MMC, DPM_SETTINGS_PATH, DPM_SETTINGS_BAK_PATH,
                                        DPM_SETTINGS_TMP_PATH, doc, dpm_log_printf)) {
            loaded = true;
            src_name = "SD_MMC";
        } else if (dpm_storage_is_ffat_mounted() &&
                   fic_json_load_with_recovery(FFat, DPM_SETTINGS_PATH, DPM_SETTINGS_BAK_PATH,
                                               DPM_SETTINGS_TMP_PATH, doc, dpm_log_printf)) {
            loaded = true;
            src_name = "FFat";
        }
        xSemaphoreGive(g_dpm_fs_mux);
    }

    if (loaded) {
        parse_doc_into_settings(doc, &tmp);
    }

    dpm_settings_lock(0);
    g_dpm_settings = tmp;
    dpm_settings_unlock();

    dpm_log_printf("[CFG] Loaded settings from %s (schema v%u, preset=%s, unit=%s, bri=%u%%)\n",
                   src_name,
                   (unsigned)tmp.schema_version,
                   dpm_math_get_preset(tmp.preset)->short_name,
                   dpm_math_unit_label(tmp.pressure_unit),
                   (unsigned)tmp.brightness);
    return loaded;
}

extern "C" bool dpm_settings_save_now(void)
{
    DpmSettings_t copy;
    dpm_settings_lock(0);
    copy = g_dpm_settings;
    dpm_settings_unlock();

    String payload = serialize_settings(copy);
    bool ok_sd = false;
    bool ok_ffat = false;

    if (g_dpm_fs_mux && xSemaphoreTake(g_dpm_fs_mux, pdMS_TO_TICKS(3000)) == pdTRUE) {
        if (dpm_storage_is_sd_mounted()) {
            ok_sd = fic_json_write_atomic(SD_MMC, DPM_SETTINGS_PATH, DPM_SETTINGS_BAK_PATH,
                                          DPM_SETTINGS_TMP_PATH, payload, dpm_log_printf);
        }
        if (!ok_sd && dpm_storage_is_ffat_mounted()) {
            ok_ffat = fic_json_write_atomic(FFat, DPM_SETTINGS_PATH, DPM_SETTINGS_BAK_PATH,
                                            DPM_SETTINGS_TMP_PATH, payload, dpm_log_printf);
        }
        xSemaphoreGive(g_dpm_fs_mux);
    }
    if (ok_ffat) {
        dpm_storage_mark_ffat_space_dirty();
        display_28b_restart_rgb();
    }

    bool ok = ok_sd || ok_ffat;
    dpm_log_printf("[CFG] Save %s (SD=%s, FFat=%s, %u B)\n",
                   ok ? "OK" : "FAIL",
                   ok_sd ? "OK" : (dpm_storage_is_sd_mounted() ? "ERR" : "N/A"),
                   ok_ffat ? "OK" : (dpm_storage_is_ffat_mounted() ? "ERR" : "N/A"),
                   (unsigned)payload.length());
    return ok;
}

extern "C" void dpm_settings_poll_debounced_save(void)
{
    if (!s_settings_dirty) return;
    const uint32_t now = millis();
    const int32_t elapsed = (int32_t)(now - s_last_change_ms);
    if (elapsed < (int32_t)DPM_SETTINGS_DEBOUNCE_MS) return;

    s_settings_dirty = false;
    dpm_settings_save_now();
}

extern "C" bool dpm_settings_get_wifi_creds(char *ssid_out, size_t ssid_sz, char *pass_out, size_t pass_sz)
{
    dpm_settings_lock(0);
    bool has = (g_dpm_settings.wifi_ssid[0] != '\0');
    copy_str_safe(ssid_out, ssid_sz, g_dpm_settings.wifi_ssid);
    copy_str_safe(pass_out, pass_sz, g_dpm_settings.wifi_password);
    dpm_settings_unlock();
    return has;
}

extern "C" bool dpm_settings_get_ap_creds(char *ssid_out, size_t ssid_sz, char *pass_out, size_t pass_sz)
{
    dpm_settings_lock(0);
    copy_str_safe(ssid_out, ssid_sz,
                  (g_dpm_settings.ap_ssid[0] != '\0') ? g_dpm_settings.ap_ssid : DPM_DEFAULT_AP_SSID);
    copy_str_safe(pass_out, pass_sz, g_dpm_settings.ap_password);
    dpm_settings_unlock();
    return true;
}

extern "C" bool dpm_settings_is_remote_cmd_enabled(void)
{
    dpm_settings_lock(0);
    bool en = g_dpm_settings.remote_cmd_enabled;
    dpm_settings_unlock();
    return en;
}

extern "C" bool dpm_settings_get_remote_cmd_token(char *token_out, size_t token_sz)
{
    dpm_settings_lock(0);
    copy_str_safe(token_out, token_sz, g_dpm_settings.remote_cmd_token);
    bool has = (g_dpm_settings.remote_cmd_token[0] != '\0');
    dpm_settings_unlock();
    return has;
}

extern "C" int16_t dpm_settings_get_effective_utc_offset_min(void)
{
    dpm_settings_lock(0);
    int16_t off = g_dpm_settings.utc_offset_min;
    if (g_dpm_settings.dst_enabled) {
        off = (int16_t)(off + 60);
    }
    dpm_settings_unlock();
    return off;
}
