#!/usr/bin/env python3
"""Generate the documented configuration template from configs/schema.json (V2-11, ADR 0032).

Outputs (both generated, both checked by tools/check.py):
  web/config-template.jsonc       every key with a comment: meaning, type, unit, range, enum,
                                  array limits, required or optional. Served on the admin page.
  configs/example_template.json   the same document without the comment lines (strict JSON).

The type, unit, range and enum text comes from the schema, so it cannot drift from it. The prose
in DOCS explains each key; check() fails when a schema key has no prose, when prose names a key
the schema does not have, when the example does not use every key, or when either committed file
differs from a fresh run.

Comment format: only whole-line comments that start with "//". Deleting every such line gives
strict JSON. No comment ever follows a value on the same line.

Usage: python tools/gen_config_template.py          (rewrite both files)
       python tools/gen_config_template.py --check  (exit 1 if they are stale)
"""
import json
import os
import sys
import textwrap

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
SCHEMA_PATH = os.path.join(ROOT, "configs", "schema.json")
TEMPLATE_PATH = os.path.join(ROOT, "web", "config-template.jsonc")
EXAMPLE_PATH = os.path.join(ROOT, "configs", "example_template.json")
INDENT = "  "
WRAP = 96
OUTPUT_SLOTS = 6  # firmware bound, docs/api.md section 2.2a ("6 outputs on slots 0..5")

UNITS = (("_dbfs", "dBFS"), ("_db", "dB"), ("_hz", "Hz"), ("_ms", "ms"), ("_samples", "samples"))

EXAMPLE_ONLY = ("EXAMPLE VALUE ONLY, NOT A RECOMMENDED LIMIT. Protection values are set by the "
                "maintainer from the driver and amplifier data (docs/bringup-log.md).")

