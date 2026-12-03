#!/usr/bin/env python3
"""NumPy reference model of the protection DSP (ADR 0014 section 3, ADR 0021).

Host-side reference for `firmware/components/dspprot`. It implements the same
discrete algorithm as `dspprot_rt.c` in float64 and writes the golden vectors
that `host/tests/test_dspprot.c` matches:

    python tools/protection_dsp_ref.py --write   # regenerate the JSON
    python tools/protection_dsp_ref.py           # print a summary only

Per output slot, sample n (undelayed detector signal x[n]):
  1. w = weighting filters (float32-rounded coefficients, as dspchain designs them)
  2. peak hold: sliding maximum of |w| over HOLD_BUCKETS completed buckets of
     B = ceil(H / HOLD_BUCKETS) samples plus the current bucket, with
     H = max(floor(hold_ms * fs / 1000 + 0.5), HOLD_MIN). The window is
     K*B+1 .. (K+1)*B samples, never shorter than H. HOLD_MIN = LOOKAHEAD -
     ATTACK + 1 keeps every sample still in the lookahead delay line under the
     gain it caused (ADR 0021; without it a hold below 10 ms lets the last
     10 ms of a burst through partly unattenuated).
  3. r_peak = 1 if held <= T else T / held
  4. thermal: x^2 is averaged over RMS_DECIM samples; at the end of each such
     period every stage updates ms += c * (mean - ms), c = 1 - exp(-R / (tau fs)),
     and r_th = min over stages of (1 if ms <= T_rms^2 else T_rms / sqrt(ms)).
  5. r = clamp(min(r_peak, r_th), 0, 1)
  6. m = minimum of r over the last ATTACK samples; s = mean of m over the last
     ATTACK samples (both windows start filled with 1)
  7. release: g = s if s <= g, else g += a (s - g) with a = 1 - exp(-1 / (release fs)),
     and g = s once s - g <= RELEASE_SNAP. (The C code runs the same recursion
     on e = 1 - g, which is identical in exact arithmetic and does not stall
     below unity in float32.)
  8. link groups: every member takes the minimum g of the group, per sample
  9. y[n] = clamp(x[n - LOOKAHEAD] * g, -ceiling, +ceiling)

This model is not a loudspeaker simulation and proves nothing about a driver.
"""
import argparse
import json
import math
from pathlib import Path

import numpy as np
from numpy.lib.stride_tricks import sliding_window_view
from scipy.signal import sosfilt

from protection_oracle import FS_HZ, design_filter

ROOT = Path(__file__).resolve().parent.parent
VECTORS_PATH = ROOT / "tools" / "protection_dsp_vectors.json"
HEADER_PATH = ROOT / "firmware" / "components" / "dspprot" / "include" / "dspprot.h"

# Must equal dspprot.h (tools/test_protection_dsp_ref.py checks this).
LOOKAHEAD = 576      # XOVER_LIMITER_LOOKAHEAD_SAMPLES, 12 ms
ATTACK = 96          # XOVER_LIMITER_ATTACK_SAMPLES, 2 ms
HOLD_BUCKETS = 8     # DSPPROT_HOLD_BUCKETS
RMS_DECIM = 64       # DSPPROT_RMS_DECIM
RELEASE_SNAP = 1e-6  # DSPPROT_RELEASE_SNAP
HOLD_MIN = LOOKAHEAD - ATTACK + 1  # DSPPROT_HOLD_MIN_SAMPLES
NUM_SLOTS = 6

# Golden-vector tolerance: absolute, full scale 1.0. The C code runs the
# weighting biquads in float32; with a low-frequency weighting (lp2 at 50 Hz)
# that alone moves the output by 4.6e-5 (measured by emulating the float32
# dsp_sos_process recursion here), so the bound is 1e-4. Flat-weighting
# vectors agree to about 1e-9.
TOLERANCE_ABS = 1e-4


def db_to_lin(db):
    return 10.0 ** (db / 20.0)


