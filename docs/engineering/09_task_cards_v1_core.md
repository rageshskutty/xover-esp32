# V1 task cards, part 1: host-testable core (waves 1 and 2)

Authority: ADR 0023 (decisions D1-D13), `08_v1_plan_hld.md` (graph, waves, common rules 1-11). Every card here is pure C11 with no ESP-IDF include and is fully host-tested. Executor prompt: `prompts/executor_v1.md`.

## How to read a card
- **Read only**: the exact files and symbols the executor may open. For a big file only the named symbols are in scope; find them with the grep anchor given. Do not read other files. If a needed fact is not in this list or in the card, stop (rule 10).
- **Create / Modify**: the only files the PR may change (plus the shared append-only files of HLD section 4.2).
- **API**: copy verbatim into the header. Comments may be added; names, types and order may not change.
- **Tests**: write these first, with these exact values and tolerances.
- Repository-wide conventions used by every test: `#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)`; each test file prints `PASS: <name>` and returns 0. Fixture paths: `CONFIGS_DIR` compile definition (see `host/CMakeLists.txt`, anchor `CONFIGS_DIR=`) and the generated `cfg_fixtures.h` (`CFG_VALID[]`, `CFG_INVALID[]`, anchor `cfg_fixtures.h`). Fixtures carry an `_expect` key that must be removed before parsing; copy `read_file` and `load_fixture` from `host/tests/test_dspprot_cfg.c` (lines 20-62).

---

## V1-01 PROT-STATIC: peak-gain cap and static response in C
- **Wave 1, model Sonnet, depends on nothing. Branch `task/V1-01-prot-static`. Est. 220 prod LOC.**
- **Objective:** C implementation of `check_peak_gain` of `tools/protection_oracle.py` (ADR 0017) plus the reusable per-output static bound evaluator (also used by V1-26).
- Note: the combined 96-biquad budget (ADR 0019 Q4) is already enforced by `dspchain_cfg_parse` (`DSPCHAIN_CFG_MAX_BIQUADS`); do not re-implement it.

**Read only**
| File | Symbols / lines |
|---|---|
| `tools/protection_oracle.py` | `PEAK_GAIN_CAP_DB`, `PEAK_GAIN_STEPS`, `PEAK_GAIN_GRID` (lines 34-37), `conservative_bound_db`, `evaluate_config`, `check_peak_gain` (lines 200-270) |
| `tools/protection_oracle_vectors.json` | key `peak_gain` only (7 vectors) |
| `firmware/components/dspchain/include/dspchain.h` | `dspchain_filter_t`, `dspchain_cfg_t`, `dspchain_out_cfg_t`, `dspchain_pre_t`, `dspchain_design_filter` |
| `firmware/components/dspblocks/include/dspblocks.h` | `dsp_sos_t`, `dsp_sos_eval` (line ~116) |
| `firmware/components/dspprot/CMakeLists.txt` | whole (small) |
| `host/CMakeLists.txt` | block anchored `add_library(dspprot STATIC` (about lines 300-345) |

**Create:** `firmware/components/dspprot/include/dspprot_static.h`, `firmware/components/dspprot/dspprot_static.c`, `host/tests/test_dspprot_static.c`.
**Modify:** `firmware/components/dspprot/CMakeLists.txt` (add the source), `host/CMakeLists.txt` (add `dspprot_static.c` to library `dspprot`; add test `test_dspprot_static` with `CONFIGS_DIR` and the generated include dir; link `dspprot dspchain_cfg`), `docs/api.md` (new section 2.2d, at most 12 lines), `docs/engineering/task_state.json` (V1-01 owns `test_dspprot_static`).

**API (`dspprot_static.h`, core 0 only, double allowed)**
```c
#include <stddef.h>
#include "dspchain.h"
#include "dspprot.h"

#define DSPPROT_STATIC_CAP_MAX_DB     18.0   /* ADR 0017, schema maximum */
#define DSPPROT_STATIC_GRID_STEPS     981U   /* floor(96 * log2(24000 / 20)) */
#define DSPPROT_STATIC_GRID_POINTS    983U   /* 20 * 2^(k/96), k = 0..981, then 24000 */

typedef enum {
    DSPPROT_STATIC_OK = 0,
    DSPPROT_STATIC_E_PARAM,    /* NULL, out index >= n_outputs, n_points 0 */
    DSPPROT_STATIC_E_RANGE,    /* a filter fails dspchain_design_filter */
    DSPPROT_STATIC_E_PROTECT   /* cap violated */
} dspprot_static_err_t;

typedef struct {
    double cap_db[DSPCHAIN_NUM_SLOTS]; /* per slot: record peak_gain_cap_db (default 18) */
    double limit_db;                   /* config peak_gain_limit_db, or 18 when absent */
} dspprot_static_limits_t;

/* Fills f_hz[0..DSPPROT_STATIC_GRID_POINTS-1]: f[k] = 20 * 2^(k/96) for k = 0..981, f[982] = 24000. */
void dspprot_static_grid(double f_hz[DSPPROT_STATIC_GRID_POINTS]);

/* Conservative bound of output cfg->out[out_index] in dB at each frequency:
 * 20*log10( sum_i |w_i| * |H_pre(ch_i)(f)| * |H_out(f)| * 10^(gain_db/20) ).
 * Pre chain of a channel without pre entry is 1. Polarity and delay ignored.
 * A magnitude of exactly 0 gives -400.0 dB. */
dspprot_static_err_t dspprot_static_bound_db(const dspchain_cfg_t *cfg, size_t out_index,
                                             const double *f_hz, size_t n_points,
                                             double *bound_db);

/* ADR 0017. E_PROTECT if: limit_db not finite or > 18; for any configured output,
 * its slot's cap_db not finite or > 18, or limit_db > cap_db, or
 * max over the grid of bound_db > min(cap_db, limit_db). max_db (optional, may be NULL)
 * receives the per-output maxima, index = out_index, unused entries -400.0. */
dspprot_static_err_t dspprot_static_check(const dspchain_cfg_t *cfg,
                                          const dspprot_static_limits_t *lim,
                                          double max_db[DSPCHAIN_MAX_OUTPUTS]);
const char *dspprot_static_err_str(dspprot_static_err_t e); /* "OK","E_PARAM","E_RANGE","E_PROTECT" */
```

**Algorithm**
1. Grid: `f = 20.0 * pow(2.0, (double)k / 96.0)`, last point exactly `24000.0`.
2. For each filter: `dspchain_design_filter(&f, &sos)`; non-OK -> `E_RANGE`. Magnitude per frequency: `dsp_sos_eval(&sos, 1, 48000.0, f, &re, &im)`, `|H| = sqrt(re*re + im*im)`; a list's magnitude is the product over its filters.
3. `bound = 0; for each mix entry i: bound += fabs(w_i) * pre_mag(ch_i, f) * out_mag(f)`; multiply by `pow(10, gain_db/20)`; `db = bound > 0 ? 20*log10(bound) : -400.0`.
4. `dspprot_static_check`: compare as in step "API". Comparison is `>` (equal passes).