# Prose for every schema key, by "<definition>.<key>" ("root" is the top level).
DOCS = {
    "root.v": "Configuration format version.",
    "root.fs": "Sample rate. Only 48 kHz is supported in v1.",
    "root.inputs": "Input channels this configuration uses. Every channel named in 'pre' or in an "
                   "output's 'in' list must be declared here.",
    "root.pre": "Optional filter chains applied to an input channel before it is mixed into the "
                "outputs (for example a room-mode cut shared by all outputs). At most one entry per "
                "channel.",
    "root.outputs": "The DAC outputs. Each output mixes inputs, runs its filter chain, gain, "
                    "polarity and delay, then the mandatory protection stage. The firmware accepts "
                    "at most %d outputs on slots 0..%d." % (OUTPUT_SLOTS, OUTPUT_SLOTS - 1),
    "root.protection": "Protection records, one per output. The limiter always runs after the "
                       "output chain and nothing in this file can bypass, reorder or disable it. "
                       "LOCKED: outside an admin window an upload must carry a protection block "
                       "numerically identical to the committed one, or it is rejected with "
                       "E_PROTECT_LOCKED. Change it only through the admin page (port 8080).",
    "root.peak_gain_limit_db": "Optional global cap on the peak static gain of every output chain "
                               "(mix weights, filters, gain_db). It may not exceed any output's "
                               "peak_gain_cap_db.",
    "root.links": "Optional groups of output ids that share gain reduction: when one member limits, "
                  "all members get the largest reduction of the group (keeps a stereo image "
                  "stable). An output may appear in at most one group.",
    "filter.type": "Filter shape. lp1/hp1: 1st-order low/high pass. lp2/hp2: 2nd-order low/high "
                   "pass (q 0.7071 = Butterworth). There is no ready-made Linkwitz-Riley type: "
                   "LR4 is two identical lp2 (or hp2) in a row at q 0.7071, LR8 is four. "
                   "peq: peaking EQ. lshelf/hshelf: low/high shelf. ap1/ap2: 1st/2nd-order all "
                   "pass (phase only). notch: band reject. lt: Linkwitz transform for a sealed "
                   "box, moves the box resonance (f_hz, q) to a target (fp_hz, qp).",
    "filter.f_hz": "Corner, centre or shelf frequency. For lt: the box resonance f0 (measured in "
                   "the box).",
    "filter.q": "Quality factor (bandwidth). Ignored by lp1, hp1 and ap1, but still required and "
                "range-checked. Shelves: slope, 0.7071 is the classic shape, higher is steeper "
                "with a small overshoot. For lt: the box Q (Qtc).",
    "filter.fp_hz": "lt only (required there, rejected on every other type): target resonance fp. "
                    "Below the box f0 the lt boosts the bass by up to (f0/fp)^2, so always put a "
                    "subsonic high pass (for example two hp2 at q 0.7071) below fp. The example "
                    "values are placeholders, not a measured box.",
    "filter.qp": "lt only (required there, rejected on every other type): target Q, for example "
                 "0.5 to 0.7071.",
    "filter.gain_db": "Gain at f_hz. Must be exactly 0 unless type is peq, lshelf or hshelf.",
    "pre.channel": "Input channel this chain filters. Must be declared in 'inputs'.",
    "pre.filters": "Filters run in order.",
    "mix.channel": "Input channel to mix in. Must be declared in 'inputs'; a channel may appear "
                   "only once per output.",
    "mix.weight": "Linear mix weight (1 = unity, 0.5 = -6 dB, negative inverts). Zero is not "
                  "allowed: leave the channel out instead.",
    "output.id": "Unique output name. Protection records and links refer to it.",
    "output.slot": "DAC output slot, unique per output. The schema allows 0..31; the firmware "
                   "accepts 0..%d (slot to DAC mapping: configs/examples/stereo_all_dacs.json)."
                   % (OUTPUT_SLOTS - 1),
    "output.in": "Input mix: the sum of weight x channel.",
    "output.filters": "Output filter chain, run in order after the mix.",
    "output.gain_db": "Static output gain after the filters.",
    "output.polarity": "1 = normal, -1 = inverted.",
    "output.delay_samples": "Output delay in samples at 48 kHz (48 samples = 1 ms, about 34 cm).",
    "weighting.filters": "Detector weighting filters for the peak detector only (the audio is not "
                         "filtered). Empty means flat. Group delay at 20 Hz must stay at or below "
                         "%(gd)s ms.",
    "protection.outputs": "One record per configured output, covering the outputs exactly.",
    "protectedOutput.id": "Output id this record protects.",
    "protectedOutput.weighting": "Peak detector weighting.",
    "protectedOutput.peak_threshold_dbfs": "Peak limiter threshold.",
    "protectedOutput.release_ms": "Limiter release time.",
    "protectedOutput.ceiling_dbfs": "Hard output ceiling after the limiter.",
    "protectedOutput.peak_gain_cap_db": "Optional maximum static chain gain for this output. "
                                        "Omitted means the default; at most 24 dB. Above 18 dB the "
                                        "config is accepted with warning W_PEAK_GAIN_HIGH. Use a "
                                        "lower cap for tweeters.",
    "protectedOutput.hold_ms": "Limiter hold time before release starts.",
    "protectedOutput.thermal": "Thermal (RMS) detector stages. With two stages rms_tau_ms must "
                               "increase from the first to the second.",
    "thermalStage.rms_threshold_dbfs": "RMS threshold. RMS of normalised samples: a full-scale "
                                       "sine reads -3.01 dBFS.",
    "thermalStage.rms_tau_ms": "RMS averaging time constant.",
}

# Definitions whose values are protection limits: every key gets the EXAMPLE_ONLY warning.
PROTECTION_DEFS = ("protectedOutput", "thermalStage")


def _filt(t, f, q, g=0):
    return {"type": t, "f_hz": f, "q": q, "gain_db": g}


def _lt(f0, q0, fp, qp):
    return {"type": "lt", "f_hz": f0, "q": q0, "gain_db": 0, "fp_hz": fp, "qp": qp}


def _out(oid, slot, mix, filters, gain=0, polarity=1, delay=0):
    return {"id": oid, "slot": slot, "in": [{"channel": c, "weight": w} for c, w in mix],
            "filters": filters, "gain_db": gain, "polarity": polarity, "delay_samples": delay}


def _prot(oid, weighting, thermal, cap=None):
    rec = {"id": oid, "weighting": {"filters": weighting}, "peak_threshold_dbfs": -6,
           "release_ms": 150, "ceiling_dbfs": -1, "hold_ms": 20,
           "thermal": [{"rms_threshold_dbfs": t, "rms_tau_ms": tau} for t, tau in thermal]}
    if cap is not None:
        rec["peak_gain_cap_db"] = cap
    return rec


LR4_XO_HZ = 2200
SUB_XO_HZ = 80
LR_Q = 0.7071


