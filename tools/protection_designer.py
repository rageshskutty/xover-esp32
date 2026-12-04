#!/usr/bin/env python3
"""Turn a simulated excursion curve and amplifier/driver limits into one protection record.

Method: docs/protection-parameters.md. All inputs are the designer's; nothing is defaulted that
is a hardware fact. The result is UNVERIFIED until bench-measured and never replaces hardware
protection.

Curve file: two columns, frequency in Hz and PEAK cone excursion in mm, simulated for the driver
in its box without any crossover or EQ, at the drive voltage given by --sim-vrms (volts rms at
the terminals of one amplifier channel). Separators: space, tab, comma or semicolon. Lines that
do not start with a number are skipped. Decimal point only.
"""
import argparse
import json
import math
import re
import sys

import numpy as np
from scipy.optimize import minimize

from protection_oracle import FS_HZ, GD_MAX_MS, filter_response, weighting_group_delay_ms

CURVE_MIN_HZ = 20.0       # the curve must start at or below this
CURVE_TOP_HZ = 1000.0     # and reach at least this
FIT_TOP_HZ = 200.0        # tightness of the fit is judged below this
Q_RANGE = (0.1, 20.0)     # configs/schema.json
FC_RANGE = (20.0, 500.0)  # search range for a sealed-box resonance
THRESHOLD_MIN_DB = -120.0
HOLD_MAX_MS = 100.0
TAU_RANGE_MS = (100.0, 60000.0)


def _positive(value, name):
    if not (math.isfinite(value) and value > 0.0):
        raise ValueError("%s must be finite and > 0" % name)
    return value


def _margin(value, name):
    if not (math.isfinite(value) and value >= 0.0):
        raise ValueError("%s must be finite and >= 0" % name)
    return value


def parse_curve(text):
    rows = []
    for number, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if not re.match(r"^[+-]?\.?\d", line):
            continue
        fields = [x for x in re.split(r"[\s,;]+", line) if x]
        if len(fields) != 2:
            raise ValueError("line %d: expected exactly two columns" % number)
        rows.append((float(fields[0]), float(fields[1])))
    if len(rows) < 8:
        raise ValueError("curve needs at least 8 points")
    f = np.array([r[0] for r in rows])
    x = np.array([r[1] for r in rows])
    if not (np.all(np.isfinite(f)) and np.all(np.isfinite(x))):
        raise ValueError("curve values must be finite")
    if np.any(np.diff(f) <= 0.0) or f[0] <= 0.0:
        raise ValueError("frequencies must be positive and strictly increasing")
    if np.any(x <= 0.0):
        raise ValueError("excursion must be > 0")
    if f[0] > CURVE_MIN_HZ or f[-1] < CURVE_TOP_HZ:
        raise ValueError("curve must cover %.0f Hz to %.0f Hz" % (CURVE_MIN_HZ, CURVE_TOP_HZ))
    if f[-1] >= FS_HZ / 2.0:
        raise ValueError("curve must stay below Nyquist")
    return f, x


def _lp2(fc, q):
    return {"type": "lp2", "f_hz": fc, "q": q, "gain_db": 0}


def _envelope(f, per_volt, fc, q):
    """Smallest reference excursion per volt so that the weighting never reads low."""
    mag = np.abs(filter_response([_lp2(fc, q)], f, FS_HZ))
    x_ref = float(np.max(per_volt / mag))
    over_db = 20.0 * np.log10(x_ref * mag / per_volt)
    return x_ref, over_db


def fit_weighting(f, per_volt):
    """Fit one lp2 upper bound. Returns (fc, q, x_ref_mm_per_v, over_read_db)."""
    band = f <= FIT_TOP_HZ

    def cost(p):
        fc, q = math.exp(p[0]), math.exp(p[1])
        if not (FC_RANGE[0] <= fc <= FC_RANGE[1] and Q_RANGE[0] <= q <= Q_RANGE[1]):
            return 1e9
        over = _envelope(f, per_volt, fc, q)[1][band]
        return float(np.max(over) + np.mean(over))

    starts = [(fc, q) for fc in (30.0, 45.0, 70.0, 120.0) for q in (0.5, 0.8, 1.3)]
    first = min(starts, key=lambda s: cost(np.log(s)))
    best = minimize(cost, np.log(first), method="Nelder-Mead",
                    options={"xatol": 1e-7, "fatol": 1e-9, "maxiter": 4000})
    fc, q = round(math.exp(best.x[0]), 2), round(math.exp(best.x[1]), 4)
    x_ref, over = _envelope(f, per_volt, fc, q)  # recomputed after rounding: still a bound
    return fc, q, x_ref, over


def _dbfs(volts, v_fs_peak, margin_db):
    """Level re full scale, rounded DOWN to 0.01 dB, capped at the schema maximum of 0."""
    db = 20.0 * math.log10(volts / v_fs_peak) - margin_db
    db = min(0.0, math.floor(db * 100.0 + 1e-6) / 100.0)
    if db < THRESHOLD_MIN_DB:
        raise ValueError("threshold %.1f dBFS is below the schema minimum" % db)
    return db