**Tests first (`test_dspprot_static.c`)**
Build `dspchain_cfg_t` by hand: one input L (`inputs={0}`), one output slot 0, mix `{L, 1.0}`, polarity 1, delay 0. For each `peak_gain` vector: filters from the vector, `gain_db = output_gain_db` (default 0), `lim.cap_db[0] = record_cap_db` (default 18), `lim.limit_db = limit_db` (default 18).
| vector | max_db[0] (tol 0.02 dB) | code |
|---|---|---|
| three_stacked_boosts_rejected | 35.9996 | E_PROTECT |
| separate_boosts_accepted | 12.1586 | OK |
| single_boost_accepted | 11.9999 | OK |
| boost_plus_gain_rejected | 23.9999 | E_PROTECT |
| lower_config_cap_enforced | 14.9999 | E_PROTECT |
| lower_config_cap_accepts_in_limit | 9.9999 | OK |
| config_cannot_raise_record_cap | (not checked) | E_PROTECT |
Grid: `f[0] == 20.0`, `f[981] == 20*2^(981/96)` within 1e-9 relative, `f[982] == 24000.0`, strictly increasing.
Examples through `dspchain_cfg_parse` (`CONFIGS_DIR`), limits all 18: max_db per output (tol 0.05): `example_2way_sub.json` outputs in file order: -3.5266, -0.5266, -0.5266, code OK; `example_lr_difference.json`: 6.0206 OK; `example_weight_boundaries.json`: 12.0412, 12.0412 OK; `example_lr4_lowpass.json`: -0.0139 OK.
Limits: `limit_db = NAN` -> E_PROTECT; `limit_db = 18.0001` -> E_PROTECT; `cap_db[0] = 18.0` and `limit_db = 18.0` with a 0 dB chain -> OK. NULL cfg -> E_PARAM; `out_index = n_outputs` -> E_PARAM. Error strings exact.
**Expected baseline:** compile failure (header missing).
**Acceptance:** table above passes; check.py PASS; host suite green; target build green (CI).
**Rules:** C2, C4, C5, R4, V3.
**Stop:** any vector differs by more than its tolerance after one fix attempt (report both numbers, do not widen).

---

## V1-02 PROT-GD: weighting group-delay check (ADR 0014 section 3 design rule)
- **Wave 2, model Sonnet, depends on V1-01 (same file). Branch `task/V1-02-prot-gd`. Est. 80 C + 30 Python LOC.**
- **Objective:** reject a protection record whose weighting group delay at 20 Hz exceeds `(L - A) / fs` = 10.0 ms, in Python (`check.py`, oracle) and in C.

**Read only**
| File | Symbols / lines |
|---|---|
| `tools/protection_oracle.py` | `design_filter` (line ~164), `filter_response`, module constants (lines 1-40) |
| `tools/check.py` | `semantic_errors` (line 31-90) only |
| `tools/test_protection_oracle.py` | first test function, to copy its style |
| `firmware/components/dspprot/include/dspprot.h` | `XOVER_LIMITER_LOOKAHEAD_SAMPLES`, `XOVER_LIMITER_ATTACK_SAMPLES`, `dspprot_cfg_t`, `dspprot_out_cfg_t` |
| `firmware/components/dspprot/include/dspprot_static.h` | whole (V1-01) |
| `configs/invalid/hold_above_max.json` | whole, as the template of a new fixture |

**Create:** `configs/invalid/weighting_group_delay_too_long.json`.
**Modify:** `tools/protection_oracle.py` (add `weighting_group_delay_ms`), `tools/check.py` (one rule in `semantic_errors`), `tools/test_protection_oracle.py` (tests), `dspprot_static.h/.c`, `host/tests/test_dspprot_static.c`, `docs/adr/0014-firmware-protection-contract.md` (one line in "Open decisions": the planned check now exists, cite V1-02), `docs/api.md` 2.2d (2 lines).

**Python**
```python
GD_MAX_MS = 10.0  # (576 - 96) / 48 kHz, ADR 0014 section 3
def weighting_group_delay_ms(filters, f_hz=20.0, fs_hz=FS_HZ):
    """Sum of section group delays (scipy.signal.group_delay) at f_hz, in ms."""
```
`semantic_errors`: for each protection record, if `weighting_group_delay_ms(rec["weighting"]["filters"]) > 10.0` append `"E_PROTECT: output %s weighting group delay %.3f ms at 20 Hz exceeds 10 ms"`. Place it inside the existing `if protection is not None:` loop over records.

**C API (append to `dspprot_static.h`)**
```c
#define DSPPROT_GD_F_HZ   20.0
#define DSPPROT_GD_MAX_MS ((double)(XOVER_LIMITER_LOOKAHEAD_SAMPLES - XOVER_LIMITER_ATTACK_SAMPLES) * 1000.0 / 48000.0)
/* Group delay in ms of the cascade at f_hz (sum of sections). Empty list gives 0. */
dspprot_static_err_t dspprot_static_group_delay_ms(const dspchain_filter_t *f, size_t n,
                                                   double f_hz, double *gd_ms);
/* E_PROTECT if any output's weighting group delay at 20 Hz > DSPPROT_GD_MAX_MS. */
dspprot_static_err_t dspprot_static_check_gd(const dspprot_cfg_t *p);
```
Formula per section, in samples, with `w = 2*pi*f/48000`, `z^-k = cos(kw) - j sin(kw)`, `b = {b0,b1,b2}` as double, `a = {1, (double)a1 + (double)da1, (double)a2 + (double)da2}`:
`tau = Re( sum_k k*b_k*z^-k / sum_k b_k*z^-k ) - Re( sum_k k*a_k*z^-k / sum_k a_k*z^-k )`; `gd_ms = tau * 1000 / 48000`.

**Tests** (C and Python, same values; tolerance 0.02 ms; filter `q` 0.7071, `gain_db` 0 unless stated)
| weighting | gd ms at 20 Hz | verdict |
|---|---|---|
| empty | 0.0 | pass |
| lp2 30 Hz | 9.0495 | pass |
| lp2 50 Hz | 5.0915 | pass |
| lp2 80 Hz | 2.9777 | pass |
| lp2 25 Hz | 10.4747 | reject |
| lp2 20 Hz | 11.2539 | reject |
| two lp2 30 Hz | 18.0991 | reject |
| lp1 20 Hz | 3.9789 | pass |
| peq 1000 Hz q 1 +6 dB | -0.1120 | pass |
New fixture: copy of `hold_above_max.json` with `hold_ms` restored to 20 and the first record's weighting `[{"type":"lp2","f_hz":25,"q":0.7071,"gain_db":0}]`, `_expect` `E_PROTECT`. All existing fixtures and examples keep their codes (`python tools/check.py` proves it).
**Rules:** C2, C7, S6, V3, X1. **Stop:** an existing example or fixture changes verdict.

---

## V1-03 CFG-STORE: A/B configuration record (pure)
- **Wave 1, model Sonnet, depends on nothing. Branch `task/V1-03-cfg-store`. Est. 200 prod LOC.**
- **Objective:** ADR 0023 D5 record format, save and load over an injected flash shim, power-loss safe.

**Read only**
| File | Symbols |
|---|---|
| `docs/adr/0023-v1-application-integration.md` | section D5 |
| `firmware/components/protstore/include/prot_store.h` | `prot_store_crc32` (contract only), seq wrap comment |
| `firmware/components/protstore/prot_store.c` | function `seq_newer` or the wrap-safe compare (grep `int32_t)`) |
| `host/tests/test_config_slot.c` | whole (stub to be replaced) |

**Create:** `firmware/components/xocfg/{CMakeLists.txt, include/cfgstore.h, cfgstore.c}`.
**Modify:** `host/tests/test_config_slot.c` (replace content), `host/CMakeLists.txt` (library `xocfg_store` from `cfgstore.c`, test `test_config_slot`), `firmware/CMakeLists.txt` (`xocfg` in the `-Werror` list), `task_state.json` (V1-03 owns `test_config_slot`; remove it from `deferred_tests`), `docs/api.md` section 2.5.
Firmware `CMakeLists.txt`: `idf_component_register(SRCS "cfgstore.c" INCLUDE_DIRS "include")` (V1-12/13/14 append sources and REQUIRES).