def example():
    """2-way stereo plus a mono sub, using every key of the schema."""
    lr4_lp = [_filt("lp2", LR4_XO_HZ, LR_Q), _filt("lp2", LR4_XO_HZ, LR_Q)]
    lr4_hp = [_filt("hp2", LR4_XO_HZ, LR_Q), _filt("hp2", LR4_XO_HZ, LR_Q)]
    sub_hp = [_filt("hp2", SUB_XO_HZ, LR_Q), _filt("hp2", SUB_XO_HZ, LR_Q)]
    woofer = sub_hp + lr4_lp + [_filt("peq", 350, 2, -2)]
    tweeter = lr4_hp + [_filt("hshelf", 8000, LR_Q, -1.5)]
    # Sealed sub: LR4 subsonic at 20 Hz, then a Linkwitz transform (placeholder box values).
    sub = [_filt("hp2", 20, LR_Q), _filt("hp2", 20, LR_Q), _lt(45, 0.9, 30, 0.6),
           _filt("lp2", SUB_XO_HZ, LR_Q), _filt("lp2", SUB_XO_HZ, LR_Q), _filt("notch", 45, 8)]
    tweeter_weighting = [_filt("hp2", 1000, LR_Q)]
    one_stage = [(-12, 250)]
    two_stage = [(-12, 250), (-18, 5000)]
    return {
        "v": 1,
        "fs": 48000,
        "inputs": ["L", "R"],
        "pre": [{"channel": "L", "filters": [_filt("peq", 63, 4, -3)]},
                {"channel": "R", "filters": [_filt("peq", 63, 4, -3)]}],
        "outputs": [
            _out("left_woofer", 0, [("L", 1)], woofer),
            _out("right_woofer", 1, [("R", 1)], woofer),
            _out("left_tweeter", 2, [("L", 1)], tweeter, gain=-4, polarity=-1, delay=0),
            _out("right_tweeter", 3, [("R", 1)], tweeter, gain=-4, polarity=-1, delay=0),
            _out("subwoofer", 4, [("L", 0.5), ("R", 0.5)], sub, delay=24),
        ],
        "protection": {"outputs": [
            _prot("left_woofer", [], two_stage),
            _prot("right_woofer", [], two_stage),
            _prot("left_tweeter", tweeter_weighting, one_stage),
            _prot("right_tweeter", tweeter_weighting, one_stage),
            _prot("subwoofer", [], two_stage, cap=12),
        ]},
        "peak_gain_limit_db": 6,
        "links": [["left_woofer", "right_woofer"], ["left_tweeter", "right_tweeter"]],
    }


def resolve(schema, node):
    """Follow one $ref (the schema only uses local "#/$defs/<name>" refs). Returns (name, node)."""
    ref = node.get("$ref")
    if ref is None:
        return None, node
    name = ref.rsplit("/", 1)[1]
    return name, schema["$defs"][name]


def _num(x):
    return json.dumps(x)


def unit_of(key):
    for suffix, unit in UNITS:
        if key.endswith(suffix):
            return unit
    return None


def describe(schema, key, node):
    """Type, unit, range, enum and array limits of one schema node, as one sentence."""
    _, node = resolve(schema, node)
    parts = []
    if "const" in node:
        parts.append("constant %s" % _num(node["const"]))
    elif "enum" in node:
        parts.append("one of %s" % ", ".join(_num(v) for v in node["enum"]))
    else:
        typ = node.get("type", "value")
        parts.append(typ)
        unit = unit_of(key)
        if unit and typ in ("number", "integer"):
            parts.append("unit %s" % unit)
        lo = node.get("minimum")
        hi = node.get("maximum")
        xhi = node.get("exclusiveMaximum")
        if lo is not None or hi is not None or xhi is not None:
            lo_t = "[%s" % _num(lo) if lo is not None else "(-inf"
            hi_t = "%s]" % _num(hi) if hi is not None else ("%s)" % _num(xhi) if xhi is not None else "inf)")
            parts.append("range %s, %s" % (lo_t, hi_t))
        if "const" in node.get("not", {}):
            parts.append("not %s" % _num(node["not"]["const"]))
        if typ == "string":
            parts.append("length %d..%d" % (node.get("minLength", 0), node["maxLength"]))
            if "pattern" in node:
                parts.append("pattern %s" % node["pattern"])
        if typ == "array":
            parts.append("%d..%d items" % (node.get("minItems", 0), node["maxItems"]))
            if node.get("uniqueItems"):
                parts.append("no duplicates")
            item_name, item = resolve(schema, node["items"])
            if "enum" in item:
                parts.append("items one of %s" % ", ".join(_num(v) for v in item["enum"]))
            elif item_name is not None:
                parts.append("items are %s objects" % item_name)
            elif item.get("type") == "array":
                inner_name, _ = resolve(schema, item["items"])
                parts.append("items are arrays of %d..%d %s values" % (
                    item.get("minItems", 0), item["maxItems"], inner_name or "item"))
    if "default" in node:
        parts.append("default %s" % _num(node["default"]))
    return "; ".join(parts)


