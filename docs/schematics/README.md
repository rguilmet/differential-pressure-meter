# Hardware Pin Map & Wiring (`docs/schematics/`)

Verified against the official Waveshare `ESP32-S3-LCD-2.8B_Schematic.pdf` archived in [`Field_Instrument_Reference`](https://github.com/rguilmet/field-instrument-reference) (`datasheets/Waveshare-ESP32-S3-Touch-LCD-2.8B/`).

## Shared `I2C0` Bus (`GPIO 7 SCL`, `GPIO 15 SDA`, `400 kHz`)
All onboard I2C slaves and external pluggable sensors on the bottom `SH1.0-4P` `I2C` header share `I2C_NUM_0` under `Field_Instrument_Core` (`fic_i2c_bsp`, ESP-IDF `driver/i2c_master.h`).

| 7-bit Addr | Device | Location | Function |
| :---: | :--- | :--- | :--- |
| `0x10` | `VEML7700` | External (`SH1.0-4P`) | Ambient light (`0..~120 klux`, 16-bit) |
| `0x20` | `TCA9554PWR` | Onboard | 8-bit I/O expander |
| `0x25` | `SDP810-500Pa` | External (`SH1.0-4P`) | Differential pressure (`+/-500 Pa`) & temperature |
| `0x39` | `AS7341` | External (`SH1.0-4P`) | 11-channel spectral light sensor (`415-680 nm`, Clear, NIR, flicker) |
| `0x51` | `PCF85063ATL` | Onboard | Real-Time Clock (`SH1.0 2P` coin-cell backup) |
| `0x5D` | `GT911` | Onboard (display flex) | Goodix 5-point capacitive touch (`TP_INT = GPIO 16`) |
| `0x6B` | `QMI8658C` | Onboard | 6-axis IMU (`syncSmpl`, bubble level) |

> **Parallel Pull-Up Note:** When connecting multiple external breakouts simultaneously via a splitter/daisy-chain, verify combined parallel pull-up resistance on `SDA`/`SCL` remains `>= ~1.2-1.5 kOhm` (`<= 3 mA` sink current at 3.3 V per NXP `UM10204`). Disable redundant breakout pull-up jumpers if needed.

## `TCA9554PWR` (`0x20`) Pin Mapping
| Bit | Waveshare Macro | Schematic Net | Direction | Function |
| :---: | :--- | :--- | :---: | :--- |
| `0` | `EXIO_PIN1` | `LCD_RST` | OUT | Active-low `ST7701S` reset |
| `1` | `EXIO_PIN2` | `TP_RST` | OUT | `GT911` reset (hold `GPIO 16` LOW on rising edge -> `0x5D`) |
| `2` | `EXIO_PIN3` | `LCD_CS` | OUT | `ST7701S` 3-wire SPI CS (LOW only during boot init) |
| `3` | `EXIO_PIN4` | `SD_CS` | OUT | Held HIGH (`SD_D3`) for 1-bit `SD_MMC` |
| `4` | `EXIO_PIN5` | `IMU_INT1` | **IN** | `QMI8658C` interrupt 1 |
| `5` | `EXIO_PIN6` | `IMU_INT2` | **IN** | `QMI8658C` interrupt 2 |
| `6` | `EXIO_PIN7` | `RTC_INT` | **IN** | `PCF85063` interrupt |
| `7` | `EXIO_PIN8` | `Buzz` | OUT | Active digital buzzer (`LOW` = off, `HIGH` = on) |

## Shared SPI2 / 1-Bit `SD_MMC` & Power GPIOs
- `GPIO 1`: `LCD_SDA` (`MOSI` during ST7701S init) <-> `SD_MOSI` (`CMD` after `spi_bus_free(SPI2_HOST)`)
- `GPIO 2`: `LCD_SCK` (`SCLK` during ST7701S init) <-> `SD_SCLK` (`CLK` after `spi_bus_free(SPI2_HOST)`)
- `GPIO 42`: `SD_MISO` (`D0` for 1-bit `SD_MMC`)
- `GPIO 4`: `BAT_ADC` (`200K / 100K +/-1%` = `3.0x` divider, `ETA6098` charger, `3000 mAh` LiPo)
- `GPIO 6`: Backlight PWM (`5 kHz`, 8-bit LEDC)
- `GPIO 0`: Physical `BOOT` button (long-press `>= 1.5 s` saves lock-free 24-bit BMP screenshot)
- `GPIO 43 / 44`: Spare exposed `SH1.0-4P` `UART` header (`TXD` / `RXD`)
