"""Tests of the protection DSP reference model (tools/protection_dsp_ref.py).

Analytic properties of the model itself, agreement of its constants with
firmware/components/dspprot/include/dspprot.h, and reproducibility of the
committed golden vectors. Run: python tools/test_protection_dsp_ref.py
"""
import json
import math
import re
import unittest

import numpy as np

import protection_dsp_ref as ref

FLAT_SINE_DB = -6.0


def record(slot, **kw):
    rec = {"slot": slot, "weighting": [], "peak_threshold_dbfs": 0.0, "hold_ms": 10.0,
           "thermal": [{"rms_threshold_dbfs": 0.0, "rms_tau_ms": 1000.0}],
           "release_ms": 100.0, "ceiling_dbfs": 0.0}
    rec.update(kw)
    return rec


def run(outputs, signals, links=()):
    return ref.process(outputs, list(links), signals)


def delayed(x):
    x = x.astype(np.float64)
    return np.concatenate([np.zeros(ref.LOOKAHEAD), x[:x.size - ref.LOOKAHEAD]])


class HeaderTests(unittest.TestCase):
    def test_constants_match_header(self):
        text = ref.HEADER_PATH.read_text(encoding="utf-8")

        def macro(name):
            m = re.search(r"#define\s+%s\s+\(?([0-9.eE+-]+)[uUfF]*\)?" % name, text)
            self.assertIsNotNone(m, name)
            return float(m.group(1))

        self.assertEqual(macro("XOVER_LIMITER_LOOKAHEAD_SAMPLES"), ref.LOOKAHEAD)
        self.assertEqual(macro("XOVER_LIMITER_ATTACK_SAMPLES"), ref.ATTACK)
        self.assertEqual(macro("DSPPROT_HOLD_BUCKETS"), ref.HOLD_BUCKETS)
        self.assertEqual(macro("DSPPROT_RMS_DECIM"), ref.RMS_DECIM)
        self.assertEqual(macro("DSPPROT_RELEASE_SNAP"), ref.RELEASE_SNAP)
        self.assertEqual(ref.LOOKAHEAD, 12 * 48)  # ADR 0014: 12 ms at 48 kHz
        self.assertEqual(ref.ATTACK, 2 * 48)      # ADR 0014: 2 ms at 48 kHz


