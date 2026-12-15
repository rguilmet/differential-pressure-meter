# Changelog

All notable changes to `Differential_Pressure_Meter` are documented in this file.

## [v0.3.2] - 2026-12-14
### Changed & Added
- **Extracted `src/diag/` Module (`src/diag/dpm_diag.h`, `src/diag/dpm_diag.cpp`, `Differential_Pressure_Meter.ino`, `src/dpm_api.h`):**
  - Moved `run_screenshot_capture`, `dpm_health_ext_json`, `dpm_tasks_hwm_cb`, `dpm_list_dir_cb`, all `13` custom `fic_cmd_router` CLI handlers (`kDpmExtCmds`), and all `13` virtual UI actions (`kDpmUiActions`) out of `Differential_Pressure_Meter.ino` into `src/diag/dpm_diag.{h,cpp}`, wiring `dpm_diag_init_router(s_sensor_task_h, s_uifeed_task_h)` immediately after task creation so valid task handles are registered for `STACK`/`STATUS`.
- **Canonical Template & Security Alignment (`docs/project_retrospective.md`, `examples/settings.sample.json`, `scripts/`):**
  - Authored [`docs/project_retrospective.md`](docs/project_retrospective.md) capturing Waveshare 2.8B hardware, I2C0 async polling, RGB GDMA/FFat, and `Field_Instrument_Core` convergence lessons.
  - Added [`examples/settings.sample.json`](examples/settings.sample.json) and synced canonical `scripts/check_secrets.py` (`v1.2.0`) and `scripts/install_git_hooks.py` (`v1.2.0`).

## [v0.3.1] - 2026-12-14
### Fixed & Added
- **Opt-In Persistent SD Diagnostic Session Logging (`Differential_Pressure_Meter.ino`, `user_config.h`):**
  - Gated boot `fic_log_ctrl_activate_sd(DPM_LOGS_DIR)` on persisted `g_dpm_settings.serial_log_enabled` (default `false` in `/settings.json`), preventing `/logs/session_*.txt` from growing continuously when powered on with `SER LOG: OFF`.
  - Added `SERLOG` virtual UI action (`UI ACT SERLOG`) toggling `serial_log_enabled` through `dpm_request_toggle_serial_log()` and synced live SD session logging on `settings.json` portal upload.

### Verified
- `ci_compile_all.ps1 -Target Dpm -Jobs 1`: `0` warnings (`1,843,086 B` / `58%` Flash, `58,472 B` / `17%` static `DRAM0`), exported `Differential_Pressure_Meter.ino.bin` (`1,843,232 B`, `[APP=DPM BOARD=ws28b FW=0.3.1]`, SHA-256 `fd9ff43d4218634b81d39a00d97dc6dab14e88f7a775d1138fd49f911ec29a80`).
- Live `COM5`: Verified `sd_log: false` default (`boot_n=19`), `UI ACT SERLOG` -> `sd_log: true` persisted across `REBOOT` (`/logs/session_20261214_212552.txt`), and `UI ACT SERLOG` -> `sd_log: false` persisted across `REBOOT` (`[PASS] Health thresholds clean`).

## [v0.3.0] - 2026-12-14
### Added
- **Web Portal v2 Offline SPA, `http://dpm.local/` mDNS & Dual-Layer Wi-Fi OTA (`Field_Instrument_Core >= v1.4.0`, [`Differential_Pressure_Meter.ino`](Differential_Pressure_Meter.ino)):**
  - Embedded `FIC_DEFINE_OTA_TAG(DPM_APP_ID, "ws28b", DPM_FW_SEMVER)` in flash `.rodata`/`.ctors` (`0 B` static `DRAM0`) and wired `mdns_hostname = "dpm"`, `app_id = DPM_APP_ID`, `board_id = "ws28b"`, and `ota_enabled = true` into `configure_web_portal()`.
  - Enables the 4-tab zero-CDN Web Portal v2 SPA (`Files`, `Diagnostics`, `Live Logs`, `Remote Console`), checkbox batch delete with `settings.json` guard and active-log `409` protection, `GET /api/info`, `GET /api/logs`, and browser / [`fic_ota_push.py`](../libraries/Field_Instrument_Core/extras/tools/fic_ota_push.py) streaming `POST /api/ota`.

### Changed
- **Shared eFuse-Calibrated Battery ADC Helper (`src/dpm_sensors/dpm_sensors.cpp`):** Delegated `dpm_sensors_battery_sample()` to `fic_battery_adc_sample()` while preserving Waveshare 2.8B RGB backlight + Wi-Fi load modeling and persisted calibration/capacity settings.
- **`FICLOG L1` `.txt` Log Format (`Field_Instrument_Core >= v1.4.0`):** Recompiling against `FIC v1.4.0` writes `/logs/session_YYYYMMDD_HHMMSS.txt` and `/logs/lifecycle.txt` for direct mobile/browser access.