def schema_keys(schema):
    """Every '<definition>.<key>' the schema defines."""
    keys = {"root.%s" % k for k in schema["properties"]}
    for name, node in schema["$defs"].items():
        for k in node.get("properties", {}):
            keys.add("%s.%s" % (name, k))
    return keys


class Writer:
    def __init__(self, schema, constants):
        self.schema = schema
        self.constants = constants
        self.lines = []
        self.documented = set()
        self.used = set()

    def comment(self, depth, text):
        pad = INDENT * depth + "// "
        for line in textwrap.wrap(text, width=WRAP - len(pad)) or [""]:
            self.lines.append(pad + line)

    def doc_key(self, depth, owner, key, node, required):
        dk = "%s.%s" % (owner, key)
        self.used.add(dk)
        if dk in self.documented:
            return
        self.documented.add(dk)
        head = "%s (%s): %s" % (key, "required" if required else "optional",
                                DOCS[dk] % self.constants)
        self.comment(depth, head)
        self.comment(depth, "Schema: %s." % describe(self.schema, key, node))
        if owner in PROTECTION_DEFS:
            self.comment(depth, EXAMPLE_ONLY)

    def value(self, depth, val, node, prefix, suffix):
        """Write prefix + val + suffix, val starting on the current line."""
        name, node = resolve(self.schema, node)
        pad = INDENT * depth
        if isinstance(val, dict):
            self.lines.append(pad + prefix + "{")
            props = node["properties"]
            req = set(node.get("required", []))
            keys = [k for k in props if k in val]
            for i, k in enumerate(keys):
                self.doc_key(depth + 1, name or "root", k, props[k], k in req)
                self.value(depth + 1, val[k], props[k], json.dumps(k) + ": ",
                           "," if i < len(keys) - 1 else "")
            self.lines.append(pad + "}" + suffix)
        elif isinstance(val, list):
            item = node.get("items", {})
            scalar = all(not isinstance(v, (dict, list)) for v in val)
            if scalar:
                self.lines.append(pad + prefix + json.dumps(val, separators=(", ", ": ")) + suffix)
                return
            self.lines.append(pad + prefix + "[")
            for i, v in enumerate(val):
                self.value(depth + 1, v, item, "", "," if i < len(val) - 1 else "")
            self.lines.append(pad + "]" + suffix)
        else:
            self.lines.append(pad + prefix + json.dumps(val) + suffix)


def header(constants):
    return [
        "xover-esp32 configuration template (config JSON v%(v)s), generated from configs/schema.json",
        "by tools/gen_config_template.py. Do not edit by hand: change the schema or the generator.",
        "",
        "HOW TO USE",
        "1. Save a copy, edit the values, keep the keys you need.",
        "2. Delete every line that starts with // (the device accepts strict JSON only). The admin "
        "page's 'Download as plain JSON' button does this for you.",
        "3. Upload: station page (port 80, upload token) for everything except protection; the "
        "admin page (port 8080, admin window open, upload token) when protection changes.",
        "",
        "PROTECTION IS HUMAN-ONLY. Every protection number below is an " + EXAMPLE_ONLY,
        "",
        "Schema lines read: type; unit; range [min, max] (')' = max excluded); enum values; array "
        "item limits. 'required' keys must be present; unknown keys are rejected.",
        "",
        "RULES BEYOND THE SCHEMA (checked by the firmware and tools/check.py)",
        "- Output ids and slots are unique; at most %(slots)d outputs on slots 0..%(slot_max)d." ,
        "- Every channel used in pre or in an output mix is declared in inputs; pre channels and the "
        "channels within one output mix are unique.",
        "- At most %(biquads)d filters in total over pre, output filters and protection weighting.",
        "- gain_db of a filter is 0 unless the type is peq, lshelf or hshelf.",
        "- fp_hz and qp appear on lt filters only, and lt is not allowed in protection weighting.",
        "- Protection records cover the configured outputs exactly, one per output id.",
        "- With two thermal stages, rms_tau_ms strictly increases.",
        "- Weighting group delay at 20 Hz is at most %(gd)s ms.",
        "- The peak static gain of each output chain stays within its peak_gain_cap_db (default "
        "%(cap)s dB, at most 24 dB) and within peak_gain_limit_db when set. A peak above 18 dB "
        "is accepted with warning W_PEAK_GAIN_HIGH.",
        "- A link names known outputs, and an output appears in at most one link group.",
        "",
        "RECIPES",
        "- Butterworth 2nd order: one lp2 or hp2 with q 0.7071.",
        "- Linkwitz-Riley 4th order (LR4): two identical lp2 (or hp2) in a row with q 0.7071. "
        "LR8: four. Butterworth 4th order: q 0.5412 then 1.3066.",
        "- Sealed box bass extension: hp2 + hp2 at q 0.7071 below fp (subsonic), then lt with the "
        "measured box f0 and Q in f_hz and q and the target in fp_hz and qp "
        "(configs/example_sealed_lt.json).",
        "- Mono sub from stereo: in = L weight 0.5 and R weight 0.5.",
        "- Time alignment: delay_samples = distance difference in cm x 48000 / 34300.",
        "- More examples: configs/example_2way_sub.json (2.1), configs/example_lr4_lowpass.json, "
        "configs/example_lr_difference.json (L-R), configs/examples/stereo_all_dacs.json.",
    ]