**API (`cfgstore.h`)**
```c
#include <stddef.h>
#include <stdint.h>
#define CFGSTORE_MAGIC            UINT32_C(0x31464358) /* "XCF1" */
#define CFGSTORE_SCHEMA           1U
#define CFGSTORE_HDR_BYTES        32U
#define CFGSTORE_MARKER_OFF       20U
#define CFGSTORE_MARKER_STAGED    UINT32_C(0xFFFFFFFF)
#define CFGSTORE_MARKER_COMMITTED UINT32_C(0x00000000)
#define CFGSTORE_PAYLOAD_MAX      32768U
#define CFGSTORE_SLOT_BYTES       (CFGSTORE_HDR_BYTES + CFGSTORE_PAYLOAD_MAX)
#define CFGSTORE_CHUNK            256U   /* stack buffer for streamed CRC and verify */

typedef enum { CFGSTORE_OK = 0, CFGSTORE_E_PARAM, CFGSTORE_E_NONE, CFGSTORE_E_IO,
               CFGSTORE_E_VERIFY } cfgstore_err_t;
/* All callbacks return 0 on success. write has NOR semantics: it can only clear bits. */
typedef struct {
    void *ctx;
    int (*read)(void *ctx, uint8_t slot, size_t off, void *buf, size_t len);
    int (*erase)(void *ctx, uint8_t slot);                    /* whole slot to 0xFF */
    int (*write)(void *ctx, uint8_t slot, size_t off, const void *buf, size_t len);
} cfgstore_io_t;
typedef struct { uint8_t slot; uint32_t seq; uint32_t len; uint32_t crc32; } cfgstore_info_t;

uint32_t cfgstore_crc32_update(uint32_t crc, const uint8_t *p, size_t n); /* start 0, IEEE reflected */
/* Loads the committed record with the newest seq into buf (cap >= its len). */
cfgstore_err_t cfgstore_load(const cfgstore_io_t *io, uint8_t *buf, size_t cap, cfgstore_info_t *info);
/* Writes doc as the new committed record into the slot not holding the active one. */
cfgstore_err_t cfgstore_save(const cfgstore_io_t *io, const uint8_t *doc, size_t len, cfgstore_info_t *info);
const char *cfgstore_err_str(cfgstore_err_t e); /* "OK","E_PARAM","E_NONE","E_IO","E_VERIFY" */
```
`cfgstore_crc32_update(0, "123456789", 9) == 0xCBF43926`; chaining two calls equals one call.

**Algorithm**
- `slot_valid(slot)`: read 32-byte header; magic, schema, reserved16 == 0, `1 <= len <= 32768`, marker == 0; CRC over header bytes 0..15 then payload streamed in `CFGSTORE_CHUNK` pieces equals header CRC.
- `load`: evaluate both slots. None valid -> `E_NONE`. One -> it. Both: `(int32_t)(seqA - seqB) > 0` picks A, `< 0` picks B; equal seq: same len and CRC -> slot 0, else `E_NONE`. `cap < len` -> `E_PARAM`. Read payload into buf.
- `save`: `len` 0 or above 32768 or NULL -> `E_PARAM`. Active = load result (no buffer: validate only); none -> target 0, seq 1; else target = 1 - active slot, seq = active seq + 1. `erase(target)`; write header with marker `0xFFFFFFFF` and reserved bytes 24..31 = 0xFF; write payload at offset 32; read back header and payload in chunks and compare (mismatch -> `E_VERIFY`); write 4 zero bytes at offset 20; read back the marker (not 0 -> `E_VERIFY`). Any callback error -> `E_IO`.

**Tests first (`test_config_slot.c`)** RAM shim: two `uint8_t[CFGSTORE_SLOT_BYTES]`, erase = memset 0xFF, write = `dst[i] &= src[i]`, plus a "fail after N written bytes" counter (writes the first N bytes then returns -1) and a "corrupt byte k on write" flag.
1. Fresh (all 0xFF): load -> E_NONE.
2. save "doc1" -> OK, info {slot 0, seq 1, len 4}; load -> "doc1".
3. save "doc22" -> slot 1 seq 2; load -> "doc22". save "doc333" -> slot 0 seq 3.
4. Power loss: commit A = 100 bytes `'A'`, then for every N from 0 to 32 + 100 + 4 - 1 (every byte of header, payload and marker of B): fresh copy of the store, save B with fail-after-N -> returns E_IO, load returns A, seq 1. Count iterations = 136.
5. Bit flips: commit A only; for every bit of bytes 0..19 and of the payload: flip, load -> E_NONE, flip back. For each bit of the marker set to 1: load -> E_NONE.
6. Wrap: slot 0 seq 0xFFFFFFFF, slot 1 seq 0 (both committed, built with an encoder helper in the test) -> slot 1 wins.
7. Equal seq, different payload -> E_NONE; equal seq, same payload -> slot 0.
8. Verify: corrupt-on-write flag at payload byte 5 -> save returns E_VERIFY, load returns the previous record.
9. `cap` smaller than len -> E_PARAM; NULL io -> E_PARAM; len 0 and 32769 -> E_PARAM.
**Rules:** C2, C4, R3 n/a, V3, S2 (missing means none). **Stop:** none expected.

---

## V1-04 APP-SM: application state machine and transaction gate
- **Wave 1, model Sonnet, depends on nothing. Branch `task/V1-04-app-sm`. Est. 220 prod LOC.**
- **Objective:** HLD section 3.3 as a pure, table-driven state machine with the ADR 0011 transaction gate and the D6 commit rate limit.

**Read only:** `docs/engineering/08_v1_plan_hld.md` section 3.3; `docs/adr/0023-...md` D6; `host/tests/test_app_state_machine.c` (stub to replace).
**Create:** `firmware/components/xoapp/{CMakeLists.txt, include/appsm.h, appsm.c}`.
**Modify:** `host/tests/test_app_state_machine.c` (replace), `host/CMakeLists.txt` (library `xoapp_pure` from `appsm.c`; test), `firmware/CMakeLists.txt` (`xoapp` in `-Werror` list), `task_state.json` (owns `test_app_state_machine`, removed from `deferred_tests`), `docs/api.md` section 2.6.

