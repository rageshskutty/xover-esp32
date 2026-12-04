# ADR 0032: Documented configuration template on the admin page

Status: Accepted. The maintainer asked on 2026-12-04: "in the admin page there shall be a fully
documented template json ready to download with all the configuration parameters and example
configurations as required; this should help create a new file from the template and also reveal
all the parameters and its range of values or array of values etc".

## Context
- The configuration format is `configs/schema.json` (JSON v1) plus the semantic rules in
  `tools/check.py` and the firmware validator. The schema is the only machine-readable source of
  types, ranges, enums and array limits, and it carries almost no prose.
- Strict JSON has no comments, and the firmware parser (`dspchain_cfg_parse`) accepts strict JSON
  only. A document that explains every key next to it needs comments.
- Internal heap is short (ADR 0029). Web assets are embedded in flash and sent without a RAM copy.
- The admin server allows `ADMINWIN_IDF_MAX_ROUTES` (4) routes; three are in use.

## Decision
1. Format: JSON with whole-line `//` comments, file `web/config-template.jsonc`. A comment line
   never shares a line with a value, so deleting every line whose first non-blank characters are
   `//` gives strict JSON. Every key gets, at its first use, a comment with its meaning, required or
   optional, and a "Schema:" line (type, unit from the key suffix, range, enum values, array item
   limits, default). Protection keys also say that the value is an example, not a recommended limit.
   A header lists the rules beyond the schema (with the limits read from `tools/check.py` and
   `tools/protection_oracle.py`) and short recipes.
2. Generated, not hand-written: `tools/gen_config_template.py` writes the template and the same
   document without comments as `configs/example_template.json` (2-way stereo plus a sub, using every
   schema key). The prose for each key lives in the generator; all numbers and enums come from the
   schema.
3. Drift check: `tools/check.py` step "config template" fails when either committed file differs
   from a fresh generation, when a schema key has no prose, when prose names a key the schema does not
   have, or when the example does not use every key. `configs/example_template.json` is validated
   with the other examples (schema and semantics), by `test_dspchain_cfg` (firmware parser and
   build) and by `test_xocfg_validate` (admin validation, then locked like any committed block).
   `tools/test_gen_config_template.py` runs in CI.
4. Route: `GET /admin/template.jsonc` on the admin server (port 8080), with the same visibility as
   the admin page (window usable and client on the admin AP, else the unknown-path 404). It sends
   the flash constant with `Content-Type: text/plain; charset=utf-8` and
   `Content-Disposition: attachment; filename="xover-config-template.jsonc"`. No token: it reads
   nothing from the device and changes nothing. It uses the fourth and last admin route slot
   (compile-time assert).
5. The admin page links the download and offers "Download as plain JSON", which fetches the same
   file and drops the comment lines in the browser. Upload still takes strict JSON only.

## Consequences
- A schema change that adds or renames a key fails `tools/check.py` until the generator has prose for
  it and both files are regenerated; a range change only needs regeneration.
- The protection numbers in the template are examples. Real limits stay HUMAN-ONLY (S1, S4) and come
  from `docs/bringup-log.md`.
- About 17 KB more flash; no RAM, no public header change, no change to the protection lock, the
  admin gate or the upload path (S2, S4, S5 unchanged).
- A further admin route needs `ADMINWIN_IDF_MAX_ROUTES` raised first.
