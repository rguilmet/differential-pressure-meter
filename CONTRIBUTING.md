# Contributing to Differential_Pressure_Meter

- **Semantic Versioning:** Increment `DPM_FIRMWARE_VERSION` in `user_config.h` for every firmware iteration (`v[Major].[Minor].[Patch]`). Python scripts in `scripts/` use independent `__version__` strings.
- **Compiler Warnings & ASCII:** Compile with `--warnings default` and keep `0` compiler warnings (including C++20 `-Wvolatile` compound-assignment checks). Use pure 7-bit ASCII in UI strings and logs (`deg`, `+/-`, `->`).
- **DRAM0 & FreeRTOS Discipline:** Keep static `DRAM0 <= 25%` (`< 80 KB`). Route bulk LVGL UI creation to Octal PSRAM (`heap_caps_malloc_extmem_enable(64)` -> `(4096)`), never allocate non-DMA arrays `>= 1 KB` in static `.bss`, never mix Arduino `Wire` onto `I2C_NUM_0`, and keep all Flash / SD writes on Priority-1 `loop()`.
- **Pre-Push Security Gate:** Copy `sample.secrets.local` to `.secrets.local` (`.gitignore`'d), install hooks via `python scripts/install_git_hooks.py`, and confirm `python scripts/check_secrets.py` reports `[PASS] 100% CLEAN` before pushing.