**API (`appsm.h`)**
```c
#include <stdbool.h>
#include <stdint.h>
#define APPSM_COMMIT_MIN_INTERVAL_MS 10000U   /* ADR 0023 D6 */
typedef enum { APP_BOOT = 0, APP_UNPROVISIONED, APP_NO_CONFIG, APP_MUTED, APP_RUN,
               APP_APPLYING, APP_ADMIN, APP_FAULT } appsm_state_t;
typedef enum { APPSM_EV_PROT_NONE = 0, APPSM_EV_PROT_OK, APPSM_EV_CFG_NONE, APPSM_EV_CFG_INVALID,
               APPSM_EV_CFG_OK, APPSM_EV_ACTIVATE_ACK, APPSM_EV_ACTIVATE_TIMEOUT,
               APPSM_EV_ADMIN_OPEN, APPSM_EV_ADMIN_CLOSED, APPSM_EV_FAULT } appsm_event_t;
typedef enum { APPSM_TX_NONE = 0, APPSM_TX_APPLY, APPSM_TX_COMMIT, APPSM_TX_ADMIN_COMMIT } appsm_tx_t;
typedef enum { APPSM_OUT_REJECTED = 0, APPSM_OUT_ACKED, APPSM_OUT_TIMEOUT, APPSM_OUT_DONE,
               APPSM_OUT_FAILED } appsm_outcome_t;
typedef enum { APPSM_OK = 0, APPSM_E_PARAM, APPSM_E_STATE, APPSM_E_BUSY } appsm_err_t;
typedef struct {
    appsm_state_t state;
    appsm_state_t before_tx;   /* state to return to on APPLY rejected */
    appsm_tx_t tx;             /* active transaction, NONE if the gate is free */
    bool prot_ok;
    bool have_last_commit;
    uint32_t last_commit_ms;
} appsm_t;
void appsm_init(appsm_t *sm);                                   /* BOOT, gate free */
appsm_err_t appsm_event(appsm_t *sm, appsm_event_t ev);
appsm_err_t appsm_tx_begin(appsm_t *sm, appsm_tx_t tx, uint32_t now_ms);
appsm_err_t appsm_tx_end(appsm_t *sm, appsm_tx_t tx, appsm_outcome_t out, uint32_t now_ms);
const char *appsm_state_str(appsm_state_t s);  /* "BOOT","UNPROVISIONED","NO_CONFIG","MUTED","RUN","APPLYING","ADMIN","FAULT" */
```

**Event table** (unlisted pairs return `APPSM_E_STATE` and change nothing; `EV_FAULT` from any state -> `FAULT`, OK; in `FAULT` every other event returns E_STATE and stays)
| state | event | next |
|---|---|---|
| BOOT | PROT_NONE | UNPROVISIONED |
| BOOT | PROT_OK | BOOT, `prot_ok = true` |
| BOOT (prot_ok) | CFG_NONE / CFG_INVALID | NO_CONFIG |
| BOOT (prot_ok) | CFG_OK | MUTED |
| BOOT (!prot_ok) | CFG_* | E_STATE |
| MUTED | ACTIVATE_ACK | RUN |
| MUTED, APPLYING | ACTIVATE_TIMEOUT | FAULT |
| UNPROVISIONED, NO_CONFIG, MUTED, RUN, APPLYING | ADMIN_OPEN | ADMIN (an active APPLY/COMMIT tx is cancelled: `tx = NONE`) |
| ADMIN | ADMIN_CLOSED | BOOT, `prot_ok = false` |
`APPLYING` leaves only through `appsm_tx_end` or ADMIN_OPEN/FAULT/TIMEOUT.

**Transactions**
| tx | allowed states at begin | effect of begin | end outcomes |
|---|---|---|---|
| APPLY | RUN, MUTED, NO_CONFIG | `before_tx = state`, state APPLYING | REJECTED -> before_tx; ACKED -> RUN; TIMEOUT -> FAULT |
| COMMIT | RUN, MUTED | none | DONE -> record `last_commit_ms = now`; FAILED -> nothing |
| ADMIN_COMMIT | ADMIN | none | DONE / FAILED -> state stays ADMIN |
Begin order of checks: NULL -> E_PARAM; `tx` not one of the three -> E_PARAM; gate busy -> E_BUSY; state FAULT -> E_BUSY; state not allowed -> E_STATE; COMMIT with `have_last_commit` and `(uint32_t)(now - last_commit_ms) < 10000` -> E_BUSY. `tx_end` with `tx` different from the active one -> E_STATE; an outcome not listed for that tx -> E_PARAM. Every `tx_end` frees the gate, including errors E_PARAM (gate freed, state unchanged).

**Tests first** (each row one assertion; exact)
1. init -> BOOT, gate free; `appsm_state_str` of all 8 states.
2. BOOT+PROT_NONE -> UNPROVISIONED; UNPROVISIONED+CFG_OK -> E_STATE.
3. BOOT+CFG_OK before PROT_OK -> E_STATE; PROT_OK, CFG_OK -> MUTED; ACTIVATE_ACK -> RUN.
4. BOOT, PROT_OK, CFG_INVALID -> NO_CONFIG; APPLY begin OK -> APPLYING; second APPLY begin -> E_BUSY; COMMIT begin -> E_BUSY; end REJECTED -> NO_CONFIG.
5. RUN: APPLY begin, end ACKED -> RUN; APPLY begin, end TIMEOUT -> FAULT; then any begin -> E_BUSY; FAULT + ADMIN_OPEN -> E_STATE, state FAULT.
6. Commit rate: RUN, COMMIT begin t=0, end DONE t=100; begin t=5000 -> E_BUSY; begin t=10100 -> OK; end FAILED t=10200; begin t=10300 -> OK (failed commit does not move the timer); wrap: last 0xFFFFF000, now 0x00001000 (8192 ms later) -> E_BUSY, now 0x00002000 + 6000 -> OK.
7. ADMIN: RUN+ADMIN_OPEN -> ADMIN; APPLY begin -> E_STATE; ADMIN_COMMIT begin OK, end DONE -> ADMIN; ADMIN_CLOSED -> BOOT with prot_ok false.
8. APPLY in progress + ADMIN_OPEN -> ADMIN and gate free.
9. tx_end with wrong tx -> E_STATE; NULL -> E_PARAM.
**Rules:** C2, C4, S2, V3, C8. **Stop:** none expected.

---

## V1-05 MUTE-POLICY: DAC mute pin predicate
- **Wave 1, model Haiku, depends on nothing. Branch `task/V1-05-mute-policy`. Est. 40 prod LOC.**
- **Read only:** ADR 0023 D4; `dspchain.h` enum `dspengine_state_t`.
- **Create:** `firmware/components/xoapp/include/xomute.h`, `firmware/components/xoapp/xomute.c`, `host/tests/test_xomute.c`. If V1-04 is not merged yet, also create `firmware/components/xoapp/CMakeLists.txt` with `SRCS "xomute.c"`; otherwise append the source. Host: add `xomute.c` to library `xoapp_pure` (create it if absent). Test `test_xomute`, owned by V1-05.
```c
#include <stdbool.h>
#include "dspchain.h"
typedef struct {
    bool prot_loaded;          /* committed protection record loaded */
    bool cfg_valid;            /* active configuration passed full validation */
    dspengine_state_t engine;  /* dspengine_state() */
    bool activating;           /* app is about to request activation (D4 unmute order) */
    bool admin_mute;           /* adminwin_idf_mute_required() */
    bool fault;                /* app FAULT latched */
} xomute_in_t;
/* true = drive XOVER_PIN_DAC_MUTE_N high (unmuted). NULL gives false. */
bool xomute_pin_high(const xomute_in_t *in);
```
Rule: `base = prot_loaded && cfg_valid && !admin_mute && !fault`; result `base && (engine == RAMP_UP || engine == RUN || engine == RAMP_DOWN || (engine == MUTED && activating))`. FAULT engine state is always false.
**Tests:** exhaustive loop over 2^5 bools x 5 engine states = 160 cases; exactly 7 return true (3 with `activating` false, 4 with it true); assert each of the 7 explicitly; NULL -> false.
**Rules:** C2, C4, S2, V3, C8.

---

## V1-06 FEED: block feeder (RT) and public `tdm_pack.h`
- **Wave 1, model Sonnet, depends on nothing. Branch `task/V1-06-feed`. Est. 160 prod LOC.**
- **Objective:** one 64-frame block: stereo s24 input -> engine -> Q31 -> lane 0 and lane 1 words (ADR 0023 D2, D3). No ESP-IDF.