def design_record(f, excursion_mm, *, output_id, sim_vrms, v_fs_peak, xmax_mm, x_margin_db,
                  re_ohm, thermal, thermal_margin_db, v_clip_peak, clip_margin_db, f_low_hz,
                  release_ms):
    """thermal: list of (power_w, tau_ms) per amplifier channel, tau strictly increasing."""
    for value, name in ((sim_vrms, "sim_vrms"), (v_fs_peak, "v_fs_peak"), (xmax_mm, "xmax_mm"),
                        (re_ohm, "re_ohm"), (v_clip_peak, "v_clip_peak"), (f_low_hz, "f_low_hz")):
        _positive(value, name)
    for value, name in ((x_margin_db, "x_margin_db"), (thermal_margin_db, "thermal_margin_db"),
                        (clip_margin_db, "clip_margin_db")):
        _margin(value, name)
    if not 20.0 <= release_ms <= 5000.0:
        raise ValueError("release_ms must be within [20, 5000]")
    if not 1 <= len(thermal) <= 2:
        raise ValueError("one or two thermal stages")
    taus = [t for _, t in thermal]
    if any(not TAU_RANGE_MS[0] <= t <= TAU_RANGE_MS[1] for t in taus):
        raise ValueError("thermal tau must be within [100, 60000] ms")
    if len(taus) == 2 and not taus[0] < taus[1]:
        raise ValueError("thermal tau must be strictly increasing")
    hold_ms = math.ceil(1000.0 / (2.0 * f_low_hz))
    if hold_ms > HOLD_MAX_MS:
        raise ValueError("f_low_hz needs a hold above 100 ms")

    per_volt = np.asarray(excursion_mm, dtype=float) / (sim_vrms * math.sqrt(2.0))
    fc, q, x_ref, over = fit_weighting(np.asarray(f, dtype=float), per_volt)
    weighting = [_lp2(fc, q)]
    delay = weighting_group_delay_ms(weighting)
    if delay > GD_MAX_MS:
        raise ValueError("weighting group delay %.2f ms exceeds %.0f ms: this box is outside the "
                         "limiter contract (ADR 0014)" % (delay, GD_MAX_MS))
    x_lim = xmax_mm * 10.0 ** (-x_margin_db / 20.0)
    stages = []
    for power, tau in thermal:
        _positive(power, "thermal power")
        stages.append({"rms_threshold_dbfs": _dbfs(math.sqrt(power * re_ohm), v_fs_peak,
                                                   thermal_margin_db), "rms_tau_ms": tau})
    record = {"id": output_id, "weighting": {"filters": weighting},
              "peak_threshold_dbfs": _dbfs(x_lim / x_ref, v_fs_peak, 0.0),
              "hold_ms": hold_ms, "thermal": stages, "release_ms": release_ms,
              "ceiling_dbfs": _dbfs(v_clip_peak, v_fs_peak, clip_margin_db)}
    report = {"x_ref_mm_per_v": x_ref, "x_lim_mm": x_lim, "group_delay_ms": delay,
              "max_over_read_db_below_200hz": float(np.max(over[np.asarray(f) <= FIT_TOP_HZ])),
              "min_over_read_db": float(np.min(over)),
              "excursion_never_reaches_limit": 20.0 * math.log10(x_lim / (x_ref * v_fs_peak)) > 0.0}
    return record, report


def _stage(text):
    power, tau = text.split(":")
    return float(power), float(tau)


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("curve", help="two-column file: Hz, peak excursion in mm")
    p.add_argument("--id", required=True, help="output id in the device config")
    for flag, text in (("--sim-vrms", "drive voltage of the simulation, V rms"),
                       ("--v-fs-peak", "measured amp output at 0 dBFS, V peak"),
                       ("--xmax-mm", "driver Xmax, mm one way"),
                       ("--x-margin-db", "excursion margin, dB"),
                       ("--re-ohm", "DC resistance seen by the channel, ohm"),
                       ("--thermal-margin-db", "thermal margin, dB"),
                       ("--v-clip-peak", "amp clip voltage under load, V peak"),
                       ("--clip-margin-db", "clip margin, dB"),
                       ("--f-low-hz", "lowest reproduced frequency, Hz"),
                       ("--release-ms", "limiter release, ms")):
        p.add_argument(flag, type=float, required=True, help=text)
    p.add_argument("--thermal", type=_stage, action="append", required=True,
                   metavar="WATTS:TAU_MS", help="per channel; give once or twice, tau increasing")
    args = p.parse_args(argv)
    try:
        with open(args.curve, encoding="utf-8-sig") as handle:
            f, x = parse_curve(handle.read())
        record, report = design_record(
            f, x, output_id=args.id, sim_vrms=args.sim_vrms, v_fs_peak=args.v_fs_peak,
            xmax_mm=args.xmax_mm, x_margin_db=args.x_margin_db, re_ohm=args.re_ohm,
            thermal=args.thermal, thermal_margin_db=args.thermal_margin_db,
            v_clip_peak=args.v_clip_peak, clip_margin_db=args.clip_margin_db,
            f_low_hz=args.f_low_hz, release_ms=args.release_ms)
    except (OSError, ValueError) as exc:
        print("error: %s" % exc, file=sys.stderr)
        return 1
    print(json.dumps(record, indent=2))
    for key, value in report.items():
        print("%s: %s" % (key, value), file=sys.stderr)
    print("UNVERIFIED: bench-check on a dummy load, then with bursts on the driver.",
          file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