def derive(out):
    """Core-0 conversion of one protectedOutput-like record (dB, ms -> per sample)."""
    hold = max(math.floor(out["hold_ms"] * FS_HZ / 1000.0 + 0.5), HOLD_MIN)
    stages = []
    for st in out["thermal"]:
        thr = db_to_lin(st["rms_threshold_dbfs"])
        stages.append({
            "thr_rms": thr,
            "thr_ms": thr * thr,
            "c": 1.0 - math.exp(-RMS_DECIM / (st["rms_tau_ms"] * FS_HZ / 1000.0)),
        })
    return {
        "rows": [design_filter(f, FS_HZ) for f in out["weighting"]],
        "thr": db_to_lin(out["peak_threshold_dbfs"]),
        "bucket": -(-hold // HOLD_BUCKETS),
        "rel_a": 1.0 - math.exp(-1.0 / (out["release_ms"] * FS_HZ / 1000.0)),
        "ceiling": db_to_lin(out["ceiling_dbfs"]),
        "stages": stages,
    }


def target_gain(x, p):
    """Steps 1 to 5: per-sample required gain r[n] of one slot."""
    w = sosfilt(np.asarray(p["rows"]), x) if p["rows"] else x.copy()
    a = np.abs(w)
    n = x.size
    r = np.empty(n)
    ring = [0.0] * HOLD_BUCKETS
    ring_max = cur = 0.0
    cnt = idx = 0
    ms = [0.0] * len(p["stages"])
    acc = 0.0
    rcnt = 0
    r_th = 1.0
    for i in range(n):
        cur = max(cur, a[i])
        held = max(cur, ring_max)
        cnt += 1
        if cnt == p["bucket"]:
            ring[idx] = cur
            idx = (idx + 1) % HOLD_BUCKETS
            ring_max = max(ring)
            cur = 0.0
            cnt = 0
        r_peak = 1.0 if held <= p["thr"] else p["thr"] / held
        acc += x[i] * x[i]
        rcnt += 1
        if rcnt == RMS_DECIM:
            mean = acc / RMS_DECIM
            r_th = 1.0
            for k, st in enumerate(p["stages"]):
                ms[k] += st["c"] * (mean - ms[k])
                if ms[k] > st["thr_ms"]:
                    r_th = min(r_th, st["thr_rms"] / math.sqrt(ms[k]))
            acc = 0.0
            rcnt = 0
        r[i] = min(1.0, max(0.0, min(r_peak, r_th)))
    return r


def smooth_gain(r, rel_a):
    """Steps 6 and 7: attack window minimum, moving average, release."""
    ones = np.ones(ATTACK - 1)
    m = sliding_window_view(np.concatenate([ones, r]), ATTACK).min(axis=1)
    s = sliding_window_view(np.concatenate([ones, m]), ATTACK).mean(axis=1)
    g = np.empty(r.size)
    state = 1.0
    for i, si in enumerate(s):
        if si <= state:
            state = si
        else:
            state += rel_a * (si - state)
            if si - state <= RELEASE_SNAP:
                state = si
        g[i] = state
    return g


def process(outputs, links, signals):
    """Run the full model. outputs: list of records with 'slot'; signals: slot -> float32 array.

    Returns (y, g): dicts slot -> output samples and applied gain.
    """
    g = {}
    params = {}
    for out in outputs:
        p = derive(out)
        params[out["slot"]] = p
        x = signals[out["slot"]].astype(np.float64)
        g[out["slot"]] = smooth_gain(target_gain(x, p), p["rel_a"])
    for group in links:
        gmin = np.min(np.stack([g[s] for s in group]), axis=0)
        for s in group:
            g[s] = gmin.copy()
    y = {}
    for slot, p in params.items():
        x = signals[slot].astype(np.float64)
        xd = np.concatenate([np.zeros(LOOKAHEAD), x[:x.size - LOOKAHEAD]])
        y[slot] = np.clip(xd * g[slot], -p["ceiling"], p["ceiling"])
    return y, g


def make_signal(segments, n):
    """float32 test signal; sines use phase 0 at the segment start (host test does the same)."""
    x = np.zeros(n, dtype=np.float64)
    for seg in segments:
        if seg["kind"] == "impulse":
            x[seg["at"]] += seg["amp"]
            continue
        k = np.arange(seg["start"], seg["start"] + seg["len"])
        if seg["kind"] == "dc":
            x[k] += seg["amp"]
        elif seg["kind"] == "sine":
            x[k] += seg["amp"] * np.sin(2.0 * np.pi * seg["f_hz"] * (k - seg["start"]) / FS_HZ)
        else:
            raise ValueError("unknown segment kind %r" % seg["kind"])
    return x.astype(np.float32)


def _out(slot, signal, **kw):
    rec = {
        "slot": slot,
        "weighting": [],
        "peak_threshold_dbfs": 0.0,
        "hold_ms": 10.0,
        "thermal": [{"rms_threshold_dbfs": 0.0, "rms_tau_ms": 1000.0}],
        "release_ms": 100.0,
        "ceiling_dbfs": 0.0,
        "signal": signal,
    }
    rec.update(kw)
    return rec


SUB_WEIGHTING = [{"type": "lp2", "f_hz": 50.0, "q": 0.7071067811865476, "gain_db": 0.0}]

# Synthetic parameters only; none of them describes a real driver or amplifier.
VECTORS = [
    {"name": "sine_below_threshold", "n": 4800, "block": 64, "links": [],
     "outputs": [_out(0, [{"kind": "sine", "amp": 0.5, "f_hz": 1000.0, "start": 0, "len": 4800}],
                      peak_threshold_dbfs=-3.0)]},
    {"name": "sine_burst_above_threshold", "n": 19200, "block": 64, "links": [],
     "outputs": [_out(1, [{"kind": "sine", "amp": 0.9, "f_hz": 60.0, "start": 2400, "len": 7200}],
                      weighting=SUB_WEIGHTING, peak_threshold_dbfs=-12.0, hold_ms=10.0,
                      release_ms=50.0, ceiling_dbfs=-1.0)]},
    {"name": "dc_above_threshold", "n": 4800, "block": 37, "links": [],
     "outputs": [_out(2, [{"kind": "dc", "amp": 0.5, "start": 0, "len": 4800}],
                      peak_threshold_dbfs=-12.0, hold_ms=0.0, release_ms=20.0)]},
    {"name": "rms_long_tone_two_stages", "n": 48000, "block": 64, "links": [],
     "outputs": [_out(3, [{"kind": "sine", "amp": 0.5, "f_hz": 997.0, "start": 0, "len": 48000}],
                      thermal=[{"rms_threshold_dbfs": -12.0, "rms_tau_ms": 100.0},
                               {"rms_threshold_dbfs": -15.0, "rms_tau_ms": 400.0}])]},
    {"name": "linked_pair_and_independent", "n": 14400, "block": 64, "links": [[0, 5]],
     "outputs": [
         _out(0, [{"kind": "sine", "amp": 0.8, "f_hz": 200.0, "start": 1200, "len": 4800}],
              peak_threshold_dbfs=-6.0, hold_ms=5.0, release_ms=40.0),
         _out(5, [{"kind": "sine", "amp": 0.2, "f_hz": 300.0, "start": 0, "len": 14400}],
              peak_threshold_dbfs=-6.0, hold_ms=5.0, release_ms=40.0),
         _out(4, [{"kind": "sine", "amp": 0.8, "f_hz": 250.0, "start": 1200, "len": 4800}],
              peak_threshold_dbfs=-3.0, hold_ms=5.0, release_ms=40.0,
              weighting=[{"type": "hp2", "f_hz": 100.0, "q": 0.7071067811865476, "gain_db": 0.0},
                         {"type": "peq", "f_hz": 250.0, "q": 1.0, "gain_db": 6.0}])]},
    {"name": "impulse_hold_release", "n": 14400, "block": 64, "links": [],
     "outputs": [_out(2, [{"kind": "dc", "amp": 0.01, "start": 0, "len": 14400},
                          {"kind": "impulse", "amp": 1.0, "at": 1000}],
                      peak_threshold_dbfs=-20.0, hold_ms=20.0, release_ms=50.0)]},
]

STRIDE = 16


def run_vector(vec):
    signals = {o["slot"]: make_signal(o["signal"], vec["n"]) for o in vec["outputs"]}
    return process(vec["outputs"], vec["links"], signals)


def build_vectors():
    doc = {
        "generator": "tools/protection_dsp_ref.py --write",
        "note": "Synthetic parameters only; not a driver, amplifier or safety profile.",
        "fs_hz": FS_HZ,
        "constants": {"lookahead": LOOKAHEAD, "attack": ATTACK, "hold_buckets": HOLD_BUCKETS,
                      "rms_decim": RMS_DECIM, "release_snap": RELEASE_SNAP,
                      "hold_min": HOLD_MIN},
        "tolerance_abs": TOLERANCE_ABS,
        "stride": STRIDE,
        "vectors": [],
    }
    for vec in VECTORS:
        y, _ = run_vector(vec)
        entry = {k: vec[k] for k in ("name", "n", "block", "links", "outputs")}
        entry["expect"] = {str(s): [float("%.9g" % v) for v in y[s][::STRIDE]] for s in sorted(y)}
        entry["max_abs"] = {str(s): float("%.9g" % np.max(np.abs(y[s]))) for s in sorted(y)}
        doc["vectors"].append(entry)
    return doc


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--write", action="store_true", help="write %s" % VECTORS_PATH.name)
    args = ap.parse_args()
    doc = build_vectors()
    for v in doc["vectors"]:
        print("%-30s n=%6d  max|y| %s" % (v["name"], v["n"], v["max_abs"]))
    if args.write:
        VECTORS_PATH.write_text(json.dumps(doc, indent=1) + "\n", encoding="utf-8")
        print("wrote", VECTORS_PATH.relative_to(ROOT))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
