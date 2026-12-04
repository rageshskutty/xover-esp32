#!/usr/bin/env python3
"""Tests for protection_designer.py. All driver numbers here are synthetic."""
import copy
import json
import math
import os
import unittest

import jsonschema
import numpy as np

import check
from protection_designer import design_record, parse_curve
from protection_oracle import FS_HZ, filter_response

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
F = np.geomspace(10.0, 2000.0, 160)
SIM_VRMS = 2.83


def sealed(fc=45.0, q=0.71, plateau_mm_per_v=0.5):
    h = np.abs(filter_response([{"type": "lp2", "f_hz": fc, "q": q, "gain_db": 0}], F, FS_HZ))
    return h * plateau_mm_per_v * SIM_VRMS * math.sqrt(2.0)


def args(**over):
    base = dict(output_id="subwoofer", sim_vrms=SIM_VRMS, v_fs_peak=28.3, xmax_mm=6.0,
                x_margin_db=1.5, re_ohm=3.2, thermal=[(150.0, 5000.0), (60.0, 60000.0)],
                thermal_margin_db=1.0, v_clip_peak=25.0, clip_margin_db=0.5, f_low_hz=30.0,
                release_ms=200.0)
    base.update(over)
    return base


class Designer(unittest.TestCase):
    def test_matches_guide_worked_example(self):
        record, report = design_record(F, sealed(), **args())
        lp = record["weighting"]["filters"][0]
        self.assertAlmostEqual(lp["f_hz"], 45.0, delta=0.1)
        self.assertAlmostEqual(lp["q"], 0.71, delta=0.005)
        self.assertAlmostEqual(report["x_ref_mm_per_v"], 0.5, delta=0.002)
        self.assertAlmostEqual(record["peak_threshold_dbfs"], -8.97, delta=0.05)
        self.assertAlmostEqual(record["ceiling_dbfs"], -1.58, delta=0.011)
        self.assertAlmostEqual(record["thermal"][0]["rms_threshold_dbfs"], -3.22, delta=0.05)
        self.assertAlmostEqual(record["thermal"][1]["rms_threshold_dbfs"], -7.20, delta=0.05)
        self.assertEqual(record["hold_ms"], 17)

    def test_never_under_reads_a_curve_that_is_not_lp2(self):
        bumpy = sealed() * (1.0 + 0.25 * np.exp(-(np.log(F / 70.0) / 0.25) ** 2))
        record, report = design_record(F, bumpy, **args())
        mag = np.abs(filter_response(record["weighting"]["filters"], F, FS_HZ))
        per_volt = bumpy / (SIM_VRMS * math.sqrt(2.0))
        self.assertTrue(np.all(mag * report["x_ref_mm_per_v"] >= per_volt * (1.0 - 1e-9)))
        self.assertGreaterEqual(report["min_over_read_db"], -1e-9)
        # the threshold keeps predicted excursion within the limit at every frequency
        amp = 10.0 ** (record["peak_threshold_dbfs"] / 20.0) / mag * 28.3
        self.assertTrue(np.all(amp * per_volt <= report["x_lim_mm"] * (1.0 + 1e-9)))

    def test_record_is_accepted_by_schema_and_checker(self):
        with open(os.path.join(ROOT, "configs", "example_2way_sub.json"), encoding="utf-8") as h:
            cfg = json.load(h)
        with open(os.path.join(ROOT, "configs", "schema.json"), encoding="utf-8") as h:
            schema = json.load(h)
        record, _ = design_record(F, sealed(), **args())
        cfg = copy.deepcopy(cfg)
        records = cfg["protection"]["outputs"]
        records[[r["id"] for r in records].index("subwoofer")] = record
        jsonschema.validate(cfg, schema)
        self.assertEqual(check.semantic_errors(cfg), [])
        # S6: the same record with non-increasing thermal tau is still rejected
        record["thermal"][1]["rms_tau_ms"] = record["thermal"][0]["rms_tau_ms"]
        self.assertTrue(any("E_PROTECT" in e for e in check.semantic_errors(cfg)))

    def test_rejects_bad_inputs(self):
        for over in (dict(v_fs_peak=0.0), dict(x_margin_db=-1.0), dict(release_ms=5.0),
                     dict(thermal=[(60.0, 5000.0), (50.0, 5000.0)]), dict(f_low_hz=1.0),
                     dict(xmax_mm=float("nan"))):
            with self.assertRaises(ValueError, msg=str(over)):
                design_record(F, sealed(), **args(**over))

    def test_rejects_box_outside_group_delay_contract(self):
        with self.assertRaisesRegex(ValueError, "group delay"):
            design_record(F, sealed(fc=22.0, q=2.0), **args())

    def test_parse_curve(self):
        text = "Freq; mm\n" + "\n".join("%.6f;%.6f" % p for p in zip(F, sealed()))
        f, x = parse_curve(text)
        self.assertEqual((len(f), len(x)), (160, 160))
        for bad in ("", text.replace(";", " 1 ", 3), "\n".join(text.splitlines()[:40])):
            with self.assertRaises(ValueError):
                parse_curve(bad)


if __name__ == "__main__":
    unittest.main()
