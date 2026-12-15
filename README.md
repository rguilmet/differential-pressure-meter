# Differential Pressure & Light Meter (`v0.3.2`)

![Version](https://img.shields.io/badge/Version-v0.3.2-blue.svg)
![Hardware](https://img.shields.io/badge/Hardware-Waveshare%20ESP32--S3--Touch--LCD--2.8B-0284c7.svg)
![Core](https://img.shields.io/badge/Field__Instrument__Core-v1.4.0-10b981.svg)
![License](https://img.shields.io/badge/License-MIT-slate.svg)

Standalone precision handheld **Differential Pressure, Air Velocity/CFM, and Ambient/Spectral Light Meter** built on the **Waveshare ESP32-S3-Touch-LCD-2.8B** (`480x640` portrait, USB port down, external `I2C0` sensor header bottom), powered by **FreeRTOS**, **LVGL v9.6.0**, and [`Field_Instrument_Core`](https://github.com/rguilmet/field-instrument-core) (`v1.4.0`).

Designed for **woodstove draft diagnostics** (`-12..-25 Pa`), **building envelope / house-to-outside dP**, **radon fan draw** (`+/-500 Pa` / `+/-2.007 inH2O`), **Pitot air velocity & CFM**, plus **ambient lux & 11-channel spectral/flicker analysis**.

---

## Hardware Architecture

| Subsystem | Device / Bus | Address / Pins | Purpose |
|---|---|---|---|
| **MCU / Display** | Waveshare `ESP32-S3-Touch-LCD-2.8B` (`ST7701S` RGB565 `480x640`, 16 MB Flash, 8 MB Octal PSRAM) | 3-wire SPI init (`GPIO 1/2`, `EXIO3`) -> 16-bit RGB (`31.0 Hz` @ `12 MHz`, `16`-line SRAM bounce + VSYNC phase-guard, `20 kHz` BL `GPIO 6`) | Portrait primary UI (`USB-C` down, pluggable `I2C0` bottom) |
| **Touchscreen** | `GT911` capacitive (`I2C0`) | `0x5D`, `INT = GPIO 16`, `RST = EXIO2` | IRQ + release polling for sliders & buttons |
| **IO Expander & Audio** | `TCA9554PWR` (`I2C0`) + Active Buzzer | `0x20`, `EXIO8` (bit 7 OUT), `EXIO5..7` (`IMU/RTC INT` INPUTs) | LCD/Touch/SD reset/CS & Priority-4 tactile/alarm beeps |
| **IMU / Bubble Level** | `QMI8658C` 6-DOF (`I2C0`) | `0x6B` (`syncSmpl` 31.25 Hz) | Dual-axis zero-tare bullseye bubble level |
| **Real-Time Clock** | `PCF85063ATL` (`I2C0`) + Coin Cell | `0x51` (`OS` bit check in reg `0x04`) | Accurate ISO-8601 CSV/screenshot timestamps |
| **Diff. Pressure** *(ext)* | Sensirion `SDP810-500Pa` (`I2C0`) | `0x25` (`0x3615` / `0x361E` / `0x3603`, CRC-8) | `+/-500 Pa` (`+/-2.007 inH2O`) dP + air temperature |
| **Ambient Lux** *(ext)* | Vishay `VEML7700` (`I2C0`) | `0x10` (async auto-gain/IT + high-lux poly) | `0..~120 klux` / `fc` / `% REL` light meter |
| **11-Ch Spectral** *(ext)* | ams OSRAM `AS7341` (`I2C0`) | `0x39` (async 2-bank SMUX + FD) | `415..680 nm`, Clear, NIR, approx. CCT, `100/120 Hz` flicker |
| **Storage** | 1-bit `SD_MMC` + internal `FFat` fallback | `CLK=2`, `CMD=1`, `D0=42`, `D3=EXIO4` | PSRAM-ring CSV streams, snapshots, `921,654 B` BMP shots |
| **Battery** | `3000 mAh` LiPo + `ETA6098` charger | `GPIO 4` (`200K / 100K` 3.0x ADC) | Shared `fic_battery_adc` 9-sample median + EMA OCV `%` & runtime estimate |

> Vendor datasheets and schematic PDFs are archived in the sibling [`Field_Instrument_Reference`](https://github.com/rguilmet/field-instrument-reference) repository.

---

## 7-Tile Dark UI (`480x640`, 286 DPI Legible)

Consistent neutral charcoal dark theme (`#121417` background, `#181C22` header, `#1E2229` nav bar, `#00D8FF` cyan accent) with `16 / 24 / 36 / 48` Montserrat fonts and a persistent bottom `< Prev | Title | Next >` navigation bar (`tap center title -> jump to Meter`).

| Tile | View | Highlights |
|---|---|---|
| **1/7: Meter** | Primary dP HUD | Custom vector 240-deg arc gauge, green preset target zones, min/max envelope + EMA tick, `48 pt` primary + `24 pt` secondary readouts, 60s sparkline, **horizontally scrollable big-button action bar** (`ZERO`, `HOLD`, `REC`, `AUTO`, `RNG -`, `RNG +`, `RST`) |
| **2/7: Graph** | 30-min Envelope Chart | `30s` / `2m` / `10m` / `30m` windows, `AUTO Y` / `PAUSE`, min/max/inst/EMA curves |
| **3/7: Stats** | Welford Analytics & Pitot | 64-bit Welford `MEAN/MIN/MAX/P-P/STDDEV/RMS`, low/high alarms, Pitot velocity (`FPM`/`m/s`) & duct presets (`4"`..`12"` round, `K`-factor) |
| **4/7: Light** | Optical / Spectral | `LUX` (`VEML7700` fc/rel/min/avg/max + trend) & `SPEC` (`AS7341` 10-bar spectrum, CCT est, `100/120 Hz` flicker, sensor LED) |
| **5/7: Level** | Dual-Axis Bubble Level | `QMI8658C` recessed 15-deg well (`1/2/5/10/15 deg` rings), `36 pt` Pitch/Roll & persistent Tare |
| **6/7: Log** | Data & Snapshot Logger | `PRESSURE` / `LIGHT` / `COMBINED` CSV modes (`1..50 Hz`), 1-tap labeled `SNAP` (`/logs/snapshots.csv`), preset tags, serial diag log |
| **7/7: Setup** | Config, RTC, Portal, Diag | Application presets (`STOVE`, `HOUSE`, `RADON`, `PITOT`, `GEN`), units, brightness/dim/buzzer, `PCF85063` RTC/TZ/DST, on-demand Web Portal v2 (`http://dpm.local/` + Wi-Fi OTA), hardware & heap diagnostics, BMP `SCREENSHOT` |

---

## Verified Build & Bench Telemetry (`v0.3.1`)

- **Toolchain:** Arduino-ESP32 `3.3.12`, `LVGL 9.6.0`, `ArduinoJson 7.4.3`, `SensorLib 0.5.2`, `Field_Instrument_Core v1.4.0` (`--warnings default` -> **0 warnings, 0 errors**).
- **Memory Footprint:**
  - **Flash:** `1,843,086 B` (`58%` of `3,145,728 B`, `app3M_fat9M_16MB`)
  - **Static `DRAM0`:** `58,472 B` (`17%` of `327,680 B`, `<= 25%` ceiling)
  - **Live Post-Setup Heap (`COM5`):** `DRAM0 free = 122,360 B` (`largest = 81,908 B`, `sd_log=false`), `PSRAM free = 7,511,992 B`
- **Live Bench Checks (`COM5`, `115200 8N1`):**
  - `VER` (`fw=0.3.0`, `fic=1.4.0`), calibrated `BAT=4.104..4.119 V (94-95%)` via `fic_battery_adc`, `.txt` `FICLOG L1` SD logging (`/logs/session_*.txt` + `/logs/lifecycle.txt`), `http://dpm.local/` Web Portal v2 (`ota_ready=true`, `/api/info`, `/api/health`, `/api/logs`, `/api/files`), `SNAP` `/logs/snapshots.csv`, and `921,654 B` BMP `SHOT`.

---

## Build, Upload & Scripts

```powershell
# Compile (zero warnings required)
& "C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe" compile --fqbn esp32:esp32:esp32s3:UploadSpeed=921600,USBMode=hwcdc,CDCOnBoot=cdc,PSRAM=opi,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB . --warnings default

# Upload to COM5
& "C:\Program Files\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe" upload -p COM5 --fqbn esp32:esp32:esp32s3:UploadSpeed=921600,USBMode=hwcdc,CDCOnBoot=cdc,PSRAM=opi,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB .

# Offline math & CRC-8 regression tests + pre-push secret scan
python scripts/test_dpm_math.py
python scripts/check_secrets.py
```

* **USB-CDC CLI (`115200 8N1`):** `HELP`, `STATUS`, `SCAN`, `ZERO`, `RST`, `SHOT`, `SNAP`, `LOG`, `TILE <0..6>`, `WIFI`, `SETTIME YYYY-MM-DD HH:MM:SS`, `LS`.
* **Documentation:** [User Manual](docs/user_manual.md) | [Project Overview](docs/project_overview.md) | [Critical Design Review](docs/critical_design_review.md) | [Scripts](scripts/README.md) | [Changelog](CHANGELOG.md)

---

## Licensing & Attribution

* **Firmware & Host Tooling (`src/`, `scripts/`):** Licensed under the [MIT License](LICENSE).
* **Authored Documentation (`docs/`):** Licensed under [Creative Commons Attribution 4.0 International (CC-BY-4.0)](https://creativecommons.org/licenses/by/4.0/).
* **Author Attribution:** Roland Guilmet (`rguilmet`) -- see [`CITATION.cff`](CITATION.cff).