### Verified
- `ci_compile_all.ps1 -Target Dpm -Jobs 1`: `0` warnings (`1,842,962 B` / `58%` Flash, `58,472 B` / `17%` static `DRAM0`), exported `Differential_Pressure_Meter.ino.bin` (`1,843,104 B`, `[APP=DPM BOARD=ws28b FW=0.3.0]`, SHA-256 `e08f340b9fc38118a338ffe37cd733915cb6c17233dfcc03b642ede33765fd54`).
- Live `COM5` & `http://dpm.local/`: `VER` (`fw=0.3.0`, `fic=1.4.0`), `STATUS` (`BAT=4.104..4.119 V (94-95%)`), `DRAM0` free `117,368 B` idle / `64,784..66,716 B` with `WIFI=1`, `/logs/session_20261209_143125.txt` + `/logs/lifecycle.txt` active, `/api/info` (`ota_ready=true`), `/api/health`, `/api/logs`, and `/api/files`. *(Note: observed a pre-existing ESP-IDF `i2c_isr_receive_handler` Core 1 panic after `RGB_HEAL` / `I2C0 err=0x103` during `WIFI OFF` teardown, logged for follow-up investigation.)*

## [v0.2.2] - 2026-12-13
### Changed
- **VFS-Mount-Safe SD Free-Space Queries (`Field_Instrument_Core >= v1.3.2`, [`src/storage/dpm_storage.cpp`](src/storage/dpm_storage.cpp)):** Replaced `SD_MMC.totalBytes()` / `SD_MMC.usedBytes()` in `query_fs_free_kb()`, `query_sd_free_mb()`, and `refresh_space_cache_locked()` with `fic_fs_get_space_bytes("/sdcard", ...)`, removing dependence on `SD_MMC` vs. `FFat` mount order (`"0:"`).

