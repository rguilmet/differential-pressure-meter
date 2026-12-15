# User Manual -- Differential Pressure & Light Meter (`DPM-28B`)

## 1. Overview
`Differential_Pressure_Meter` turns a Waveshare `ESP32-S3-Touch-LCD-2.8B` (`480x640` portrait touchscreen, `3000 mAh` LiPo, `PCF85063` RTC + coin cell) into a standalone handheld differential pressure, airflow, ambient lux, and spectral light field instrument.

Hold the unit in **portrait orientation with the USB-C port and external sensor connector pointing DOWN (`-Y`)**.

---

## 2. Pluggable External Sensors (Bottom `SH1.0-4P` `I2C` Header)
All external probes are auto-detected at boot (and every `5 s` in the background, or manually via **SETUP -> `RESCAN I2C`**). None are required to boot -- status badges **`P`**, **`L`**, and **`S`** in the top bar light up when each sensor is online:

| Badge | Sensor | 7-bit Addr | Measurement |
| :---: | :--- | :---: | :--- |
| **`P`** | Sensirion `SDP810-500Pa` | `0x25` | Differential pressure `+/-500 Pa` (`+/-2.007 inH2O`) & temperature |
| **`L`** | Vishay `VEML7700` | `0x10` | Ambient light `0..~120,000 lux` (`fc`), async auto-gain/IT + polynomial correction |
| **`S`** | ams OSRAM `AS7341` | `0x39` | 11-channel spectral bands (`415-680 nm`, Clear, NIR) + uncal CCT est. + `100/120 Hz` flicker |

---

## 3. Practical Safety & Field Measurement Notes

### Woodstove / Chimney Draft (`STOVE` Preset)
- Typical woodstove flue draft ranges from **`-12` to `-25 Pa`** (`-0.05` to `-0.10 inH2O`). Low draft (`> -10 Pa`) risks smoke spillage; excessive draft (`< -35 Pa`) can cause over-firing.
- **THERMAL & SOOT PROTECTION REQUIRED:** The `SDP810` contains a thermal mass-flow MEMS bypass channel rated to **`+80 C` (`+176 F`) max**. **NEVER** connect hot, wet, or sooty flue gas directly to the sensor barbs. Always use:
  1. A rigid steel/copper sampling probe inserted into the flue pipe,
  2. Enough silicone tubing (`>= 0.5-1 m`) for gas to cool to ambient room temperature, and
  3. An **inline particulate / ash & moisture filter** upstream of the sensor port.
- Always disconnect tubing (equalize both ports to room air) and tap **`ZERO`** before recording.

### House-to-Outside Envelope Pressure (`HOUSE` Preset)
- Ideal for checking stack effect, exhaust fan / dryer / range-hood depressurization, and combustion makeup-air balance (`+/-32 Pa` auto-ranging, `-5 Pa` default backdraft warning threshold).
- Place the reference tube outdoors (sheltered from direct wind gusts) and leave the measurement port open indoors.

### Radon Mitigation Fan Draw (`RADON` Preset)
- `SDP810-500Pa` spans **`+/-500 Pa` = `+/-2.007 inH2O`** (`249.08891 Pa/inH2O`), covering standard residential radon suction levels (`0.5` to `1.8 inH2O` / `-125` to `-450 Pa`).
- **Over-Range Saturation:** High-suction sub-slab fans operating above `2.0 inH2O` (`> 500 Pa`) will safely clip (SDP810 proof pressure is `1 bar`). The meter flashes **`OVER-RANGE >500Pa!`** and sets `clipped=1` in CSV logs so saturated samples are never mistaken for true readings.

### Pitot Velocity & Duct Flow (`PITOT` Preset)
- Connects a Pitot-static tube (total port to `+`, static port to `-`). Computes air density `rho(T) = 101325 / (287.058 * (T_C + 273.15))`, velocity `v = K * sqrt(2 * |dP| / rho)`, and volumetric flow (`CFM` or `m^3/h`) from the duct cross-sectional area selected on **Tile 2 (`STATS`)**.

---

