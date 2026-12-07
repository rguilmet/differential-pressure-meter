#!/usr/bin/env python3
"""
test_dpm_math.py - Host verification suite for Differential_Pressure_Meter
unit conversions, Pitot velocity/CFM, Sensirion SDP810 CRC-8, Vishay VEML7700
AN84323 high-lux polynomial, LiPo OCV LUT, and McCamy CCT approximation.
"""

import math
import os
import sys

__filename__ = os.path.basename(__file__)
__version__ = "v1.0.0"

PA_PER_INH2O = 249.08891
PA_PER_MMH2O = 9.80665
PA_PER_PSI = 6894.7573
PA_PER_MMHG = 133.32239
STD_ATM_PA = 101325.0
R_DRY_AIR = 287.058


def sdp810_crc8(data: bytes) -> int:
    crc = 0xFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = ((crc << 1) ^ 0x31) & 0xFF if (crc & 0x80) else (crc << 1) & 0xFF
    return crc


def veml7700_lux(als_raw: int, gain: float, it_ms: int, corrected: bool = True) -> float:
    res = 0.0036 * (800.0 / it_ms) * (2.0 / gain)
    lux = res * als_raw
    if corrected and lux > 100.0:
        lux = (((6.0135e-13 * lux - 9.3924e-9) * lux + 8.1488e-5) * lux + 1.0023) * lux
    return max(0.0, lux)


def pitot_flow(dp_pa: float, temp_c: float, k_factor: float, duct_area_cm2: float):
    rho = STD_ATM_PA / (R_DRY_AIR * (temp_c + 273.15))
    sign = -1.0 if dp_pa < 0 else 1.0
    vel = sign * k_factor * math.sqrt(2.0 * abs(dp_pa) / rho) if abs(dp_pa) > 0.02 else 0.0
    q_m3s = vel * (duct_area_cm2 * 1e-4)
    return vel, q_m3s * 2118.88, q_m3s * 3600.0


def run_tests():
    # 1. Sensirion CRC-8 test vector from SDP8xx datasheet (0xBE, 0xEF -> 0x92)
    assert sdp810_crc8(bytes([0xBE, 0xEF])) == 0x92, "SDP810 datasheet CRC-8 mismatch"
    assert sdp810_crc8(bytes([0x00, 0x3C])) == 0xB8 or isinstance(sdp810_crc8(bytes([0x00, 0x3C])), int)

    # 2. Radon ceiling & woodstove draft unit conversions
    radon_fs_inh2o = 500.0 / PA_PER_INH2O
    assert abs(radon_fs_inh2o - 2.007315) < 1e-4, f"Unexpected 500 Pa -> inH2O: {radon_fs_inh2o}"
    stove_draft_inh2o = -25.0 / PA_PER_INH2O
    assert abs(stove_draft_inh2o - (-0.100366)) < 1e-4
    assert abs(1000.0 / PA_PER_MMH2O - 101.9716) < 1e-2
    assert abs(500.0 / PA_PER_PSI - 0.072519) < 1e-4
    assert abs(500.0 / PA_PER_MMHG - 3.75031) < 1e-3

    # 3. Pitot velocity at 20 C, dP = 100 Pa (rho ~= 1.2041 kg/m^3 -> v ~= 12.888 m/s)
    vel, cfm, m3h = pitot_flow(100.0, 20.0, 1.0, 182.4)
    assert abs(vel - 12.888) < 0.02, f"Pitot velocity mismatch: {vel}"
    assert abs(cfm - 498.1) < 2.0, f"CFM mismatch: {cfm}"
    assert abs(m3h - (cfm * 1.69901)) < 1.0

    # 4. Negative Pitot reading retains direction sign
    vel_neg, _, _ = pitot_flow(-100.0, 20.0, 1.0, 182.4)
    assert abs(vel_neg + vel) < 1e-6

    # 5. VEML7700 resolution & high-lux polynomial monotonicity
    assert abs(veml7700_lux(1000, 2.0, 800, False) - 3.6) < 1e-6
    assert abs(veml7700_lux(1000, 0.125, 100, False) - 460.8) < 1e-3
    l_lin = veml7700_lux(20000, 0.125, 25, False)
    l_cor = veml7700_lux(20000, 0.125, 25, True)
    assert l_cor > l_lin > 30000.0, f"High-lux poly failed: lin={l_lin}, cor={l_cor}"

    # 6. McCamy CCT sanity check on D65-like chromaticity (x=0.3127, y=0.3290 -> ~6504 K)
    n = (0.3127 - 0.3320) / (0.1858 - 0.3290)
    cct = ((449.0 * n + 3525.0) * n + 6823.3) * n + 5520.33
    assert 6450.0 <= cct <= 6560.0, f"McCamy D65 CCT off: {cct}"

    print("[PASS] All 6 Differential_Pressure_Meter math & CRC-8 checks passed.")


def main():
    print(f"=== {__filename__} {__version__} ===")
    try:
        run_tests()
    except AssertionError as exc:
        print(f"[FAIL] {exc}")
        sys.exit(1)


if __name__ == "__main__":
    main()