class ModelTests(unittest.TestCase):
    def test_below_threshold_is_exact_delay(self):
        x = ref.make_signal([{"kind": "sine", "amp": 0.5, "f_hz": 1000.0, "start": 0, "len": 4800}], 4800)
        y, g = run([record(0, peak_threshold_dbfs=-3.0)], {0: x})
        self.assertTrue(np.all(g[0] == 1.0))
        np.testing.assert_array_equal(y[0], delayed(x))

    def test_flat_weighting_never_exceeds_threshold(self):
        thr = ref.db_to_lin(FLAT_SINE_DB)
        for hold_ms in (0.0, 1.0, 17.0):
            for f_hz in (40.0, 200.0, 3000.0):
                with self.subTest(hold_ms=hold_ms, f_hz=f_hz):
                    x = ref.make_signal([{"kind": "sine", "amp": 0.9, "f_hz": f_hz, "start": 1000,
                                          "len": 9000}], 14400)
                    y, _ = run([record(0, peak_threshold_dbfs=FLAT_SINE_DB, hold_ms=hold_ms,
                                       release_ms=20.0)], {0: x})
                    self.assertLessEqual(np.max(np.abs(y[0])), thr * (1.0 + 1e-12))

    def test_dc_settles_at_threshold(self):
        x = np.full(4800, 0.5, dtype=np.float32)
        y, _ = run([record(0, peak_threshold_dbfs=-12.0, hold_ms=0.0)], {0: x})
        self.assertAlmostEqual(y[0][-1], ref.db_to_lin(-12.0), places=12)

    def test_ceiling_clamps(self):
        x = np.full(2000, 0.9, dtype=np.float32)
        y, _ = run([record(0, ceiling_dbfs=-6.0)], {0: x})
        self.assertAlmostEqual(np.max(np.abs(y[0])), ref.db_to_lin(-6.0), places=12)

    def test_thermal_steady_state(self):
        amp = 0.5
        x = ref.make_signal([{"kind": "sine", "amp": amp, "f_hz": 997.0, "start": 0, "len": 96000}], 96000)
        stages = [{"rms_threshold_dbfs": -12.0, "rms_tau_ms": 100.0},
                  {"rms_threshold_dbfs": -15.0, "rms_tau_ms": 400.0}]
        _, g = run([record(0, thermal=stages)], {0: x})
        want = ref.db_to_lin(-15.0) / (amp / math.sqrt(2.0))  # stage 2 is the larger reduction
        self.assertAlmostEqual(g[0][-1] / want, 1.0, delta=0.01)

    def test_thermal_time_constant(self):
        x = np.full(48000, 1.0, dtype=np.float32)
        p = ref.derive(record(0, thermal=[{"rms_threshold_dbfs": -60.0, "rms_tau_ms": 200.0}]))
        # one-pole mean square at decimated rate: after tau the mean square is 1 - 1/e
        self.assertAlmostEqual((1.0 - p["stages"][0]["c"]) ** (200.0 * 48.0 / ref.RMS_DECIM),
                               math.exp(-1.0), places=12)
        self.assertEqual(x.size % ref.RMS_DECIM, 0)

    def test_link_takes_group_minimum(self):
        loud = ref.make_signal([{"kind": "sine", "amp": 0.8, "f_hz": 200.0, "start": 0, "len": 4800}], 4800)
        quiet = ref.make_signal([{"kind": "sine", "amp": 0.1, "f_hz": 200.0, "start": 0, "len": 4800}], 4800)
        outs = [record(0, peak_threshold_dbfs=-6.0), record(3, peak_threshold_dbfs=-6.0)]
        _, g_free = run(outs, {0: loud, 3: quiet})
        _, g_link = run(outs, {0: loud, 3: quiet}, links=[[0, 3]])
        np.testing.assert_array_equal(g_link[0], g_link[3])
        np.testing.assert_array_equal(g_link[0], np.minimum(g_free[0], g_free[3]))
        self.assertLess(g_link[3].min(), 0.7)

    def test_hold_covers_lookahead_and_configured_hold(self):
        for hold_ms in (0.0, 20.0):
            with self.subTest(hold_ms=hold_ms):
                x = np.full(9600, 0.01, dtype=np.float32)
                x[1000] = 1.0
                _, g = run([record(0, peak_threshold_dbfs=-20.0, hold_ms=hold_ms, release_ms=50.0)], {0: x})
                h = max(math.floor(hold_ms * 48.0 + 0.5), ref.HOLD_MIN)
                low = np.flatnonzero(g[0] < 1.0)
                self.assertEqual(low[0], 1000)
                # fully reduced from detection + attack - 1 until the hold window ends
                full = ref.db_to_lin(-20.0)
                self.assertTrue(np.all(np.abs(g[0][1000 + ref.ATTACK - 1:1000 + h] - full) < 1e-12))
                self.assertGreaterEqual(low[-1] - low[0] + 1, h)

    def test_release_time_constant(self):
        x = np.full(48000, 0.01, dtype=np.float32)
        x[1000] = 1.0
        rel_ms = 50.0
        _, g = run([record(0, peak_threshold_dbfs=-20.0, hold_ms=0.0, release_ms=rel_ms)], {0: x})
        n_rel = int(rel_ms * 48.0)
        full = ref.db_to_lin(-20.0)
        after = 1000 + ref.ATTACK
        rise = after + int(np.flatnonzero(g[0][after:] > full + 1e-9)[0])
        start = rise + 2 * ref.ATTACK  # minimum window and moving average are back at 1
        gap0 = 1.0 - g[0][start]
        gap1 = 1.0 - g[0][start + n_rel]
        self.assertAlmostEqual(gap1 / gap0, math.exp(-1.0), delta=1e-9)
        self.assertEqual(g[0][-1], 1.0)  # snap returns to exactly 1


class VectorFileTests(unittest.TestCase):
    def test_committed_vectors_reproduce(self):
        doc = json.loads(ref.VECTORS_PATH.read_text(encoding="utf-8"))
        fresh = ref.build_vectors()
        self.assertEqual(doc["constants"], fresh["constants"])
        self.assertEqual(doc["tolerance_abs"], fresh["tolerance_abs"])
        self.assertEqual([v["name"] for v in doc["vectors"]], [v["name"] for v in fresh["vectors"]])
        for old, new in zip(doc["vectors"], fresh["vectors"]):
            with self.subTest(old["name"]):
                self.assertEqual(old["outputs"], new["outputs"])
                for slot, values in old["expect"].items():
                    np.testing.assert_allclose(values, new["expect"][slot], rtol=0, atol=1e-8)


if __name__ == "__main__":
    unittest.main()