def render(schema, constants):
    w = Writer(schema, constants)
    for line in header(constants):
        if line:
            w.comment(0, line % constants if "%(" in line else line)
        else:
            w.lines.append("//")
    w.value(0, example(), schema, "", "")
    return "\n".join(w.lines) + "\n", w


def strip_comments(text):
    """The rule the admin page and the docs use: drop every line whose first non-blank is //."""
    return "\n".join(l for l in text.splitlines() if not l.lstrip().startswith("//")) + "\n"


def constants():
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from check import MAX_BIQUADS
    from protection_oracle import GD_MAX_MS
    with open(SCHEMA_PATH, encoding="utf-8") as f:
        schema = json.load(f)
    cap = schema["$defs"]["protectedOutput"]["properties"]["peak_gain_cap_db"]["default"]
    return schema, {"v": schema["properties"]["v"]["const"], "slots": OUTPUT_SLOTS,
                    "slot_max": OUTPUT_SLOTS - 1, "biquads": MAX_BIQUADS,
                    "gd": "%g" % GD_MAX_MS, "cap": "%g" % cap}


def build(schema=None):
    """Returns (template_text, example_text, errors). schema: override for tests."""
    disk_schema, consts = constants()
    schema = disk_schema if schema is None else schema
    errs = []
    keys = schema_keys(schema)
    for k in sorted(keys - set(DOCS)):
        errs.append("schema key %s has no prose in DOCS" % k)
    for k in sorted(set(DOCS) - keys):
        errs.append("DOCS names %s, which the schema does not define" % k)
    if errs:
        return None, None, errs
    text, w = render(schema, consts)
    for k in sorted(keys - w.used):
        errs.append("the example does not use schema key %s" % k)
    ex_text = json.dumps(example(), indent=2) + "\n"
    if json.loads(strip_comments(text)) != example():
        errs.append("the template without comments differs from the example")
    for i, line in enumerate(text.splitlines(), 1):
        if "//" in line and not line.lstrip().startswith("//"):
            errs.append("template line %d has a comment after a value" % i)
    return text, ex_text, errs


def _read(path):
    try:
        with open(path, encoding="utf-8") as f:
            return f.read().replace("\r\n", "\n")
    except OSError:
        return None


def check():
    """Errors as strings; empty when both committed files match a fresh generation."""
    text, ex_text, errs = build()
    if errs:
        return errs
    for path, want in ((TEMPLATE_PATH, text), (EXAMPLE_PATH, ex_text)):
        if _read(path) != want:
            errs.append("%s is stale: run python tools/gen_config_template.py"
                        % os.path.relpath(path, ROOT).replace(os.sep, "/"))
    return errs


def main(argv):
    if "--check" in argv:
        errs = check()
        for e in errs:
            print("  FAIL %s" % e)
        return 1 if errs else 0
    text, ex_text, errs = build()
    if errs:
        for e in errs:
            print("  FAIL %s" % e)
        return 1
    for path, data in ((TEMPLATE_PATH, text), (EXAMPLE_PATH, ex_text)):
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(data)
        print("wrote %s (%d bytes)" % (os.path.relpath(path, ROOT), len(data.encode("utf-8"))))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
