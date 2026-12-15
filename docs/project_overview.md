# Project Overview -- `Differential_Pressure_Meter`

## Ecosystem Role
`Differential_Pressure_Meter` is the third instrument in the Waveshare ESP32-S3 Field Instrument family alongside `RTK_Rover` (`3.5B`) and `Magnetic_Field_Scanner` (`3.49 v3`), sharing:
- **[`Field_Instrument_Core`](https://github.com/rguilmet/field-instrument-core) (`>= v1.4.0`):** `fic_i2c_bsp` dual-bus I2C recovery, `esp_io_expander_tca9554`, `fic_qmi8658`, `fic_pcf85063`, `fic_battery_adc`, `fic_fs_manager`, `fic_ring_logger`, `fic_settings_json`, `fic_screenshot`, `fic_web_portal` (Web Portal v2 offline SPA, batch delete, `GET /api/info`, `GET /api/logs`, `GET /api/health`, `POST /api/cmd`, dual-layer `FIC_APP_TAG` streaming `POST /api/ota`, `ESPmDNS` `dpm.local`), `fic_ui_widgets`, and the generalized `diag/` platform (`fic_device_life`, `fic_log_ctrl` `.txt` logs, `fic_cmd_router`, `fic_ui_sim`, `fic_stat_agg`).
- **[`Field_Instrument_Reference`](https://github.com/rguilmet/field-instrument-reference):** Centralized third-party vendor datasheets and application notes (`ESP32-S3`, `W25Q128JVSI`, `Waveshare-ESP32-S3-Touch-LCD-2.8B`, `ST7701S`, `GT911`, `TCA9554`, `PCF85063`, `QMI8658C`, `SDP810`, `VEML7700`, `AS7341`).

## Software Module Map (`src/`)
| Module | Responsibility | Core Graduation Target |
| :--- | :--- | :--- |
| `src/dpm_api.h` | Shared enums, `DpmSettings_t`, `DpmSnapshot_t`, cross-task API | Instrument-local |
| `src/diag/` | Extracted `fic_cmd_router` CLI handlers, `HEALTH` JSON callback, virtual `UI` actions, screenshot helper | Instrument-local (`fic_cmd_router` / `fic_ui_sim`) |
| `src/display_28b/` | `ST7701S` 3-wire SPI init + `SPI2` release, `480x640` RGB565 panel, `GT911` touch, LVGL v9.6 port, lock-free FB capture | `Field_Instrument_Core v1.3.0` |
| `src/sdp810_driver/` | Native `fic_i2c_bsp` `SDP810` driver (`0x25`, CRC-8, bus hooks, dynamic scale factor, hot-plug tolerant) | `Field_Instrument_Core v1.3.0` |
| `src/optical_drivers/` | Async non-blocking `VEML7700` (`0x10`) & `AS7341` (`0x39`, 2-bank SMUX + flicker) over `fic_i2c_bsp` | `Field_Instrument_Core v1.3.0` |
| `src/dpm_sensors/` | `PCF85063` (with boot `OS` coin-cell check), `QMI8658C` tilt wrapper, shared `fic_battery_adc` LiPo telemetry wrapper (`v0.3.0`) | `Field_Instrument_Core v1.4.0` |
| `src/dpm_audio/` | Priority-4 Core 1 non-blocking `beepQueue` pulsing `TCA9554 EXIO8` active buzzer | `Field_Instrument_Core v1.3.0` |
| `src/dpm_math/` | Unit conversions, 10-step auto-range hysteresis, 5 presets, 64-bit Welford stats, Pitot flow, McCamy CCT | Instrument-local |
| `src/settings_manager/` | Atomic JSON persistence (`minutesOffsetToUTC`, `timezone_label`, `remote_cmd_enabled`, `.tmp`/verify/`.bak`/`rename`) + `5 s` debounced save | Instrument-local |
| `src/storage/` | 1-bit `SD_MMC` + `FFat` failover, `fic_log_ctrl` (`FICLOG L1`), `64 KB` PSRAM CSV ring logger, snapshots, BMP screenshot | Instrument-local |
| `src/ui/` | 7-tile `480x640` portrait LVGL v9.6 UI routed into Octal PSRAM (magenta `REM` frame + visual `<` / `>` chevrons) | Instrument-local |

## Dual-Core FreeRTOS & Memory Architecture
- **Core `0` (`FIC_CORE_ACQ`):** `DpmSensors` (`Prio 2`) + on-demand ESP32 Wi-Fi stack. All `I2C0` sensor polling is sequential inside `DpmSensors`; `VEML7700` and `AS7341` integration runs asynchronously so `85-800 ms` optical exposures never block `10-50 Hz` `SDP810` reads or `GT911` touch.
- **Core `1` (`FIC_CORE_UI`):** `DpmBuzzer` (`Prio 4`) > `DpmLvgl` (`Prio 3`) > `DpmUiFeed` (`Prio 2`) > Arduino `loop()` (`Prio 1`, sole owner of Flash/SD writes, debounced settings save, CSV/serial flush, screenshots, web portal, and USB-CDC CLI).
- **PSRAM Discipline:** Single `480x640` RGB565 framebuffer (`600 KB`), dual `480x64` LVGL draw buffers (`2 x 60 KB`), `1800`-pt 30-min rolling pressure history (`36 KB`), `64 KB` CSV ring, `32 KB` console log ring, and bulk LVGL widgets (`heap_caps_malloc_extmem_enable(64)` -> `(4096)`) all reside in Octal PSRAM. Internal DMA SRAM is reserved for RGB bounce buffers (`19.2 KB`), `SD_MMC`, `FFat`, `2`-row screenshot write buffer, and on-demand Wi-Fi.
