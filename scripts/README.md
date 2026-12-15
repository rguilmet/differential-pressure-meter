# Scripts (`scripts/`)

Every Python script in this folder carries its own independent SemVer `__version__` and prints `=== <filename> <version> ===` on startup.

| Script | Version | Purpose | Example |
| :--- | :---: | :--- | :--- |
| `check_secrets.py` | `v1.2.0` | Pre-push security & privacy scanner (scans tracked files + outgoing diffs) | `python scripts/check_secrets.py` |
| `install_git_hooks.py` | `v1.2.0` | Installs `.git/hooks/pre-push` hook calling `check_secrets.py` | `python scripts/install_git_hooks.py` |
| `test_dpm_math.py` | `v1.0.0` | Host unit tests for SDP810 CRC-8, units, Pitot CFM, VEML7700 poly & CCT | `python scripts/test_dpm_math.py` |
| `analyze_dpm_log.py` | `v1.0.0` | Summarizes pressure/light/combined CSV logs and optionally exports PNG plots | `python scripts/analyze_dpm_log.py examples/sample_pressure_log.csv` |

Cross-instrument shared utilities (`md_to_pdf.py`, `scale_images.py`, `redact_dataset.py`, `fic_debug_cli.py`, `fic_ota_push.py`) live in [`../libraries/Field_Instrument_Core/extras/tools/README.md`](../libraries/Field_Instrument_Core/extras/tools/README.md).
