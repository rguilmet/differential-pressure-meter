#!/usr/bin/env python3
"""
analyze_dpm_log.py - Offline CSV analyzer and optional plotter for
Differential_Pressure_Meter session logs (pressure, light, combined, snapshots).
"""

import argparse
import csv
import math
import os
import statistics
import sys

__filename__ = os.path.basename(__file__)
__version__ = "v1.0.0"

PA_PER_INH2O = 249.08891


def _to_float(row, key):
    val = row.get(key, "")
    if val is None or val == "":
        return None
    try:
        return float(val)
    except ValueError:
        return None


def analyze_csv(path, plot_out=None):
    with open(path, "r", encoding="utf-8", errors="replace", newline="") as f:
        reader = csv.DictReader(f)
        fieldnames = reader.fieldnames or []
        rows = list(reader)

    print(f"File       : {path}")
    print(f"Rows       : {len(rows)}")
    print(f"Columns    : {len(fieldnames)}")
    if not rows:
        print("[WARN] Empty CSV file.")
        return

    t_vals = [v for r in rows if (v := _to_float(r, "uptime_ms")) is not None]
    if len(t_vals) >= 2:
        dur_s = (t_vals[-1] - t_vals[0]) / 1000.0
        rate = (len(t_vals) - 1) / dur_s if dur_s > 0 else 0.0
        print(f"Duration   : {dur_s:.1f} s ({rate:.2f} Hz avg)")

    dp_vals = [v for r in rows if (v := _to_float(r, "dp_tare_pa")) is not None]
    if dp_vals:
        mean_pa = statistics.fmean(dp_vals)
        sd_pa = statistics.stdev(dp_vals) if len(dp_vals) >= 2 else 0.0
        rms_pa = math.sqrt(sum(x * x for x in dp_vals) / len(dp_vals))
        min_pa = min(dp_vals)
        max_pa = max(dp_vals)
        clips = sum(1 for r in rows if r.get("clipped") == "1")
        print("--- Pressure Summary (SDP810) ---")
        print(f"  Mean     : {mean_pa:+.3f} Pa  ({mean_pa / PA_PER_INH2O:+.4f} inH2O)")
        print(f"  Min/Max  : {min_pa:+.3f} / {max_pa:+.3f} Pa  (span {max_pa - min_pa:.3f} Pa)")
        print(f"  Std/RMS  : {sd_pa:.3f} / {rms_pa:.3f} Pa")
        print(f"  Clipped  : {clips} sample(s) >= 495 Pa")

        tags = {}
        for r in rows:
            tg = r.get("tag", "").strip()
            v = _to_float(r, "dp_tare_pa")
            if tg and v is not None:
                tags.setdefault(tg, []).append(v)
        if tags:
            print("  By Tag   :")
            for tg, vals in sorted(tags.items()):
                m = statistics.fmean(vals)
                print(f"    {tg:<10s} n={len(vals):4d}  mean={m:+7.2f} Pa ({m / PA_PER_INH2O:+.4f} inH2O)")

    temp_vals = [v for r in rows if (v := _to_float(r, "temp_c")) is not None]
    if temp_vals:
        tc = statistics.fmean(temp_vals)
        print(f"  Temp Avg : {tc:.2f} C ({tc * 1.8 + 32.0:.2f} F)")

    lux_vals = [v for r in rows if (v := _to_float(r, "veml_lux")) is not None]
    if lux_vals and any(v > 0 for v in lux_vals):
        print("--- Ambient Light Summary (VEML7700) ---")
        print(f"  Mean     : {statistics.fmean(lux_vals):.2f} lux")
        print(f"  Min/Max  : {min(lux_vals):.2f} / {max(lux_vals):.2f} lux")

    cct_vals = [v for r in rows if (v := _to_float(r, "as_cct_est_k")) is not None and v > 0]
    if cct_vals:
        print("--- Spectral Summary (AS7341) ---")
        print(f"  CCT Est  : {statistics.fmean(cct_vals):.0f} K (uncalibrated estimate)")

    bat_vals = [v for r in rows if (v := _to_float(r, "bat_v")) is not None]
    if bat_vals:
        print(f"Battery    : start={bat_vals[0]:.3f} V  end={bat_vals[-1]:.3f} V  min={min(bat_vals):.3f} V")

    if plot_out and dp_vals:
        try:
            import matplotlib.pyplot as plt
        except ImportError:
            print("[WARN] matplotlib not installed; skipping PNG plot generation.")
            return
        t_rel = [(t - t_vals[0]) / 1000.0 for t in t_vals[:len(dp_vals)]] if len(t_vals) >= len(dp_vals) else list(range(len(dp_vals)))
        fig, ax1 = plt.subplots(figsize=(10, 4.5))
        ax1.plot(t_rel, dp_vals, color="#0284C7", linewidth=1.2, label="dP (Pa)")
        ema_vals = [v for r in rows if (v := _to_float(r, "dp_avg_pa")) is not None]
        if len(ema_vals) == len(t_rel):
            ax1.plot(t_rel, ema_vals, color="#F59E0B", linewidth=1.8, label="EMA (Pa)")
        ax1.axhline(0.0, color="#64748B", linewidth=0.8, linestyle="--")
        ax1.set_xlabel("Elapsed Time (s)")
        ax1.set_ylabel("Differential Pressure (Pa)")
        ax1.set_title(f"DPM Log: {os.path.basename(path)}")
        ax1.grid(True, alpha=0.3)
        ax1.legend(loc="best")
        fig.tight_layout()
        fig.savefig(plot_out, dpi=140)
        plt.close(fig)
        print(f"[OK] Saved plot -> {plot_out}")


def main():
    print(f"=== {__filename__} {__version__} ===")
    parser = argparse.ArgumentParser(description="Analyze Differential_Pressure_Meter CSV logs.")
    parser.add_argument("csv_path", help="Path to CSV log file")
    parser.add_argument("--plot", default=None, help="Optional output PNG plot path")
    args = parser.parse_args()
    if not os.path.isfile(args.csv_path):
        print(f"[ERROR] File not found: {args.csv_path}")
        sys.exit(1)
    analyze_csv(args.csv_path, args.plot)


if __name__ == "__main__":
    main()
