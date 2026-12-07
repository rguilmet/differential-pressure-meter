# Scripts (`scripts/`)

Every Python script in this folder carries its own independent SemVer `__version__` and prints `=== <filename> <version> ===` on startup.

| Script | Purpose | Example |
| :--- | :--- | :--- |
| `check_secrets.py` | Pre-push security & privacy scanner (scans tracked files + outgoing diffs) | `python scripts/check_secrets.py` |
| `install_git_hooks.py` | Installs `.git/hooks/pre-push` hook calling `check_secrets.py` | `python scripts/install_git_hooks.py` |
| `test_dpm_math.py` | Host unit tests for SDP810 CRC-8, units, Pitot CFM, VEML7700 poly & CCT | `python scripts/test_dpm_math.py` |
| `analyze_dpm_log.py` | Summarizes pressure/light/combined CSV logs and optionally exports PNG plots | `python scripts/analyze_dpm_log.py examples/sample_pressure_log.csv` |