**Read only**
| File | Symbols |
|---|---|
| `firmware/components/dspchain/include/dspchain.h` | `DSPCHAIN_*` constants, `dspengine_t`, `dspengine_process`, `dspengine_float_to_i32`, `dspengine_set_protect`, `dspengine_request_activate`, `dspengine_init` |
| `firmware/components/tdmout/internal/tdm_pack.h` | whole (moved by this card) |
| `firmware/components/tdmout/CMakeLists.txt` | whole |
| `host/tests/test_dspengine.c` | helpers `build` (line ~101), `cfg_two_outputs` (~118), `hook_nop` (~159) to copy |
| `host/CMakeLists.txt` | blocks anchored `add_library(tdm_pack STATIC` and `add_library(dspchain STATIC` |
| `tools/check.py` | `scan_rt_text` (line ~145) to know the RT rules |

**Moves:** `git mv firmware/components/tdmout/internal/tdm_pack.h firmware/components/tdmout/include/tdm_pack.h`; fix includes in `tdm_pack.c`, `host/tests/test_tdm_pack.c` and the host include dirs. C5: ADR 0023 D3 is the ADR; add 3 lines to `docs/api.md` 2.4.
**Create:** `firmware/components/dspfeed/{CMakeLists.txt, include/dspfeed.h, dspfeed_rt.c}`, `host/tests/test_dspfeed.c`. Firmware `REQUIRES dspchain tdmout`. Host: library `dspfeed` (links `dspchain tdm_pack`), test `test_dspfeed` inside `if(NOT MSVC)`.

**API (`dspfeed.h`)**
```c
#include <stddef.h>
#include <stdint.h>
#include <stdatomic.h>
#include "dspchain.h"
#include "tdm_pack.h"
#define DSPFEED_FRAMES      DSPCHAIN_BLOCK_FRAMES                 /* 64 */
#define DSPFEED_S24_SCALE   (1.0f / 8388608.0f)
#define DSPFEED_LANE0_WORDS (DSPFEED_FRAMES * TDM_PACK_LANE0_SLOTS) /* 256 */
#define DSPFEED_LANE1_WORDS (DSPFEED_FRAMES * TDM_PACK_LANE1_SLOTS) /* 128 */
typedef struct { int32_t left, right; } dspfeed_frame_t; /* layout of audiosrc_frame_t */
typedef struct {
    float in[DSPCHAIN_MAX_INPUTS][DSPFEED_FRAMES];
    float out[DSPCHAIN_NUM_SLOTS][DSPFEED_FRAMES];
    int32_t q31[DSPCHAIN_NUM_SLOTS][DSPFEED_FRAMES];
    int32_t lane0[DSPFEED_LANE0_WORDS];
    int32_t lane1[DSPFEED_LANE1_WORDS];
    _Atomic(uint32_t) underrun_blocks;
} dspfeed_t;
void dspfeed_init(dspfeed_t *f);          /* all buffers 0, counter 0 */
/* RT. frames may be NULL only if n_in == 0. n_in > 64 or f/e NULL -> DSPCHAIN_E_PARAM and
 * lane0/lane1 all zero. n_in < 64 counts one underrun; missing frames are zero. */
dspchain_err_t dspfeed_process_block(dspfeed_t *f, dspengine_t *e,
                                     const dspfeed_frame_t *frames, size_t n_in);
uint32_t dspfeed_underruns(const dspfeed_t *f);
```
Steps: zero `in` (6 x 64); `in[0][i] = (float)frames[i].left * DSPFEED_S24_SCALE`, `in[1][i] = right`; `dspengine_process(e, in, out, 64)`; `dspengine_float_to_i32(out[s], q31[s], 64)` for s 0..5; `tdm_pack_4slot({q31[0..3]}, 4, 64, lane0, 256)`; `tdm_pack_2slot({q31[4], q31[5]}, 2, 64, lane1, 128)`. Pack failures cannot happen with these arguments; if one returns -1, zero both lanes and return `DSPCHAIN_E_PARAM`.

**Tests first (`test_dspfeed.c`)**
1. Fresh engine (MUTED, no hook): input left 4194304, right -2097152 for 64 frames -> every lane word exactly 0.
2. Chain: inputs {L, R}; output slot 0 mix {L, 1.0}; output slot 4 mix {R, 1.0}; gain 0 dB, polarity 1, delay 0, no filters. Hook `hook_nop` covering mask `0x11`, ceilings 1.0f. Activate; run 20 blocks (ramp is 1000 frames < 16 blocks) with the same input. In block 20: `lane0[f*4+0] == 1073741824` and `lane1[f*2+0] == -536870912` for all f; all other words 0.
3. Short read `n_in = 10` in RUN: `lane0[f*4+0] == 1073741824` for f < 10 and 0 for f >= 10; underruns == 1. `n_in = 64` does not increment.
4. `n_in = 65` -> E_PARAM, lanes all 0. NULL f -> E_PARAM.
5. Left = 8388607 -> q31 == 2147483392 (0.99999988 * 2^31 truncated); left = -8388608 -> INT32_MIN.
`check.py` RT scan must pass on `dspfeed_rt.c`.
**Rules:** R1, R2, R3, C5, S7. **Stop:** the tdm_pack move breaks the target build in a way that needs a `tdmout.c` logic change.

---

