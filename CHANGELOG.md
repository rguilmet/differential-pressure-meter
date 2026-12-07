# Changelog

All notable changes to `Differential_Pressure_Meter` are documented in this file.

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
