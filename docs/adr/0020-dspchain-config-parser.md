# ADR 0020: dspchain configuration parser (JSON to dspchain_cfg_t)
- Status: accepted (maintainer granted agent autonomy on 2026-12-03)
- Date: 2026-12-03
- Task: CFG-PARSE

## Context
ADR 0019 builds a chain from a validated `dspchain_cfg_t`. The configuration
arrives as JSON. `configs/schema.json` and `semantic_errors()` in
`tools/check.py` are the accept/reject authority; ADR 0004 fixes the parser
(pinned cJSON 1.7.18) and the 32 KB and depth-8 bounds.

## Decision
New public header `firmware/components/dspchain/include/dspchain_cfg.h`:

    dspchain_cfg_err_t dspchain_cfg_parse(const char *json, size_t len,
                                          dspchain_cfg_t *out);
    const char *dspchain_cfg_err_str(dspchain_cfg_err_t e);

Error codes `OK`, `E_PARAM`, `E_SCHEMA`, `E_RESOURCE`, named as in `check.py`.

- Core 0 only (cJSON allocates). No configuration content is logged (X2).
- A lexical pre-scan runs before cJSON: body 1..32768 bytes, nesting at most 8,
  strict JSON number grammar (cJSON alone accepts `01` and similar), no control
  characters in strings, no NUL. Trailing non-whitespace is rejected.
- Duplicate object keys are rejected (Python keeps the last one; rejecting is
  stricter and removes ambiguity).
- The whole document is schema-checked, protection and links included.
  Protection and links are not converted; their semantic rules (`E_PROTECT`,
  `E_LIMIT`) belong to PROT-STATIC.
- Semantic rules as in `check.py`: unique and declared pre channels, unique
  output id and slot, declared and non-repeated mix channels, biquad budget 96
  over pre, output and weighting filters (`E_RESOURCE`).
- Hardware rule added on top of the schema: at most 6 outputs and slots 0..5
  (ADR 0018, six DAC channels), otherwise `E_RESOURCE`. The schema keeps its
  wider 8 outputs and slots 0..31.
- On failure `*out` is zeroed, so a caller can never build from a half-parsed
  configuration (S2).
- Target: component `cjson` compiles the pinned submodule source; `dspchain`
  requires it privately, so its archive precedes ESP-IDF's `json` in the link.

## Alternatives considered
ESP-IDF's bundled `json` component: a different cJSON commit than ADR 0004
pins, so host and target would differ. A hand-written parser: more security
surface (ADR 0004).

## Consequences
`test_dspchain_cfg` runs every `configs/*.json` (parse, build, value spot
checks) and every `configs/invalid/*.json` (same code as `check.py` for
`E_SCHEMA`/`E_RESOURCE`; protection-only fixtures must parse OK and are listed
as deferred to PROT-STATIC).