## 4. Navigation & 7-Tile Deck
Swipe horizontally or tap the bottom bar pills:
- **`MTR` (Tile 0):** Bidirectional 240-deg analog gauge (green target zone, blue min/max envelope arc, amber EMA tick, white needle), large digital primary readout + secondary unit + temperature, `MIN / AVG / MAX` strip, 60 s sparkline, and quick buttons (`<`, `AUTO`, `>`, `ZERO`, `RST`, `HOLD`, `REC`).
- **`GRF` (Tile 1):** Full-height scrolling trend chart (`30s`, `2m`, `10m`, `30m`), min/max envelope, `Y-AUTO` lock, `PAUSE`, and window span summary.
- **`STA` (Tile 2):** 64-bit Welford session statistics (`MEAN`, `STDDEV`, `RMS`, `P-P`, sample & clip counts), SDP810 product/serial ID, alarm threshold editor (`LOW`/`HIGH`), and Pitot velocity/flow calculator (`4"`-`12"` round duct presets + K-factor).
- **`LGT` (Tile 3):** Dual-subtab optical meter: **`LUX (VEML7700)`** (lux, foot-candles, relative `%` reference, min/avg/max, sparkline) and **`SPECTRUM (AS7341)`** (color-coded `415-680 nm` + `CLR` + `NIR` bars, uncalibrated CCT estimate, `100/120 Hz` AC flicker detection, breakout LED toggle).
- **`LVL` (Tile 4):** Dual-axis bullseye bubble level (`1 / 2 / 5 / 10 / 15 deg` rings), `PITCH` / `ROLL`, `TARE LEVEL` / `CLEAR TARE`, and raw `QMI8658C` accel/gyro/die-temp.
- **`LOG` (Tile 5):** SD/FFat free space, mode (`PRESSURE` / `LIGHT` / `COMBINED`), rate (`1..50 Hz`), `START/STOP RECORDING`, one-tap labeled **`SNAPSHOT`** point logger (`/logs/snapshots.csv`), preset-aware 6-tag grid, **`SER LOG: OFF/ON`** persistent diagnostic session log toggle (`serial_log_enabled` in `/settings.json`, default `OFF` so `/logs/session_*.txt` does not grow across unattended boots; also controllable via `UI ACT SERLOG` or `LOGCFG sd on|off`), and auto-log-on-boot toggle.
- **`SET` (Tile 6):** Preset selector, primary/secondary pressure units (`Pa`, `inH2O`, `mmH2O`, `hPa`, `mbar`, `PSI`, `mmHg`), temp unit (`F`/`C`), EMA damping, acquisition rate (`10/20/50 Hz`), SDP810 comp mode, backlight slider, auto-dim timeout, buzzer click/alarm toggles, battery ADC cal & `3000 mAh` runtime estimate, manual `PCF85063` RTC editor + UTC offset + DST, on-demand Wi-Fi File Portal, `RESCAN I2C`, `SCREENSHOT (BMP)`, and system `[MEM]` / `I2C0` health.

---

## 5. Screenshots, Wi-Fi Portal & USB-CDC CLI
- **Hardware Screenshot:** Press and hold the physical **`BOOT` button (`GPIO 0`) for `>= 1.5 s`** (or tap `SCREENSHOT (BMP)` on Tile 6). Saves a verified `921,654 B` 24-bit BMP under `/screenshots/` on MicroSD (auto-failover to internal `FFat`).
- **Web Portal v2, `http://dpm.local/` mDNS & Wi-Fi OTA (`v0.3.0`):** Tap `START PORTAL` on Tile 6. Populate `wifi_ssid` and `wifi_password` inside `/settings.json` on the MicroSD card (never commit real credentials to Git). Once connected to STA Wi-Fi, open **`http://dpm.local/`** (or the LAN IP; without STA credentials, the portal launches SoftAP **`DPM-28B-Portal`** at `http://192.168.4.1/`). The offline 4-tab Web Portal v2 provides **Files** (batch delete with `settings.json` guard and active-log `409` protection, storage free/total telemetry, upload/download), **Firmware OTA** (`DPM / ws28b` `FIC_APP_TAG`-validated `POST /api/ota` matching `fic_ota_push.py --url http://dpm.local`), **Diagnostics** (`/api/health`), **Live Logs** (`/logs/session_*.txt` / `/api/logs`), and **Remote Console** (`POST /api/cmd`, disabled with HTTP `403` by default unless `"remote_cmd_enabled": true` in `/settings.json` with optional `"remote_cmd_token"` checked via `X-FIC-Token`). When armed, the meter displays a **magenta `REM` status-bar pill** and a **`2 px` magenta perimeter border**.
- **USB-CDC Serial & Remote CLI (`115200 8N1`):** Core commands (`HELP`, `PING`, `VER`, `HEALTH`, `LIFE`, `STACK`, `I2C`, `LOGCFG`, `LOGDUMP`, `UI LIST/TILE/ACT/TAP/SWIPE`, `SHOT`, `LS`, `REBOOT`) + instrument commands (`STATUS`, `SCAN`, `ZERO`, `RST`, `LOG`, `SNAP`, `WIFI`, `SETTIME`, `TOUCH [DBG]`, `PCLK`, `RGBRST`, `FBCHK`, `TILE`). Compatible with `Field_Instrument_Core/extras/tools/fic_debug_cli.py`.