## V1-07 TOKEN: upload token format and check
- **Wave 1, model Haiku, depends on nothing. Branch `task/V1-07-token`. Est. 80 prod LOC.**
- **Read only:** ADR 0023 D9; `firmware/components/adminwin/include/admin_window.h` declaration of `adminwin_secret_equal` (line ~147, contract only); `host/tests/test_token_auth.c` (stub to replace); `host/CMakeLists.txt` block `add_library(adminwin STATIC`.
- **Create:** `firmware/components/xosec/{CMakeLists.txt, include/xosec.h, xosec.c}`. Firmware `REQUIRES adminwin`. Host library `xosec` links `adminwin`. Replace `test_token_auth.c`; V1-07 owns it (remove from `deferred_tests`). `docs/api.md` section 2.7.
```c
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define XOSEC_TOKEN_BYTES 32U
#define XOSEC_TOKEN_HEX   64U
#define XOSEC_BEARER_PREFIX "Bearer "
typedef enum { XOSEC_OK = 0, XOSEC_E_PARAM, XOSEC_E_FORMAT, XOSEC_E_NOTOKEN, XOSEC_E_AUTH } xosec_err_t;
/* Exactly 64 chars [0-9a-fA-F] -> 32 bytes. Anything else E_FORMAT, out zeroed. */
xosec_err_t xosec_hex_to_token(const char *hex, size_t len, uint8_t out[XOSEC_TOKEN_BYTES]);
/* Lower-case hex, NUL terminated (65 bytes). */
void xosec_token_to_hex(const uint8_t tok[XOSEC_TOKEN_BYTES], char out[XOSEC_TOKEN_HEX + 1U]);
/* have_token false -> E_NOTOKEN. header must be exactly "Bearer " + 64 hex (len 71), else E_AUTH.
 * Compare with adminwin_secret_equal. Match -> OK, else E_AUTH. NULL header -> E_AUTH. */
xosec_err_t xosec_check_bearer(const uint8_t stored[XOSEC_TOKEN_BYTES], bool have_token,
                               const char *header, size_t len);
const char *xosec_err_str(xosec_err_t e); /* "OK","E_PARAM","E_FORMAT","E_NOTOKEN","E_AUTH" */
```
**Tests:** token bytes 0x00..0x1F; hex `"000102...1f"`; round trip; upper-case hex accepted and equal; 63 and 65 chars -> E_FORMAT; a `g` -> E_FORMAT; bearer correct -> OK; one nibble changed -> E_AUTH; `"bearer "` lower-case prefix -> E_AUTH; extra trailing space (len 72) -> E_AUTH; have_token false with a correct header -> E_NOTOKEN; NULL header -> E_AUTH.
**Rules:** C2, C4, X2 (no token printing in tests' failure output beyond index), V3, C8.

---

## V1-08 CONSOLE-PARSE: USB console line parser
- **Wave 1, model Haiku, depends on nothing. Branch `task/V1-08-console-parse`. Est. 150 prod LOC.**
- **Read only:** ADR 0023 D10.
- **Create:** `firmware/components/xocons/{CMakeLists.txt, include/xocons_parse.h, xocons_parse.c}`, `host/tests/test_xocons_parse.c` (owned by V1-08). Host library `xocons_parse`.
```c
#include <stddef.h>
#include <stdint.h>
#define XOCONS_LINE_MAX 160U
#define XOCONS_SSID_MAX 32U
#define XOCONS_PASS_MAX 64U
typedef enum { XOCONS_CMD_NONE = 0, XOCONS_CMD_HELP, XOCONS_CMD_STATUS, XOCONS_CMD_WIFI_SET,
               XOCONS_CMD_WIFI_CLEAR, XOCONS_CMD_TOKEN_SET, XOCONS_CMD_TOKEN_GEN,
               XOCONS_CMD_TOKEN_CLEAR, XOCONS_CMD_ADMIN_ARM, XOCONS_CMD_REBOOT } xocons_cmd_t;
typedef struct {
    xocons_cmd_t cmd;
    char ssid[XOCONS_SSID_MAX + 1U];
    char pass[XOCONS_PASS_MAX + 1U];
    char token_hex[64U + 1U];
} xocons_req_t;
typedef enum { XOCONS_OK = 0, XOCONS_E_PARAM, XOCONS_E_UNKNOWN, XOCONS_E_ARGS, XOCONS_E_TOO_LONG } xocons_err_t;
/* line need not be NUL terminated. On error *out is zeroed. */
xocons_err_t xocons_parse_line(const char *line, size_t len, xocons_req_t *out);
const char *xocons_help_text(void); /* one line per command, no secrets */
```
Rules: `len > 160` -> E_TOO_LONG. Strip trailing `\r`/`\n`. Words split on one or more spaces; leading spaces ignored. Every byte must be 0x20..0x7E after stripping, else E_ARGS. Empty -> OK with CMD_NONE. Commands (lower-case exact): `help`, `status`, `wifi set <ssid> [<pass>]` (ssid 1..32, pass 0..64 bytes, no spaces in either), `wifi clear`, `token set <64 hex>` (exactly 64 hex chars, else E_ARGS), `token gen`, `token clear`, `admin arm`, `reboot`. Wrong word count -> E_ARGS. Unknown first word or unknown sub-word -> E_UNKNOWN.
**Tests (table):** `""` NONE; `"help\r\n"` HELP; `"  status"` STATUS; `"wifi set home secret123"` ssid/pass; `"wifi set home"` pass ""; ssid of 33 chars E_ARGS; pass of 65 chars E_ARGS; `"wifi set a b c"` E_ARGS; `"token set " + 64*'a'` OK; 63 hex E_ARGS; `"token set " + 63*'a' + "g"` E_ARGS; `"admin arm"` ADMIN_ARM; `"admin"` E_ARGS; `"Admin arm"` E_UNKNOWN; `"format"` E_UNKNOWN; 161-byte line E_TOO_LONG; byte 0x07 inside E_ARGS; out zeroed after each error.
**Rules:** C2, C4, X2, X3, V3.

---

## V1-09 HTTP-REQ: routes, bounds, auth header, error map
- **Wave 1, model Sonnet, depends on nothing. Branch `task/V1-09-http-req`. Est. 180 prod LOC.**
- **Read only:** ADR 0023 D8 (endpoint and error tables); `host/tests/test_request_bounds.c` (stub to replace); `firmware/components/xoweb/{CMakeLists.txt, include/xoweb.h, xoweb.c}` (tiny; `xoweb.h` TODO(T11) line is removed by this card).
- **Create:** `firmware/components/xoweb/include/xoweb_req.h`, `firmware/components/xoweb/xoweb_req.c`. Modify `xoweb/CMakeLists.txt` (add source), `xoweb.h` (drop the TODO, keep the header, declare nothing new), replace `test_request_bounds.c` (owned by V1-09, removed from `deferred_tests`), host library `xoweb_req`. CODEOWNERS path: S6 test = an over-size and a wrong-media request are rejected. `docs/api.md` section 4 gets the endpoint table of D8.
```c
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define XOWEB_BODY_MAX 32768U
typedef enum { XOWEB_M_GET = 0, XOWEB_M_PUT, XOWEB_M_POST, XOWEB_M_OTHER } xoweb_method_t;
typedef enum { XOWEB_ROUTE_UNKNOWN = 0, XOWEB_ROUTE_INDEX, XOWEB_ROUTE_STATUS, XOWEB_ROUTE_CONFIG_GET,
               XOWEB_ROUTE_CONFIG_PUT, XOWEB_ROUTE_CONFIG_COMMIT, XOWEB_ROUTE_RESPONSE,
               XOWEB_ROUTE_ADMIN_PAGE, XOWEB_ROUTE_ADMIN_CONFIG_PUT } xoweb_route_t;
typedef enum { XOWEB_BODY_OK = 0, XOWEB_BODY_E_TOO_LARGE, XOWEB_BODY_E_MEDIA, XOWEB_BODY_E_EMPTY } xoweb_body_err_t;
/* Path compare ignores everything from the first '?'. NULL uri -> UNKNOWN. */
xoweb_route_t xoweb_route(xoweb_method_t m, const char *uri, bool admin_server);
bool xoweb_route_needs_token(xoweb_route_t r); /* CONFIG_PUT, CONFIG_COMMIT, ADMIN_CONFIG_PUT */
bool xoweb_route_has_body(xoweb_route_t r);    /* CONFIG_PUT, ADMIN_CONFIG_PUT */
/* Body routes: content_len 0 -> E_EMPTY, > 32768 -> E_TOO_LARGE, content_type not
 * "application/json" (case-insensitive, optional ";..." suffix, NULL counts as wrong) -> E_MEDIA.
 * Non-body routes: content_len > 0 -> E_TOO_LARGE, type ignored. */
xoweb_body_err_t xoweb_check_body(xoweb_route_t r, size_t content_len, const char *content_type);
/* ADR 0023 D8 map; unknown names -> 500. "E_NONE" -> 404. */
int xoweb_http_status(const char *err_name);
/* Writes {"err":"<name>"} NUL terminated; returns length or 0 if cap too small / name not [A-Z_] 1..31. */
size_t xoweb_err_body(const char *err_name, char *out, size_t cap);
bool xoweb_request_on_sta(uint32_t local_ip, uint32_t sta_ip); /* sta_ip != 0 && local == sta */
/* "?id=<[A-Za-z0-9_-]{1,31}>" with no other parameter -> true and id copied (NUL). */
bool xoweb_query_id(const char *uri, char *id, size_t cap);
```
Route table: main server (`admin_server` false): GET `/` INDEX, GET `/api/status`, GET `/api/config`, PUT `/api/config`, POST `/api/config/commit`, GET `/api/response`. Admin server: GET `/` and GET `/admin` ADMIN_PAGE, PUT `/admin/config`. Anything else, including a known path with the wrong method or the other server's path, UNKNOWN. Trailing slash is a different path (UNKNOWN).
Status map: E_SCHEMA, E_RESOURCE, E_RANGE, E_UNSTABLE 400; E_PROTECT 422; E_PROTECT_LOCKED 423; E_UNPROVISIONED 409; E_BUSY 409; E_AUTH 401; E_NOTOKEN 401; E_FAULT 503; E_TOO_LARGE 413; E_MEDIA 415; E_EMPTY 400; E_NOMEM 500; E_IO 500; E_NONE 404.
**Tests:** every route row both servers; `"/api/config?x=1"` GET -> CONFIG_GET; `"/api/config/"` -> UNKNOWN; DELETE -> UNKNOWN; body checks: (PUT config, 1, "application/json") OK; ("Application/JSON; charset=utf-8") OK; ("text/plain") E_MEDIA; (0) E_EMPTY; (32768) OK; (32769) E_TOO_LARGE; (COMMIT, 1, any) E_TOO_LARGE; every status code in the map; `xoweb_err_body("E_AUTH")` == `{"err":"E_AUTH"}` length 16 (needs cap 17; cap 16 -> 0); lower-case name -> 0; `xoweb_request_on_sta(0x0A000002, 0x0A000002)` true, sta 0 false; query id `?id=left_woofer` true, `?id=` false, `?id=a&b=1` false, 32 chars false.
**Rules:** C2, S6, X3, V3, C4.

---

## V1-10 AUDIT: bounded event log (pure)
- **Wave 1, model Haiku, depends on nothing. Branch `task/V1-10-audit`. Est. 120 prod LOC.**
- **Read only:** ADR 0023 D12; ADR 0014 section 6 P3 "Audit" bullet (line 118).
- **Create:** `firmware/components/xoaudit/{CMakeLists.txt, include/xoaudit.h, xoaudit.c}`, `host/tests/test_xoaudit.c` (owned). Host library `xoaudit`.
```c
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define XOAUDIT_ENTRIES     64U
#define XOAUDIT_ENTRY_BYTES 16U
typedef enum { XOAUDIT_EV_ARM = 1, XOAUDIT_EV_DISARM = 2, XOAUDIT_EV_AUTH_FAIL = 3,
               XOAUDIT_EV_PROT_COMMIT = 4, XOAUDIT_EV_CFG_COMMIT = 5, XOAUDIT_EV_CFG_APPLY = 6,
               XOAUDIT_EV_FAULT = 7, XOAUDIT_EV_BOOT = 8 } xoaudit_event_t;
typedef struct { uint32_t seq; uint32_t uptime_s; uint8_t event; uint8_t reason; uint32_t detail; } xoaudit_entry_t;
/* LE: seq[0..3] uptime[4..7] event[8] reason[9] 0[10..11] detail[12..15] */
void xoaudit_encode(const xoaudit_entry_t *e, uint8_t out[XOAUDIT_ENTRY_BYTES]);
bool xoaudit_decode(const uint8_t in[XOAUDIT_ENTRY_BYTES], xoaudit_entry_t *e); /* false: reserved != 0 or event not 1..8 */
typedef struct {
    void *ctx;
    int (*get)(void *ctx, uint8_t idx, uint8_t buf[XOAUDIT_ENTRY_BYTES]); /* 0 ok, 1 missing, <0 error */
    int (*set)(void *ctx, uint8_t idx, const uint8_t buf[XOAUDIT_ENTRY_BYTES]);
    int (*get_head)(void *ctx, uint32_t *head);                          /* 0 ok, 1 missing */
    int (*set_head)(void *ctx, uint32_t head);
} xoaudit_io_t;
typedef struct { const xoaudit_io_t *io; uint32_t head; } xoaudit_t; /* head = next seq */
int xoaudit_open(xoaudit_t *a, const xoaudit_io_t *io);     /* missing head -> 0; error -> -1 */
/* Writes entry seq = head at index head % 64, then set_head(head + 1). 0 ok, -1 error. */
int xoaudit_append(xoaudit_t *a, uint32_t uptime_s, uint8_t event, uint8_t reason, uint32_t detail);
/* Newest first, at most min(max, 64, head) entries; undecodable entries are skipped. */
size_t xoaudit_read_recent(const xoaudit_t *a, xoaudit_entry_t *out, size_t max);
```
**Tests:** encode of {0x01020304, 5, 4, 2, 0xCBF43926} == `04 03 02 01 05 00 00 00 04 02 00 00 26 39 F4 CB`; decode round trip; reserved byte set -> false; event 0 and 9 -> false; RAM shim: 70 appends -> head 70, read_recent(100) returns 64 entries seq 69 down to 6; reopen with the same shim continues at 70; set failure -> -1 and head unchanged.
**Rules:** C2, C4, X2 (no values or tokens stored), V3, C8.

---

## V1-12 CFG-VALIDATE: one validation facade, S6 over every fixture
- **Wave 2, model Sonnet, depends on V1-01 and V1-02. Branch `task/V1-12-cfg-validate`. Est. 220 prod LOC.**
- **Objective:** `xocfg_validate` runs every rule in a fixed order and returns one `xo_err_t` (HLD 3.5). This is the only function the app calls to accept a document.

**Read only**
| File | Symbols |
|---|---|
| `dspchain_cfg.h` | whole (small) |
| `dspprot_cfg.h` | whole (small) |
| `dspprot_static.h` | whole (V1-01/02) |
| `protstore/include/prot_block.h` | `prot_block_t`, `prot_output_t`, `prot_block_from_json`, `prot_block_check_locked`, `PROT_ID_MAX`, `PROT_PEAK_GAIN_CAP_DEFAULT_DB` |
| `firmware/third_party/cjson/cJSON.h` | `cJSON_ParseWithLengthOpts`, `cJSON_GetObjectItemCaseSensitive`, `cJSON_GetArrayItem`, `cJSON_GetArraySize`, `cJSON_IsString`, `cJSON_IsNumber`, `cJSON_Delete` |
| `host/tests/test_dspprot_cfg.c` | `read_file`, `load_fixture` (lines 20-62), `test_invalid_fixtures` (148-193) as the pattern |
| `host/CMakeLists.txt` | blocks `add_library(dspprot_cfg STATIC` and `add_library(protstore STATIC`, the `cfg_fixtures.h` generation (lines ~283-295) |

**Create:** `firmware/components/xocfg/include/xocfg.h`, `firmware/components/xocfg/xocfg_validate.c`, `host/tests/test_xocfg_validate.c` (owned). Firmware `xocfg` REQUIRES `dspchain dspprot protstore cjson`. Host library `xocfg` (links `dspprot_cfg protstore cjson`; add `dspprot_static.c` already in `dspprot`).
```c
#include <stddef.h>
#include <stdint.h>
#include "dspchain.h"
#include "dspprot.h"
#include "prot_block.h"
typedef enum { XO_OK = 0, XO_E_PARAM, XO_E_SCHEMA, XO_E_RESOURCE, XO_E_RANGE, XO_E_UNSTABLE,
               XO_E_PROTECT, XO_E_PROTECT_LOCKED, XO_E_UNPROVISIONED, XO_E_NOMEM, XO_E_BUSY,
               XO_E_AUTH, XO_E_FAULT, XO_E_IO, XO_E_NONE } xo_err_t;
typedef enum { XOCFG_MODE_NETWORK = 0, /* P1: protection must equal committed */
               XOCFG_MODE_BOOT,        /* same rule as NETWORK */
               XOCFG_MODE_ADMIN        /* P1 waived; protection still required and fully checked */
} xocfg_mode_t;
typedef struct {
    dspchain_cfg_t chain;
    dspprot_cfg_t prot;
    prot_block_t block;
    char id[DSPCHAIN_NUM_SLOTS][PROT_ID_MAX + 1U]; /* output id by slot, "" if unused */
    uint32_t slot_mask;                             /* bit per configured slot */
    double max_db[DSPCHAIN_MAX_OUTPUTS];            /* static peak per output (report) */
} xocfg_candidate_t;
/* committed may be NULL (unprovisioned). On failure *out is zeroed. */
xo_err_t xocfg_validate(const char *json, size_t len, const prot_block_t *committed,
                        xocfg_mode_t mode, xocfg_candidate_t *out);
const char *xo_err_str(xo_err_t e); /* name without the XO_ prefix, "E_UNKNOWN" otherwise */
```
**Order (first failure wins)**
1. NULL json/out -> E_PARAM.
2. `dspprot_cfg_from_json` -> map SCHEMA->E_SCHEMA, RESOURCE->E_RESOURCE, UNPROVISIONED->E_UNPROVISIONED, PROTECT->E_PROTECT, PARAM->E_PARAM.
3. `dspchain_cfg_parse` into `out->chain` (cannot fail after 2; map as above if it does).
4. `prot_block_from_json` into `out->block` (SCHEMA->E_SCHEMA, ABSENT->E_UNPROVISIONED).
5. cJSON pass (same body, `require_null_terminated` false, length `len`): for each `outputs[i]` read `id` and `slot` into `out->id[slot]`, set `slot_mask`; read optional top-level `peak_gain_limit_db`.
6. Limits: for each slot, `cap_db` = `peak_gain_cap_db` of the block output with that id (unused slots 18.0); `limit_db` = the read value or 18.0. `dspprot_static_check(&chain, &lim, out->max_db)`: PROTECT->E_PROTECT, RANGE->E_RANGE.
7. `dspprot_static_check_gd(&out->prot)` -> E_PROTECT.
8. NETWORK/BOOT: `prot_block_check_locked(committed, &out->block)` != OK -> E_PROTECT_LOCKED. ADMIN: skip.

**Tests first**
1. `example_2way_sub.json` (the only valid fixture with protection): ADMIN -> OK; slot_mask and ids match the file (`left_woofer` etc. at their slots); NETWORK with committed = `out.block` from the ADMIN run -> OK; NETWORK with committed NULL -> E_PROTECT_LOCKED; committed with `out[0].peak_threshold_dbfs += 0.001` -> E_PROTECT_LOCKED; BOOT same as NETWORK.
2. Valid fixtures without protection (`example_lr4_lowpass`, `example_lr_difference`, `example_weight_boundaries`) -> E_UNPROVISIONED in every mode.
3. **S6:** every file in `CFG_INVALID` (after removing `_expect`), mode ADMIN: result != OK, and `strcmp(xo_err_str(rc), expect) == 0` for every fixture (all 36 including V1-02's). Print `invalid fixtures: N, all rejected with their _expect code`.
4. Same loop in NETWORK mode with committed = 2way block: result != OK for all (code may differ).
5. Stacked boosts on a copy of the 2way example (raise one output PEQ to three +12 dB at 1 kHz via an inline JSON string) -> E_PROTECT.
6. `xo_err_str` for all 15 codes.
**Rules:** S4, S6, C2, C5, V3. **Stop:** any fixture's code differs from `_expect` (report the list; do not edit fixtures).

---

## V1-13 CFG-BUILD: two arenas, build and swap bookkeeping (pure)
- **Wave 2, model Sonnet, depends on V1-12. Branch `task/V1-13-cfg-build`. Est. 150 prod LOC.**
- **Objective:** HLD 3.4: build a validated candidate into the free arena (chain + protection), keep track of which arena the engine owns, release an arena only after `dspengine_take_retired` returned its chain.

**Read only:** `dspchain.h` (`dspchain_size`, `dspchain_build`, `dspengine_*`); `dspprot.h` (`dspprot_size`, `dspprot_size_max`, `dspprot_build`, `dspprot_slot_mask`, `dspprot_ceilings`, `dspprot_reset`, `dspprot_process`); `xocfg.h` (V1-12); `host/tests/test_dspengine.c` `run_blocks` (line ~81) to copy.
**Create:** `firmware/components/xocfg/include/xocfg_build.h`, `xocfg_build.c`, `host/tests/test_xocfg_build.c` (owned).
```c
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "xocfg.h"
#define XOCFG_ARENAS 2U
/* Worst case: 6 outputs x 16 filters (96 sections) chain + dspprot_size_max(), 8-byte rounded.
 * The value is fixed by the test below and asserted at build time; stop if above 98304. */
#define XOCFG_ARENA_BYTES  (<value measured by this card>U)
typedef struct {
    uint64_t mem[XOCFG_ARENAS][XOCFG_ARENA_BYTES / 8U]; /* internal SRAM on target (static) */
    const dspchain_t *chain[XOCFG_ARENAS];
    dspprot_t *prot[XOCFG_ARENAS];
    bool busy[XOCFG_ARENAS];      /* true while the engine may reference it */
} xocfg_arenas_t;
void xocfg_arenas_init(xocfg_arenas_t *a);
/* Builds cand into a free arena: chain at offset 0, protection at the next 8-byte boundary.
 * Marks it busy and returns its index. No free arena -> XO_E_BUSY. dspchain/dspprot errors map:
 * E_RANGE->XO_E_RANGE, E_UNSTABLE->XO_E_UNSTABLE, E_NOMEM->XO_E_NOMEM, others->XO_E_PARAM.
 * On failure the arena stays free. */
xo_err_t xocfg_build(xocfg_arenas_t *a, const xocfg_candidate_t *cand, uint8_t *idx);
/* Installs arena idx's protection hook on the engine (engine must be MUTED). */
xo_err_t xocfg_install_protect(xocfg_arenas_t *a, uint8_t idx, dspengine_t *e);
/* Call after dspengine_take_retired returned r (non-NULL): frees the arena whose chain == r. */
xo_err_t xocfg_release(xocfg_arenas_t *a, const dspchain_t *r);
/* Frees an arena whose build was never activated (activation refused). */
xo_err_t xocfg_discard(xocfg_arenas_t *a, uint8_t idx);
```
Note: a swap changes the chain but the engine has one protection hook; v1 rule: apply keeps the same protection (P1 makes it identical), so `xocfg_install_protect` is called only at boot and after an admin commit while MUTED. Record this in a comment.
**Tests:** measure and print the worst-case bytes (6 outputs x 16 filters, 6 protected slots with 4 weighting and 2 thermal) and assert `<= XOCFG_ARENA_BYTES`; build twice -> indices 0 and 1, third -> E_BUSY; release unknown pointer -> E_PARAM; release arena 0's chain -> free, next build gets 0; build of a candidate with an unstable weighting (q 0.1 at 21000 Hz if it fails `dsp_check_stable`; otherwise skip this row and say so) -> E_UNSTABLE and arena free; engine integration: validate `example_2way_sub.json` (ADMIN), build, install protect, activate, run 20 blocks of DC 0.1 -> RUN; build a second candidate, activate (swap), run 40 blocks, `take_retired` returns arena 0's chain, `xocfg_release` frees 0.
**Rules:** R3, C2, C4, V3, S2. **Stop:** worst case above 98304 bytes.