## [v0.2.1] - 2026-12-08
### Fixed
- **Zero-Stack Wi-Fi Event Logging & Live Phase/Tile Forensics (`Field_Instrument_Core v1.3.1`, `Differential_Pressure_Meter.ino`):**
  - Updated `dpm_log_printf()` to forward directly to `fic_log_ctrl_vwrite_raw()` (removing the `320 B` stack allocation on top of Core's PSRAM scratch logging refactor), eliminating the `arduino_events` task stack canary panic (`Stack canary watchpoint triggered`) when starting the Wi-Fi portal (`START PORTAL` / `WIFI`).
  - Wired `fic_device_life_note_phase("RUN" / "WIFI")` and `fic_device_life_note_tile()` updates into `setup()`, `loop()`, and `ui_feed_task()` for accurate crash-breadcrumb attribution.

## [v0.2.0] - 2026-12-08
### Added
- **Generalized Observability, `FICLOG L1` & Remote-Control Pilot (`Field_Instrument_Core v1.3.0`):**
  - Migrated early-boot, serial, and MicroSD diagnostic logging onto `fic_log_ctrl` with strict UTC timestamps (`BOOT+...` / `utcOff=UNK` pre-sync -> `HDR BOOT_SYNC` anchor -> ISO-8601 UTC + explicit `minutesOffsetToUTC` field), 10-field `|` -> `;` -> `,` `FICLOG L1` records, `32 KB` PSRAM history ring (`LOGDUMP`), permanent `/logs/lifecycle.log`, `2 MB x 20` SD rotation + `< 64 MB` space guard, and automatic secret redaction (`***`).
  - Integrated `fic_device_life` (read-only factory ESP32 eFuse MAC `device_id`, wear-leveled `NVS` ledger, zero-Flash `RTC_NOINIT_ATTR` crash breadcrumb during live RGB scanout, automatic firmware-upgrade & `I2C0` hardware-presence genealogy).
  - Replaced `Differential_Pressure_Meter.ino`'s standalone CLI with `fic_cmd_router` (`HELP`, `PING`, `VER`, `HEALTH` JSON, `LIFE`, `STACK`, `I2C`, `LOGCFG`, `LOGDUMP`, `UI LIST/TILE/ACT/TAP/SWIPE`, `SHOT`, `LS`, `REBOOT` + DPM `STATUS`, `SCAN`, `ZERO`, `RST`, `LOG`, `SNAP`, `WIFI`, `SETTIME`, `TOUCH`, `PCLK`, `RGBRST`, `FBCHK`, `TILE`), `60 s` Welford `FicStatAgg_t` `AGG` KPI summaries, and virtual touch injection into `display_28b.cpp`'s `lvgl_touch_read_cb()`.
  - Added `settings.json`-gated HTTP remote control (`/api/health` & `/api/cmd`, disabled by default via `"remote_cmd_enabled": false`, optional `"remote_cmd_token"`) paired with a **magenta (`#E040FB`) `REM` status-bar pill** (flashing on incoming commands) and a **`2 px` magenta perimeter border**.
  - Aligned `settings.json` timezone keys cleanly to canonical `"minutesOffsetToUTC"` + `"timezone_label"` (preserving read compatibility for `"offsetToUTCminutes"` / `"utc_offset_min"`).
- **UI Polish -- Visual Scroll Indicators:**
  - Attached non-clickable `<` / `>` edge scroll chevrons (`fic_ui_attach_scroll_indicators()`) across all 5 horizontally scrollable button bars (`tile_meter`, `tile_chart`, `tile_stats`, `tile_logging`, `tile_settings`).

## [v0.1.6] - 2026-12-07
### Fixed
- **Jump-Free `16`-Line Bounce Buffer + Hardware VSYNC Phase-Guard (`user_config.h`, `src/display_28b/display_28b.{h,cpp}`, `Differential_Pressure_Meter.ino`):**
  - Restored `DPM_RGB_BOUNCE_LINES = 16U` (`7,680 px`, `760 us` ISR deadline @ `12.0 MHz` / `31.0 Hz`, `~131.5 KB` free `DRAM0` / `86 KB` largest block) on Core `1`, eliminating the periodic left-shift horizontal jumps caused by CPU-vs-EDMA PSRAM contention in bounce-off mode.
  - Added an IRAM-safe `on_frame_buf_complete` + `on_vsync` phase-lock watchdog that tracks the microsecond phase delta between the final bounce chunk (`bb_fb_index` reset) and hardware `VSYNC`, automatically queuing `esp_lcd_rgb_panel_restart()` within 2 frames (`~65 ms`) if a slip ever occurs, and reporting `[RGB] vsync=... bb_fin=... dt=... us (base=... us) heals=...` in `STATUS`.
  - Verified live on `COM5`: `vsync=58->236`, `bb_fin=58->236`, `dt=2241..2249 us` (`base=2250 us`, `<= 9 us` jitter), `heals=0`, `I2C0_err=0`, and `SD_MMC` BMP save in `1,467 ms`.

## [v0.1.5] - 2026-12-07
### Fixed
- **Direct Octal PSRAM EDMA + Hardware VSYNC Row-0 Lock (`user_config.h`, `src/display_28b/display_28b.{h,cpp}`, `Differential_Pressure_Meter.ino`):**
  - Eliminated permanent top-to-bottom vertical screen wrapping by setting `DPM_RGB_BOUNCE_LINES = 0U` (`bounce_buffer_size_px = 0`, `dma_burst_size = 64` at `12.0 MHz` / `31.0 Hz`), removing the `~992 ISR/s` software `bb_fb_index` bounce-buffer phase counter that slipped out of sync with `VSYNC` on missed interrupts.
  - Enabled hardware `CONFIG_LCD_RGB_RESTART_IN_VSYNC=1` descriptor reset directly on every `VSYNC`, registered `rgb_on_vsync_cb` telemetry (`vsync=` in `STATUS`), queued `display_28b_restart_rgb()` across Wi-Fi portal start/stop transitions, and added `RGBRST` CLI command.
  - Recovered `+36.3 KB` internal `DRAM0` (`161,012 B` free, `114,676 B` largest contiguous block on `COM5`) for Wi-Fi portal stability; verified `30.8 Hz` live VSYNC rate and `1,460 ms` (`921,654 B`) `SD_MMC` screenshot save with `I2C0_err=0`.

## [v0.1.4] - 2026-12-07
### Fixed
- **Zero-Wrap Core 0 RGB GDMA & `12 MHz` Scanout (`boards/waveshare_s3_28b.h`, `user_config.h`, `src/display_28b/display_28b.cpp`, `src/ui/dpm_ui_core.cpp`):**
  - Pinned `esp_lcd_new_rgb_panel()` / `esp_lcd_panel_init()` to Core `0` (`FIC_CORE_ACQ`), isolating the RGB bounce-buffer GDMA ISR from Core `1` LVGL rendering and Flash/SD I/O.
  - Lowered `DPM_RGB_PCLK_HZ` to `12.0 MHz` (`PLL240M / 20`, `31.0 Hz`) with `20`-line bounce buffers (`9,600 px`, `950 us` ISR margin) and switched tile navigation (`< Prev` / `Next >` / Home) to instant `LV_ANIM_OFF` switches.
- **`FFat` BMP Screenshot TWDT & Display Stability (`Field_Instrument_Core` `fic_screenshot.cpp`, `Differential_Pressure_Meter.ino`):**
  - Added `vTaskDelay(pdMS_TO_TICKS(1))` between every BMP chunk write in `fic_screenshot_save_bmp()` so `921,654 B` internal SPI Flash (`FFat`) captures never trip the FreeRTOS Task Watchdog.
  - Added immediate click-beep confirmation on BOOT-button (`GPIO 0 >= 1.5 s`) or `SHOT` trigger, clean backlight blanking + `display_28b_restart_rgb()` resync around `FFat` captures, and `esp_reset_reason()` logging at boot. Verified live on `COM5` (`921654 bytes verified, 20308 ms`, zero reset).
- **Quiet `I2C0` GT911 Polling (`src/display_28b/display_28b.cpp`):**
  - Replaced high-rate `GPIO 16` `CHANGE` interrupt hammering with clean `30 ms` (`33 Hz`) polling, added `50 us` settle between register pointer TX and data RX, and suppressed idle `0x814E = 0x00` writes when `status == 0x00` (eliminating `I2C0_err` / `err=0x103` stalls -> `I2C0_err=0`).
- **Task Stack & Flash Longevity Hardening (`user_config.h`, `src/ui/tile_meter.cpp`, `src/settings_manager/settings_manager.cpp`, `Differential_Pressure_Meter.ino`):**
  - Moved the `1,200 B` sparkline history copy in `tile_meter_update()` to PSRAM, raised `DpmSensors` & `DpmUiFeed` stacks to `6,144 B`, added `[STACK] HWM` telemetry to `STATUS`, and skipped redundant `FFat` settings writes when `SD_MMC` is mounted.

## [v0.1.3] - 2026-12-07
### Fixed
- **RGB LCD Anti-Underrun Timing & Zero-Wrap `FFat` Isolation (`boards/waveshare_s3_28b.h`, `user_config.h`, `src/display_28b/display_28b.cpp`, `src/storage/dpm_storage.cpp`, `src/settings_manager/settings_manager.cpp`, `Differential_Pressure_Meter.ino`):**
  - Switched `DPM_RGB_PCLK_HZ` to `15.0 MHz` (`LCD_CLK_SRC_PLL240M / 16`, `35.1 Hz`) with Waveshare Arduino's wide blanking porches (`HPW=10, HBP=70, HFP=60, VPW=10, VBP=20, VFP=20`) and conservative `4 MHz` `ST7701S` SPI init, increasing GDMA bounce-buffer ISR margin by `1.72x` (`661 us`) on prebuilt Arduino-ESP32 `3.3.12`.
  - Stopped periodic background `FFat` SPI Flash writes/queries (`serial_log_enabled` defaults `false`, continuous serial file logging skips `FFat` unless a MicroSD card is mounted, and `FFat.freeBytes()` only queries when dirty) that froze PSRAM cache during RGB scanout.
  - Added `display_28b_restart_rgb()` (`esp_lcd_rgb_panel_restart`) after `FFat` mount/settings/snapshot/screenshot writes so GDMA always resyncs cleanly to row `0`.
- **GT911 Capacitive Touch Communication & Reset Fix (`src/display_28b/display_28b.cpp`):**
  - Switched `gt911_read_reg()` from Repeated-START (`i2c_master_transmit_receive`) to explicit `STOP + START` (`i2c_master_transmit` + `i2c_master_receive` under `fic_i2c_lock(50)`), matching Waveshare's `Wire.endTransmission(true)` protocol and resolving `0x8048`/`0x8146` `0x0` resolution reads (`cfg=480x640, live=480x640, cfg_ver=93, int_mode=1`).
  - Matched Waveshare's `200 ms` `TP_RST` HIGH + `TP_INT` HIGH release sequence, switched interrupt attachment to `CHANGE` + `25 ms` polling + unconditional `0x814E` clearing and `120 ms` stuck-press release timeout.
- **Display & Touch CLI Diagnostics (`Differential_Pressure_Meter.ino`, `src/display_28b/display_28b.{h,cpp}`):** Added `TOUCH`, `TOUCH DBG`, `PCLK <MHz>`, and `FBCHK <y0> <y1>` commands (verified clean row separation in `s_panel_fb0` on `COM5`).

## [v0.1.2] - 2026-12-07
### Fixed & Improved
- **Atomic Runtime `I2C0` Probe (`src/dpm_sensors/dpm_sensors.{h,cpp}`, `Differential_Pressure_Meter.ino`):**
  - Replaced full `0x08..0x77` bus sweep during runtime `SCAN` (which triggered ESP-IDF v5 `i2c_master_probe` NACK/timeout contention and false ACKs with live `GT911`/`QMI8658` polling) with `dpm_sensors_log_known_i2c0_probe()` holding `fic_i2c_lock(500)` over `{0x10, 0x20, 0x25, 0x39, 0x51, 0x5D, 0x6B}` after `sdp810_stop()`, verifying exact `5 devices` in `165 ms` with `I2C0_err=0`.
  - Added a `5 ms` yield after `dpm_sensors_rtc_set_local()` in `sensor_task()` before resuming `QMI8658C` reads.
- **Screenshot Throughput & Documentation (`Field_Instrument_Core` `fic_screenshot.cpp`, `README.md`, `CHANGELOG.md`):**
  - Updated `fic_screenshot_save_bmp()` to allocate an 8-row internal DMA chunk buffer (`~11.5 KB` transient) for faster `FFat`/`SD_MMC` BMP writes, verified `921,654 B` on `COM5`.

## [v0.1.1] - 2026-12-07
### Fixed & Changed
- **Flicker-Free ST7701S RGB Timing & Low-Overhead Backlight (`boards/waveshare_s3_28b.h`, `user_config.h`, `src/display_28b/display_28b.cpp`, `Differential_Pressure_Meter.ino`):**
  - Updated Waveshare 2.8B RGB porches to ESP-IDF verified tight values (`HPW=8, HBP=10, HFP=50, VPW=2, VBP=18, VFP=8`) with `LCD_CLK_SRC_DEFAULT` (`54.6 Hz` @ `20 MHz`), `16`-line bounce buffer (`7,680 px`), single `15 KB` internal SRAM LVGL partial draw buffer, Waveshare's trailing ST7701S wake sequence, and `20 kHz` 10-bit LEDC backlight PWM.
  - Enabled LVGL v9 native dark theme (`lv_theme_default_init(..., true)`).
- **286 DPI Dark UI, Rover Bottom Nav & Zero-Idle Redraws (`src/ui/*`):**
  - Switched palette to the neutral charcoal `RTK_Rover` / `Magnetic_Field_Scanner` dark theme (`#121417` bg, `#181C22` status bar, `#1E2229` nav bar, `#00D8FF` cyan accent).
  - Replaced all microscopic `12`/`14` px fonts across all 7 tiles and status bar with `16`/`24`/`36`/`48` px Montserrat fonts (`0` small fonts remaining).
  - Replaced overflowing 7-pill nav bar with `RTK_Rover`-style `< Prev | Title | Next >` persistent bottom bar (`480x60`) and added a horizontally scrollable `110x50 px` button bar on `Tile 0: Meter`.
  - Added change-detecting text/color setters and gauge/chart/bubble dirty checks, eliminating Core 1 starvation (`STATUS` latency reduced to `45 ms`).
- **Thread-Safe Buzzer & Extended CLI (`src/dpm_audio/dpm_audio.cpp`, `src/sdp810_driver/*`, `Differential_Pressure_Meter.ino`):**
  - Serialized `TCA9554PWR` buzzer pulses under `fic_i2c_lock(50)`, capped RTC valid year at `2049` to flag legacy `+30 yr` clocks, and added `SETTIME YYYY-MM-DD HH:MM:SS` and `LS` CLI commands.

## [v0.1.0] - 2026-12-06
### Added
- **Clean-Slate Instrument Architecture (`Differential_Pressure_Meter.ino`, `user_config.h`, `src/*`):**
  - Rebuilt standalone instrument firmware targeting Waveshare `ESP32-S3-Touch-LCD-2.8B` (`480x640` portrait, USB down, external sensor plug bottom) on top of `Field_Instrument_Core v1.2.12`.
  - Added native `fic_i2c_bsp` drivers for `SDP810-500Pa` (`0x25`), async `VEML7700` (`0x10`), and async 2-bank SMUX + flicker `AS7341` (`0x39`), plus `PCF85063` RTC, `QMI8658C` bubble level, and `GPIO 4` 3:1 divider `3000 mAh` LiPo telemetry.
  - Added PSRAM ring-buffered CSV logging (`PRESSURE`, `LIGHT`, `COMBINED`), labeled one-tap snapshots, atomic `settings.json`, `fic_web_portal` Wi-Fi portal, Python math/log tools (`scripts/`), and project documentation (`docs/`).
