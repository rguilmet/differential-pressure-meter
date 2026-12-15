# Project Retrospective: Differential Pressure & Light Meter

**Document Version:** `v1.0.0`  
**Firmware Baseline:** `Differential_Pressure_Meter v0.3.2`  
**Shared Core & Ecosystem:** `Field_Instrument_Core >= v1.4.0` | `Field_Instrument_Reference` | `RTK_Rover` | `Magnetic_Field_Scanner`  
**Date:** December 14, 2026  
**Status:** Feature-Complete Architecture Aligned with Canonical Field Instrument Project Template (`v1.0`)

---

## 1. Executive Reflection

`Differential_Pressure_Meter` (`DPM-28B`) served as the third hardware platform (`Waveshare ESP32-S3-Touch-LCD-2.8B`) validating the shared **`Field_Instrument_Core`** platform alongside `RTK_Rover` (`3.5B`) and `Magnetic_Field_Scanner` (`3.49 v3`). Building a stove-draft, building-envelope, radon, Pitot-airflow, lux, and spectral instrument cleanly on top of Core's I2C recovery, RTC, IMU, battery ADC, atomic JSON, Web Portal v2, OTA, and `FICLOG L1` primitives confirmed that the shared embedded platform generalizes cleanly across display controllers (`ST7701S` RGB565 vs. `AXS15231B` QSPI) and external sensor suites.

---

## 2. Hardware, Bus & Real-Time Lessons Learned

1. **`GPIO 1` / `GPIO 2` Bus Handoff (`ST7701S` 3-Wire SPI -> 1-Bit `SD_MMC`):**
   - On the Waveshare `2.8B` board, `GPIO 1` (`SCK`) and `GPIO 2` (`MOSI`) initialize the `ST7701S` panel controller on `SPI2_HOST` and are later reused by `SD_MMC` (`CLK=2`, `CMD=1`, `D0=42`, `D3=EXIO4`). Completing panel init first, driving `EXIO3` (`LCD_CS`) `HIGH`, explicitly removing the SPI device and freeing `SPI2_HOST`, and calling `gpio_reset_pin(1/2)` before `SD_MMC.begin()` completely prevented card-mount failures and display corruption.
2. **Schematic-Verified `TCA9554` Pin Polarity (`R-02`):**
   - Checking the official Altium schematic netlist prevented configuring `TCA9554` bits `4..6` (`IMU_INT1`, `IMU_INT2`, `RTC_INT`) as push-pull outputs, preserving contention-free interrupt wiring via `exio_input_mask`.
3. **Non-Blocking Optical Integration & Graceful Hot-Plug Recovery (`I2C0`):**
   - External `VEML7700` (`0x10`) and `AS7341` (`0x39`) exposures (`25-800 ms`) execute as asynchronous state machines inside Core 0 `DpmSensors`, releasing `fic_i2c_lock()` between integration start and readout so `10-50 Hz` `SDP810` (`0x25`) sampling and `GT911` touch never stall.
   - Marking unplugged external breakouts `OFFLINE` after `5` consecutive read errors and probing silently every `5 s` via `fic_i2c_probe_optional_addr()` avoided repetitive Tier-2 `I2C0` resets that would disrupt onboard touch, IMU, and RTC slaves.
4. **`480x640` Parallel RGB GDMA Bandwidth, PSRAM & Flash-Erase Protection:**
   - All bulk UI widgets (`heap_caps_malloc_extmem_enable(64)` -> `(4096)`), the `600 KB` framebuffer, `1,800`-point pressure history (`36 KB`), `64 KB` CSV ring, and `32 KB` serial log ring live in Octal PSRAM so internal DMA SRAM stays available for `12 MHz` RGB `PCLK` + `16`-line bounce buffers, `SD_MMC`, `FFat`, and Wi-Fi.
   - Multi-second `FFat` writes and erases during fallback screenshots stall Octal PSRAM access briefly; blanking backlight PWM during fallback writes followed by VSYNC phase-guarded `display_28b_restart_rgb()` kept screen presentation clean.
5. **Zero-Stack Wi-Fi Logging & Opt-In Continuous SD Logs (`v0.2.1`, `v0.3.1`):**
   - Routing `dpm_log_printf()` through Core's PSRAM scratch buffer eliminated `arduino_events` task stack canary panics during Web Portal startup.
   - Gating continuous `/logs/session_*.txt` recording on persisted `g_dpm_settings.serial_log_enabled` (default `false`, toggled via Tile 5 `SER LOG` or `UI ACT SERLOG`) stopped unattended MicroSD log growth across bench sessions.
6. **VFS-Safe Storage Queries & `LV_USE_FLOAT = 0` Discipline (`v0.2.2`):**
   - Querying MicroSD capacity via `fic_fs_get_space_bytes("/sdcard", ...)` (`esp_vfs_fat_info`) eliminated `"0:"` FatFs mount-order dependence, while formatting all floats via C `snprintf()` avoided LVGL `%f` crash vectors.

---

## 3. Ecosystem Convergence (`v0.1.0 -> v0.3.2`)

* **`v0.1.0 - v0.2.2`:** Brought up the 7-tile charcoal UI (`16/24/36/48` Montserrat, `< Prev | Title | Next >`, horizontally scrollable action bar), 5 domain presets, Welford statistics, Pitot flow, and migrated onto `FICLOG L1`, `fic_device_life`, `fic_cmd_router`, `fic_ui_sim`, and `fic_fs_get_space_bytes`.
* **`v0.3.0 - v0.3.1`:** Added Web Portal v2 offline SPA, `http://dpm.local/` mDNS, dual-layer `FIC_APP_TAG` streaming Wi-Fi OTA, shared `fic_battery_adc`, and opt-in persistent `serial_log_enabled`.
* **`v0.3.2`:** Extracted CLI, `HEALTH`, and `UI ACT` handlers out of `Differential_Pressure_Meter.ino` into `src/diag/dpm_diag.{h,cpp}`, synced canonical `check_secrets.py v1.2.0` / `install_git_hooks.py v1.2.0`, added `examples/settings.sample.json`, and finalized alignment with the canonical Field Instrument project template.
