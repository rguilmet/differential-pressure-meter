#ifndef DPM_SETTINGS_MANAGER_H
#define DPM_SETTINGS_MANAGER_H

#include <stdbool.h>
#include <stdint.h>
#include "../dpm_api.h"

#ifdef __cplusplus
extern "C" {
#endif

void dpm_settings_init_mutex(void);
void dpm_settings_set_defaults(DpmSettings_t *s);
void dpm_settings_apply_preset_fields(DpmSettings_t *s, uint8_t preset_idx);

// Load settings from SD_MMC (preferred) or FFat fallback using atomic recovery
bool dpm_settings_load(void);

// Atomic write (.tmp -> read-back verify -> .bak -> rename) - call ONLY from Priority-1 loop()!
bool dpm_settings_save_now(void);

// Call on Priority-1 loop(): saves after DPM_SETTINGS_DEBOUNCE_MS quiet window
void dpm_settings_poll_debounced_save(void);

// Portal credential & remote-control callbacks for fic_web_portal
bool dpm_settings_get_wifi_creds(char *ssid_out, size_t ssid_sz, char *pass_out, size_t pass_sz);
bool dpm_settings_get_ap_creds(char *ssid_out, size_t ssid_sz, char *pass_out, size_t pass_sz);
bool dpm_settings_is_remote_cmd_enabled(void);
bool dpm_settings_get_remote_cmd_token(char *token_out, size_t token_sz);
int16_t dpm_settings_get_effective_utc_offset_min(void);

#ifdef __cplusplus
}
#endif

#endif // DPM_SETTINGS_MANAGER_H
