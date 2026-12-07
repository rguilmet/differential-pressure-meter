# Mechanical Enclosure (`docs/mechanical/`)

Placeholder for the future parametric 3D-printed handheld enclosure housing:
- Waveshare `ESP32-S3-Touch-LCD-2.8B` (`480x640` portrait, **USB-C port DOWN `-Y`**, exposed `SH1.0-4P` `I2C` header **BOTTOM `-Y`**)
- Sensirion `SDP810-500Pa` differential pressure sensor (with top/bottom dual hose-barb strain relief)
- `3000 mAh` single-cell LiPo battery pack
- `PCF85063` RTC backup coin cell (`SH1.0 2P`)
- Optional external optical window / pluggable port for `VEML7700` & `AS7341` (see `Field_Instrument_Reference/datasheets/AS7341/AS7341_Opto_Mechanics_AN001054_1-00.pdf`)

## Locked Mechanical Coordinate Datum
- **Units:** Millimeters (`mm`), right-handed **Z-up** coordinate system.
- `X` centered left/right on active glass.
- `+Y` top of portrait screen, `-Y` bottom (USB-C + sensor port).
- `Z = 0` front display glass surface, `-Z` backward into chassis.
- Exchange 3D geometry via STEP (AP214) and 2D profiles via ASCII DXF (`R2010` / `AC1024`).
