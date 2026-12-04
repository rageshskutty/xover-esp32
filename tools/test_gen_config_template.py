#!/usr/bin/env python3
"""Tests for tools/gen_config_template.py (V2-11): the template cannot drift from the schema."""
import copy
import json
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import check  # noqa: E402
import gen_config_template as gen  # noqa: E402


def _schema():
    with open(gen.SCHEMA_PATH, encoding="utf-8") as f:
        return json.load(f)


class TemplateTests(unittest.TestCase):
    def test_committed_files_are_current(self):
        self.assertEqual(gen.check(), [])

    def test_stripped_template_is_a_valid_config(self):
        text, _, errs = gen.build()
        self.assertEqual(errs, [])
        cfg = json.loads(gen.strip_comments(text))
        self.assertEqual(check.schema_errors(cfg, _schema()), [])
        self.assertEqual(check.semantic_errors(cfg), [])

    def test_every_schema_key_is_documented_and_used(self):
        text, _, _ = gen.build()
        for key in gen.schema_keys(_schema()):
            name = key.split(".", 1)[1]
            self.assertIn('"%s":' % name, text, key)
            self.assertIn("// %s (" % name, text, key)

    def test_ranges_and_enums_come_from_the_schema(self):
        text, _, _ = gen.build()
        self.assertIn("unit Hz; range [20, 21600)", text)
        self.assertIn("unit samples; range [0, 960]", text)
        self.assertIn('one of "lp1", "hp1", "lp2", "hp2", "peq"', text)
        self.assertIn("range [-4, 4]; not 0", text)

    def test_new_schema_key_without_prose_fails(self):
        schema = _schema()
        schema["$defs"]["output"]["properties"]["mute"] = {"type": "boolean"}
        _, _, errs = gen.build(schema)
        self.assertIn("schema key output.mute has no prose in DOCS", errs)

    def test_removed_schema_key_fails(self):
        schema = _schema()
        del schema["properties"]["links"]
        _, _, errs = gen.build(schema)
        self.assertIn("DOCS names root.links, which the schema does not define", errs)

    def test_changed_range_changes_the_template(self):
        schema = _schema()
        changed = copy.deepcopy(schema)
        changed["$defs"]["output"]["properties"]["delay_samples"]["maximum"] = 480
        before, _, _ = gen.build(schema)
        after, _, _ = gen.build(changed)
        self.assertIn("range [0, 480]", after)
        self.assertNotEqual(before, after)

    def test_every_protection_key_is_marked_example_only(self):
        text, _, _ = gen.build()
        lines = text.splitlines()
        for key in ("peak_threshold_dbfs", "release_ms", "ceiling_dbfs", "hold_ms",
                    "peak_gain_cap_db", "rms_threshold_dbfs", "rms_tau_ms"):
            at = next(i for i, l in enumerate(lines) if l.lstrip().startswith("// %s (" % key))
            block = []
            for line in lines[at:]:
                if not line.lstrip().startswith("//"):
                    break
                block.append(line.strip()[2:].strip())
            self.assertIn("EXAMPLE VALUE ONLY", " ".join(block), key)

    def test_strip_only_drops_whole_comment_lines(self):
        self.assertEqual(gen.strip_comments('{\n  // x\n  "a": "//b"\n}\n'), '{\n  "a": "//b"\n}\n')


if __name__ == "__main__":
    unittest.main()
