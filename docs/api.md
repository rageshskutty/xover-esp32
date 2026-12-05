# API contracts

Status: existing `dspblocks` APIs remain frozen. The former `dspgraph`
build/process API and graph JSON format are retired for the product
architecture. The replacement `dspchain` build/process API is section 2.2
(ADR 0019, proposed); the configuration loader and HTTP commit contract are
pending the planned implementation-contract work.
Public header changes require an ADR, this document update, and CODEOWNERS
review.

## 1. Error codes

The following semantic categories remain relevant to the new chain loader:

| code | meaning |
|---|---|
| E_JSON | not parseable, too deep, or too large |
| E_SCHEMA | missing, unknown, wrong-type, wrong-unit, or out-of-range key |
| E_NODE_PARAM | invalid or unstable filter/stage parameter |
| E_CHAIN | invalid output chain or stage ordering |
| E_INPUT_MIX | invalid input source, weight, or mix definition |
| E_VAR_UNDEFINED | undefined variable, if retained by the final schema |
| E_LIMIT | requested value outside declared operating limits |
| E_PROTECT | static response or protected-block violation |
| E_PROTECT_LOCKED | network upload outside an admin window whose protection block differs from the committed record, or no record (ADR 0014 P1) |
| E_RESOURCE | too many stages, sections, or required bytes |
| E_UNSUPPORTED | valid but unsupported stage or protected driver model |
| E_AUTH | missing or wrong write token |
| E_BUSY | configuration transaction or safe transition is in progress |

The former graph-only codes `E_GRAPH_REF`, `E_GRAPH_CYCLE`,
`E_GRAPH_FANIN`, and `E_GRAPH_DEAD` are retired with the DAG format.
Final error names and HTTP mapping must be frozen with the chain loader and
schema tasks. Existing host validator error expectations must be migrated
without weakening unrelated validation.

## 2. C modules

### 2.1 dspblocks (existing frozen DSP primitives)

The existing public header
`firmware/components/dspblocks/include/dspblocks.h` remains the authority
for filter design, SOS processing, simple blocks, numeric safety, and
frequency-response evaluation.

The following signatures summarize the existing surface; do not change them
without a separate ADR and CODEOWNERS review:

```c
typedef enum { DSP_OK = 0, DSP_E_PARAM, DSP_E_RANGE, DSP_E_UNSTABLE,
               DSP_E_UNSUPPORTED, DSP_E_NOMEM } dsp_err_t;
typedef struct { float b0, b1, b2, a1, a2, da1, da2; } dsp_sos_t;
typedef struct { float z1, z2; } dsp_state_t;
#define DSP_MAX_SOS 4
typedef struct { dsp_sos_t sos[DSP_MAX_SOS]; uint8_t n; } dsp_cascade_t;

dsp_err_t dsp_design_xo(dsp_family_t, dsp_mode_t, unsigned order,
                        double fc_hz, double fs_hz, dsp_cascade_t *out);
dsp_err_t dsp_design_peq(double f_hz, double q, double gain_db,
                         double fs_hz, dsp_sos_t *out);
dsp_err_t dsp_design_shelf(dsp_shelf_t, double f_hz, double gain_db,
                           double fs_hz, dsp_sos_t *out);
dsp_err_t dsp_design_shelf_q(dsp_shelf_t, double f_hz, double q,
                             double gain_db, double fs_hz,
                             dsp_sos_t *out);   /* ADR 0036 */
dsp_err_t dsp_design_allpass(double f_hz, double q,
                             double fs_hz, dsp_sos_t *out);
dsp_err_t dsp_design_notch(double f_hz, double q,
                           double fs_hz, dsp_sos_t *out);
dsp_err_t dsp_check_stable(const dsp_sos_t *s);

void dsp_sos_process(const dsp_sos_t *s, dsp_state_t *st,
                     size_t n_sections, const float *in, float *out,
                     size_t n_frames);
```

Simple block, numeric-safety, and response-evaluation declarations remain
those in the existing public header. Core-0-only design/evaluation and
real-time restrictions in AGENTS.md remain in force. Existing golden vectors
must not be regenerated to make a new implementation pass.

### 2.2 dspchain (ADR 0019)

Component `firmware/components/dspchain`, public header `dspchain.h`, no
ESP-IDF includes. The input is a validated `dspchain_cfg_t`, not JSON; the
JSON loader is the separate CFG-PARSE card. Constants: 64 frames per block,
6 inputs (L R C LFE SL SR), 6 output slots (lane 0 slots 0-3, lane 1 slots
4-5), at most 16 filters per list and 96 sections in total.

Core 0:
- `dspchain_design_filter(f, out)`: validates `f_hz` in [20, 21600), `q` in
  [0.1, 20], `gain_db` in [-24, 12] (exactly 0 unless PEQ or shelf) and
  expands one filter to one biquad (`dsp_sos_t`). Shelves use `q` (RBJ shelf
  with Q; 0.7071 is the old fixed shape). `DSPCHAIN_F_LT` (ADR 0036), the
  Linkwitz transform, reads `f_hz`/`q` as the box f0/Q0 and `fp_hz`/`qp` as
  the target (same bounds as `f_hz`/`q`); other types ignore those two fields.
  There is no Linkwitz-Riley type: LR4 is two `lp2`/`hp2` at q 0.7071.
- `dspchain_size(cfg, &bytes)`, `dspchain_build(cfg, arena, bytes, &chain,
  &used)`: all-or-nothing, caller-owned 8-byte aligned arena, `used == bytes`.
  Structural errors return `E_PARAM`, numeric `E_RANGE`, more than 96
  filters `E_RESOURCE`, a small arena `E_NOMEM`.
- `dspchain_slot_mask(c)`, `dspchain_section_count(c)`.

RT:
- `dspchain_process(c, in[6], out[6], n_frames)`, 1..64 frames. Per configured
  output: mix -> filters -> trim (gain x polarity) -> delay. Inputs are never
  written; `out` of unconfigured slots is untouched.

Engine (`dspengine_t`, one instance for all six slots):
- `dspengine_set_protect(e, fn, ctx, covered_mask, ceiling_lin[6],
  latency_frames)` (core 0, MUTED only) installs the single block-level
  protection hook `fn(ctx, buf[6], slot_mask, n_frames)`, the per-slot ceilings
  and the hook's audio latency (`XOVER_LIMITER_LOOKAHEAD_SAMPLES` for
  `dspprot_process`; 0 for a hook without delay). `E_PARAM` above
  `DSPENGINE_PRIME_MAX_FRAMES` (4800). ADR 0026.
- `dspengine_set_volume(e, lin)` (V2-07v): listener volume, linear gain in [0, 1] (E_PARAM for NULL,
  NaN or outside), any state, unity after `dspengine_init`. The DSP task ramps every slot to it over
  `DSPENGINE_VOL_RAMP_FRAMES` (1000 frames, 20.8 ms, S7) from wherever the gain is, right after the
  chain and before the protection hook and ceiling clamp, so protection runs last (S5). The app maps
  `vol_db` with `10^(dB/20)` on core 0 and keeps it in NVS `xover_app`/`vol_db`, written once the
  volume has been still for 2 s.
- `dspengine_set_eq(e, eq)` (V2-07c, ADR 0037, core 0, any state): listener EQ.
  `dspengine_eq_t` holds `DSPENGINE_EQ_SECTIONS` (11) biquads for input channels 0 and 1, `prevol`
  in (0, 1], `sub_lin` in [0, `DSPENGINE_EQ_SUB_MAX_LIN`] (+3 dB) and `sub_mask`; `prevol * sub_lin`
  must be <= 1. `E_PARAM` for NULL, any value outside these, or a section not finite or not stable;
  `E_BUSY` until the previous request is fully applied. The DSP task filters channels 0 and 1
  before the chain and folds `prevol` and `sub_lin` into the per-slot volume ramps
  (`vol * prevol * sub_lin` on sub slots, clamped to [0, 1]). A cascade change is a per-sample
  crossfade over `DSPENGINE_EQ_FADE_FRAMES` (1000); a lower pre-volume ramps before it, a higher one
  after it. MUTED and FAULT apply a request at once. Identity sections after `dspengine_init`.
- `usereq_design(s, sub_mask, work, out, info)` (`usereq.h`, core 0, double): turns the listener
  settings (eight characters at steps -2..2 = -6, -3, 0, +1.5, +3 dB; Sub level -3..2 = Off, -6,
  -3, 0, +1.5, +3 dB; three bands 20 Hz to 20 kHz, Q 0.5 to 4, -6 to +3 dB in 0.5 dB steps) into a
  `dspengine_eq_t`. Boosts are scaled together until the combined curve is <= +3 dB on the ADR 0017
  grid; `prevol = -max(0, peak + max(0, sub_db))` dB, rounded down. `USEREQ_E_RANGE` for any
  setting out of range (bands are checked even while off), all-or-nothing. `usereq_work_init` once
  on the caller's 16 KB scratch.
- `dspengine_request_activate` / `dspengine_request_stop`: atomic requests
  acted on at the end of a block; `E_PROTECT` if the chain uses a slot the
  hook does not cover, `E_BUSY` while a request is pending or in FAULT.
- `dspengine_process` (RT, once per block): 1000-frame ramps, hook, NaN/Inf
  fault latch, clamp to ceiling, system ramp. Before every ramp-up (activation
  from MUTED, and after the ramp-down of a swap) it primes the hook for
  `latency_frames` (rounded up to whole blocks) with every output exactly 0;
  `dspengine_state` reports `RAMP_UP` during this PRIME. `dspengine_request_stop`
  during PRIME mutes at the end of the block once the retired slot is empty
  (until then the engine stays silent in PRIME).
- `dspengine_take_retired`, `dspengine_clear_fault` (core 0);
  `dspengine_float_to_i32` (RT, saturating, truncating Q31).

The builder must append mandatory protection stages and system-owned output
stages. User JSON cannot remove, reorder, or bypass them. See ADRs 0012,
0013 and 0019. The limiter and detectors are section 2.2b (ADR 0021).

### 2.2a dspchain_cfg (ADR 0020)

`dspchain_cfg.h`: `dspchain_cfg_parse(json, len, &cfg)` turns a configuration
body into `dspchain_cfg_t` (core 0, pinned cJSON). Accepts exactly what
`configs/schema.json` plus the chain rules of `tools/check.py` accept; adds
the hardware bound of 6 outputs on slots 0..5. Codes: `E_PARAM` (NULL),
`E_SCHEMA` (size above 32768, depth above 8, bad JSON, trailing data,
duplicate key, schema or chain-semantic violation), `E_RESOURCE` (more than 96
biquads over pre, output and weighting filters; more outputs or slots than
the DACs). On failure the output struct is zeroed. Protection and links are
schema-checked only; their semantics are PROT-STATIC. `dspchain_cfg_err_str`
gives the code name. Filter objects have `type`, `f_hz`, `q`, `gain_db`; an
`lt` filter (ADR 0036) also requires `fp_hz` and `qp`, which are rejected on
every other type, and `lt` is rejected in protection weighting.

### 2.2b dspprot (ADR 0021)

Component `firmware/components/dspprot`, public header `dspprot.h`, no
ESP-IDF includes. Implements ADR 0014 section 3 from abstract designer
parameters only (guide: `docs/protection-parameters.md`). Constants:
`XOVER_LIMITER_LOOKAHEAD_SAMPLES` 576, `XOVER_LIMITER_ATTACK_SAMPLES` 96,
minimum hold L - A + 1 = 481 samples.

Core 0:
- `dspprot_size(cfg, &bytes)`, `dspprot_size_max()`, `dspprot_build(cfg,
  arena, bytes, &p, &used)`: `dspprot_cfg_t` holds per slot the weighting
  filters (`dspchain_filter_t`, at most 4), peak threshold, hold, 1-2 thermal
  stages, release, ceiling, plus up to 4 link groups of slots. All-or-nothing,
  8-byte aligned caller arena; `E_PARAM` structure, `E_RANGE` numbers (schema
  ranges, thermal tau strictly increasing), `E_UNSTABLE`, `E_NOMEM`.
- `dspprot_slot_mask(p)`, `dspprot_ceilings(p, ceil[6])` (for
  `dspengine_set_protect`, with latency `XOVER_LIMITER_LOOKAHEAD_SAMPLES`), `dspprot_reset(p)` (engine MUTED or FAULT only).
- `dspprot_cfg_from_json(json, len, &cfg)` (`dspprot_cfg.h`): runs
  `dspchain_cfg_parse`, then joins protection records to outputs by id (slot)
  and link ids to slots. `E_SCHEMA`/`E_RESOURCE` from the chain parser,
  `E_UNPROVISIONED` without a protection block (outputs stay muted),
  `E_PROTECT` for the check.py protection and link rules; the peak-gain cap
  is PROT-STATIC.

RT:
- `dspprot_process(ctx, buf[6], slot_mask, n_frames)` is the
  `dspengine_protect_fn`: weighted peak with hold, RMS stages, attack minimum
  and moving average, release, link-group minimum, 576-sample delay, clamp to
  the ceiling. Other slots are not touched; 0 or more than 64 frames zero the
  covered buffers.

### 2.2d dspprot_static (V1-01, ADR 0017)

`dspprot_static.h` (core 0, double precision): `dspprot_static_grid` fills the
983-point grid (20 Hz * 2^(k/96), k = 0..981, then 24 kHz).
`dspprot_static_bound_db(cfg, out_index, f_hz, n, bound_db)` is the conservative
bound of one output in dB (sum of |w| * pre * output chain * gain; polarity and
delay ignored; 0 gives -400 dB). `dspprot_static_check(cfg, lim, max_db)` is
the ADR 0017 peak-gain cap (amended 2026-12-04): `E_PROTECT` when `limit_given` and
`limit_db` is non-finite or above `DSPPROT_STATIC_CAP_MAX_DB` (24), a slot cap is
non-finite, above 24 or (with `limit_given`) below `limit_db`, or the grid maximum
exceeds the cap, or `min(cap, limit)` when `limit_given` (equal passes). Without
`peak_gain_limit_db` each output is held to its own cap. `DSPPROT_STATIC_WARN_DB` (18)
is the warning level, see `xocfg_peak_warn`. Errors `E_PARAM`, `E_RANGE`,
`E_PROTECT`; `dspprot_static_err_str` gives the names.
V1-02: `dspprot_static_group_delay_ms(f, n, f_hz, gd_ms)` sums section group delays in ms
(empty list 0); `dspprot_static_check_gd(p)` is `E_PROTECT` when any output's weighting
group delay at 20 Hz exceeds `DSPPROT_GD_MAX_MS` (10 ms, ADR 0014 section 3).
V2-08d: `dspprot_static_grid_hz(k)` returns grid point k, bit-identical to `dspprot_static_grid`
(0 for k >= 983). `dspprot_static_check` and `xocfg_response_json` walk the grid in chunks of
`DSPPROT_STATIC_CHUNK` (64) points, so neither holds a 983-point array on the stack; results are
unchanged (host test `test_chunks`).

### 2.2c adminwin and protstore (ADR 0022)

`admin_window.h` (pure, host-tested): admin window state machine. Inputs:
`adminwin_button(pressed, t)`, `adminwin_boot_finished`, `adminwin_serial_arm`,
`adminwin_station(associated)`, `adminwin_ap_failed`, `adminwin_auth_fail`,
`adminwin_commit`, `adminwin_tick`. Outputs: state (`CLOSED`, `WAIT_STATION`,
`CONNECTED`), `ap_on`, `mute_required` (true while open), LED pattern
(`OFF`, `FAST` 5 Hz, `SLOW` 1 Hz), last close reason. Errors `E_PARAM`,
`E_STATE`. `adminwin_secret_equal` is the constant-time token compare (X2).
`adminwin_default_ssid(mac, out, cap)` builds `xover-admin-XXXX`;
`adminwin_request_on_admin_ap(local, peer, ap_ip, ap_mask)` is true only for
a request received on the AP address from an AP-subnet client (admin routes
answer others like an unknown path); `adminwin_ipv4_from_mapped` unwraps
`::ffff:a.b.c.d`.
`prov_gesture.h` (pure C, V2-01, ADR 0027 decision 1): `prov_gesture_init`, `prov_gesture_sample(g, pressed, window_open, now_ms)`, `prov_gesture_consumed`, `prov_gesture_take_event` (one-shot "enter provisioning"), `prov_gesture_led` (`OFF`, `ARMED` double blink, `STEADY`) and `prov_gesture_led_level`. Constants `PROV_GESTURE_HOLD_MS` 2000 and `PROV_GESTURE_GAP_MS` 3000. Hold 2 s and release before 5 s, then press and hold 2 s within 3 s. A first hold that reaches 5 s is the admin hold and never fires it. Call `prov_gesture_sample` before `adminwin_button` and feed the latter `pressed && !prov_gesture_consumed(g)`, so the gesture's second press can never start an admin hold. The gesture is inert while the admin window is open. `admin_window.c` is unchanged.

`adminwin_idf.h` (target): `adminwin_idf_start`, `adminwin_idf_mute_required`,
`adminwin_idf_window_open`, and event posts `adminwin_idf_serial_arm`,
`adminwin_idf_report_auth_fail`, `adminwin_idf_report_commit`. Admin HTTP routes (V1-23, ADR 0023 D7 amendment) are registered once at boot by `xoweb_admin_register` (declared in `xoweb_srv.h`) through `adminwin_idf_set_routes(routes, n)`, before `adminwin_idf_start`; handlers use `adminwin_idf_request_from_ap`, `adminwin_idf_window_usable` (window open and not yet used by a commit) and `adminwin_idf_auth_allowed`, and the token check `xoapp_check_admin_token` (no station limiter). `GET /`, `GET /admin`, `GET /admin/template.jsonc` and `PUT /admin/config` answer 404 unless the window is usable and the request came from the AP. The admin table is full at `ADMINWIN_IDF_MAX_ROUTES` (4); a compile-time assert guards it. The pure gate is `xoweb_admin_gate`, `xoweb_admin_host_ok`, `xoweb_admin_counts_as_auth_fail` in `xoweb_req.h`.

`prot_block.h`: `prot_block_from_json(json, len, &blk)` extracts the
protection block of a document that passed `dspchain_cfg_parse`
(`E_ABSENT`, `E_SCHEMA`); `prot_block_check_locked(committed, candidate)`
is ADR 0014 P1, exact equality per output id, `E_PROTECT_LOCKED` on any
difference or a NULL committed block. `prot_store.h`: two-slot NVS record
with header, schema version, sequence and CRC-32; `prot_store_load` gives
`E_NONE` for missing, corrupt or ambiguous records (stay muted);
`prot_store_save` writes the inactive slot, reads it back (`E_IO`,
`E_VERIFY` leave the old record active). `prot_store_nvs.h` is the NVS backend.
No function logs protection values or secrets.

### 2.3 audiosrc

The existing component boundary is retained. Its exact implementation and
threading contract must be reconciled with the final DSP runtime contract.
No decoder or network work is allowed in the DSP task.
`size_t audiosrc_available(void)` returns the queued frame count (V1-17, ADR 0023 D2).
`dsptask.h` (V1-17, ADR 0023 D1-D3): `dsptask_start(dspengine_t *)` creates the core-1 audio task; `dsptask_get_stats` reads its counters.
`audiosrc_tone.h` (V1-31, ADR 0024 amendment): `AUDIOSRC_TONE_FILL` (768 frames), `AUDIOSRC_TONE_MAX_DBFS` (-30.0f).
`int audiosrc_tone_fill(audiosrc_frame_t *f, size_t n, uint32_t freq_hz, float level_dbfs, uint32_t start)` fills n frames (left == right, sample k = start + i, `lrintf(A * sinf(2*pi*((k*freq_hz) % 48000) / 48000))`, A = 10^(level/20) * 8388607; freq 0 gives zeros) and returns 0, or -1 with the frames untouched if f is NULL with n > 0, freq_hz > 20000, level not finite, above -30 or below -120.
`int audiosrc_tone_set(uint32_t freq_hz, float level_dbfs)` (LOOPBACK-DSP builds only) sets the tone the audiosrc producer plays instead of reading the PCM1808; atomic, any task; same limits, -1 on bad arguments.
`typedef size_t (*audiosrc_pull_fn)(audiosrc_frame_t *dst, size_t n)` and `void audiosrc_set_pull(audiosrc_pull_fn fn)` (V2-10a, ADR 0031): when a pull function is set (atomic pointer, release/acquire), the producer calls it for every block after the I2S read and before the ring write, and the frames it writes replace the PCM1808 frames; the return value is ignored (the function fills all n frames, silence where it has none). The I2S RX still paces the producer. NULL restores the PCM1808 input. Called by xoapp only while the engine is stopped or muted. In a LOOPBACK-USB build (V2-10c) there is no I2S RX producer: the producer keeps 768 frames queued in the ring, so the DSP task's TDM clock paces it, and it calls the pull function for each fill (zeros when none is set).

### 2.3a xousb: USB speaker (V2-10a, ADR 0031)

`usbpcm.h`, pure C (host test `test_usbpcm`):
- `usbpcm_unpack_s24le(src, n_frames, lr)`: 3-byte little-endian stereo samples to signed 24-bit
  values sign-extended in 32 bits (the ring format; not shifted), returns frames written (0 for NULL arguments).
- `usbpcm_gate_t`, `usbpcm_gate_plan(g, avail, want, level, &drop)`: not primed and fewer than
  `level` frames: play 0; at `level` or more: prime, drop the excess over `level`, play up to `want`;
  primed and fewer than `want` frames: play what is there and unprime.
- `usbpcm_gain_t`: `usbpcm_gain_set(g, target)` (clamped to [0, 1], NaN gives 0) starts a
  `USBPCM_RAMP_FRAMES` (1000) frame linear ramp from the current gain; `usbpcm_gain_apply` scales
  frames in place.
- `usbpcm_vol_clamp(db256)`: clamps a UAC volume (1/256 dB) to -60..0 dB, whole dB, ties to the
  quieter side; `usbpcm_vol_lin(db256, mute)`: linear gain, 0 when muted.

`xousb.h`, target only: `esp_err_t xousb_start(void)` starts the PHY, TinyUSB and the `xo_usb` task
(core 0); `size_t xousb_pull(audiosrc_frame_t *dst, size_t n)` is the audiosrc pull function;
`xousb_get_stats(&s)` returns mounted, streaming, host mute and volume, silent and dropped frames.
USB descriptors: UAC1, async OUT 0x01 with feedback 0x81, 48 kHz stereo 24-bit, VID/PID from Kconfig
`XOVER_USB_VID`/`XOVER_USB_PID`. With `CONFIG_XOVER_USB_AUDIO` the console runs on UART0 instead
of USB Serial/JTAG (xocons). No network traffic (X5).

USB config drive (V2-10b, ADR 0039; Kconfig `XOVER_USB_CONFIG_DRIVE`): `cfgdisk.h`, pure C (host
test `test_cfgdisk`): `cfgdisk_format(img, len, files, n)` writes a FAT12 volume (512-byte sectors,
at most `CFGDISK_BYTES` = 192 KB) holding the files contiguously, each with a long and an 8.3 name;
`cfgdisk_read(img, len, name, out, cap, &n)` finds a root file by long or 8.3 name (case ignored)
and copies it out; `CFGDISK_E_MISSING` (absent or empty), `E_TOO_LARGE` (over `cap`), `E_CORRUPT`
(any field or chain the reader does not accept; all values bounded). `xousb.h`, target only, app
task: `xousb_drive_poll(out, cap, &len, &why)` returns `XOUSB_DRIVE_IDLE`, `NEW` (config.json
changed, copied out), `SAME` or `BAD` once the host has ejected the drive;
`xousb_drive_publish(cfg, len, result)` rebuilds the volume (config.json, README.TXT, RESULT.TXT)
and shows the medium again. Interface 2, bulk 0x02/0x82; `bcdDevice` 1.01. The app applies a NEW
file with `xoapp_apply` (network mode, `E_PROTECT_LOCKED` unless the protection block equals the
committed one) and `xoapp_commit`; no upload token (USB is a local physical connection, Q42).

### 2.4 tdmout and pcm5122

The existing component boundaries are retained. Pin assignments, I2S API,
DAC register values, I2C addresses, straps, and slot offsets remain
human/datasheet verified inputs. Do not guess hardware values.

`pcm5122_boot_init(cfg)` (V1-18, V1-18b) creates the I2C bus and writes, on page 0, Reg 0x28 = 0x13
(TDM/DSP, 32 bit) and Reg 0x29 = the slot offset to DAC0 and DAC1, and, when `cfg->init_dac2` is true
(it is in the product, PASSTHRU and TONE2 builds), Reg 0x28 = 0x03 (I2S, 32 bit) and Reg 0x29 = 0 to
DAC2 (TI SLAS763C Tables 83 and 84). Any failed write returns `ESP_FAIL`; the app then stays in
FAULT with the outputs muted (S2).

`tdmout` drives two I2S master TX lanes (ADR 0018 authorises the `lane`
argument): lane 0 = I2S0, 4-slot TDM, 4 x 32 bit = 128 BCK per frame, MCLK
18.432 MHz (384 x fS, UNVERIFIED), BCLK 6.144 MHz (UNVERIFIED), carrying DAC0
+ DAC1; lane 1 = I2S1, plain I2S (Philips), 2 slots x 32 bit = 64 BCK per
frame, MCLK 18.432 MHz (384 x fS, UNVERIFIED), BCLK 3.072 MHz (UNVERIFIED),
carrying DAC2. Both lanes are initialised by `tdmout_init`; `tdmout_start`
preloads both DMA rings with silence and enables lane 0 then lane 1 back to
back with nothing in between. `tdmout_start`/`tdmout_stop` must be called from
the single DSP task on core 1, and the caller must have the output ramped to
zero before either call (AGENTS S7) - this driver does not ramp or mute. The
I2S1 RX channel is allocated as a TX+RX pair but left unused (reserved for
T42, PCM1808 ADC). `tdmout_write` is lane-parameterised and takes frames of
16 bytes (lane 0) or 8 bytes (lane 1).

```c
esp_err_t tdmout_init(void);
esp_err_t tdmout_start(void);
esp_err_t tdmout_stop(void);
esp_err_t tdmout_deinit(void);
esp_err_t tdmout_write(uint32_t lane, const void *src, size_t size_bytes,
                       size_t *bytes_written, uint32_t timeout_ms);
esp_err_t tdmout_lane1_rx_read(void *dst, size_t max_bytes, size_t *bytes_read,
                               uint32_t timeout_ms);
esp_err_t tdmout_lane0_rx_read(void *dst, size_t max_bytes, size_t *bytes_read,
                               uint32_t timeout_ms);
```

`tdmout_lane1_rx_read` reads the I2S1 RX channel (PCM1808). `tdmout_lane0_rx_read`
(ADR 0024) reads a lane 0 RX channel that exists only in a
`CONFIG_XOVER_BRINGUP_MODE_LOOPBACK`, `_LOOPBACK_DSP` or `_LOOPBACK_USB` build, where both lanes set `din` equal to
`dout` so each RX reads its own TX; in any other build it returns
`ESP_ERR_NOT_SUPPORTED`. Both take `dst` 4-byte aligned and `max_bytes` a
non-zero multiple of 4, set `*bytes_read` to 0 on entry, and may return data
with `ESP_ERR_TIMEOUT`.

### 2.6a xonet (ADR 0023 D8, D10)

`xonet.h` (ESP-IDF, V1-19, core 0): `xonet_start` (idempotent; netif, default event loop, Wi-Fi init, loads the station credentials via `xosec_nvs_wifi_load`; with credentials it starts the station and reconnects every 5 s after a disconnect, without them Wi-Fi stays off), `xonet_ap_start(ssid, channel)` (hidden open AP, max 1 station; APSTA when station credentials exist, else AP), `xonet_ap_stop` (back to STA, or Wi-Fi off), `xonet_sta_ip`, `xonet_ap_ip`, `xonet_ap_mask` (lwIP network byte order, 0 if none), `xonet_sta_connected`. Credentials are never logged. The admin httpd (adminwin) listens on port 8080, control port 32769. V2-12 (ADR 0033): `xonet_sta_configured` (credentials stored and station enabled) and `xonet_sta_reload` (re-reads the credentials after `xosec_nvs_wifi_set` and joins without a reboot: APSTA while a soft-AP is up, else STA; a connected station is disconnected and the reconnect timer joins the new network). A failed join logs `STA disconnected: reason N, rssi R` when the reason changes (no SSID, no password). `xonet_sta_last_reason` returns that reason (0 after a join or reload). While a client is on the soft-AP the reconnect timer does not join (a failed join scans every channel and drops the soft-AP clients); once the soft-AP is empty it retries with back-off (5 s doubling to 120 s, reset by a join or `xonet_sta_reload`), because each failed join takes the radio off the soft-AP channel for about 2 s.

### 2.7 xosec (ADR 0023 D9)

`xosec.h` (pure, host-tested): upload token format and bearer check. The token
is 32 random bytes, carried as 64 hex characters (`xosec_hex_to_token`,
`E_FORMAT` for anything other than 64 hex digits, output zeroed; upper case
accepted; `xosec_token_to_hex` writes lower case). `xosec_check_bearer` takes
`Authorization: Bearer <64 hex>` (exactly 71 bytes): `E_NOTOKEN` when no token
is stored, `E_AUTH` for a missing, malformed or wrong header, `OK` on a match
compared with `adminwin_secret_equal` (X2). Errors `E_PARAM`, `E_FORMAT`,
`E_NOTOKEN`, `E_AUTH`. No function prints or logs the token.
`xosec_nvs.h` (ESP-IDF, V1-15, ADR 0023 D9/D10): `xosec_nvs_token_load/set/gen/clear` (namespace `xover_sec`, key `token`, 32-byte blob; missing blob loads as `have=false`) and `xosec_nvs_wifi_load/set/clear` (namespace `xover_net`, keys `ssid`, `pass`; `set` checks ssid 1..32 and pass 0..64 bytes, else `ESP_ERR_INVALID_ARG`). Every set and clear commits before returning. Values are never logged.
`tdm_pack.h` is public (ADR 0023 D3): `tdm_pack_4slot` and `tdm_pack_2slot` pack
planar int32 channels into frame-major lane words (lane 0: 4 words per frame,
lane 1: 2 words per frame). `dspfeed.h` (V1-06) uses it to turn one 64-frame block into lane words.
`bringup_tone2.h` (V1-27, firmware/main, bring-up only, not a public component header): `bringup_tone2_block` fills one 64-frame block of the six bring-up sines on both lanes with a 960-frame S7 ramp; `bringup_tone2_run` (ESP_PLATFORM) runs the TONE mode.
### 2.6 xoapp appsm (ADR 0023 D6)

Pure state machine, no ESP-IDF include (`appsm.h`). States: BOOT, UNPROVISIONED,
NO_CONFIG, MUTED, RUN, APPLYING, ADMIN, FAULT. `appsm_event` applies the event
table (unlisted pair: `APPSM_E_STATE`, nothing changes; `APPSM_EV_FAULT` from
any state latches FAULT, every other event in FAULT is `APPSM_E_STATE`).
`appsm_tx_begin`/`appsm_tx_end` are the ADR 0011 transaction gate: one of
APPLY, COMMIT, ADMIN_COMMIT at a time, a second begin returns `APPSM_E_BUSY`.
COMMIT is rate limited to one per `APPSM_COMMIT_MIN_INTERVAL_MS` (10000) after
the last successful commit, measured with wrapping `uint32_t` arithmetic.
`appsm_tx_end` always frees the gate for the active tx.

### 2.6b xoapp (ADR 0023 D4-D7, D11; V1-21, target only)

`xoapp.h`, core 0. `xoapp_run` starts the `xo_app` task (core 0,
priority 5) and returns, so `app_main` returns and its task stack goes back to internal RAM (V2-13b); the task runs the HLD 3.2 boot sequence and then a 100 ms loop (fault
check, retired-arena release, admin window open/close tracking). A 10 ms
`esp_timer` drives `XOVER_PIN_DAC_MUTE_N` from `xomute_pin_high` (D4); the pin is
re-evaluated directly after every state change. `xoapp_apply`, `xoapp_commit`
and `xoapp_admin_commit` take one non-blocking lock (`E_BUSY` if held) and map
failures to `xo_err_t`: `E_FAULT` (latched FAULT, or no activation ack in 250 ms),
`E_UNPROVISIONED` (no protection record), `E_BUSY` (another transaction, commit
rate limit, admin window open, engine busy), `E_NONE` (commit with no active
document), `E_PROTECT_LOCKED` (`xoapp_admin_commit` while no window is open),
`E_IO` (storage), plus the `xocfg_validate`/`xocfg_build` codes. `xoapp_peak_warn()`
is true when the last accepted `xoapp_apply` or `xoapp_admin_commit` candidate had
`xocfg_peak_warn` set (ADR 0017); the HTTP layer then answers
`{"ok":true,"warnings":["W_PEAK_GAIN_HIGH"]}` and the app logs a warning. `xoapp_status_json`
writes the D11 object (returns 0 if `cap` is too small). `xoapp_check_token`
answers `E_AUTH`, or `E_BUSY` for one second after a failed check. The
application never calls `dspengine_clear_fault`.
### 2.6c xoapp xosrc: input source list (ADR 0028 decision 3, V2-05)

`xosrc.h`, pure C (host-tested); `xoapp_src_apply` in `xoapp.h` is the target wrapper.

- Table `{id, name, available()}`; `xosrc_default_table` has `aux` (id 0) and `usb`
  (`XOSRC_ID_USB`, id 1, V2-10a), which is available only after `xosrc_set_usb_available(true)`
  (called at boot when the USB speaker started).
  Unavailable entries are skipped by `xosrc_list` and by selection.
- `xosrc_t` holds the table, three hooks (`load`, `save`, `change`) and the current id.
  `change` is the ramp down, switch, ramp up through the engine (S7).
- `xosrc_restore` (boot): the stored id if known and available, else the first available
  source; no ramp, no write. `XOSRC_E_RANGE` if none is available.
- `xosrc_select(id)` and `xosrc_apply_name(name)`: unknown or unavailable (or a name longer
  than 32 characters) gives `XOSRC_E_RANGE` and nothing changes; the current source is a
  no-op (no hook called); `XOSRC_E_IO` if `change` or `save` fails.
- `xoapp_src_apply(name)` runs the change inside an APPLY transaction: `XO_E_RANGE`,
  `XO_E_BUSY` (another transaction, admin window), `XO_E_IO`, `XO_E_FAULT` (no activation ack,
  latched). It never unmutes outside the S2 rules; a muted engine is only re-stored.
- NVS: namespace `xover_app`, key `src` (u8 id), written on a successful change only.
- `src` field of `/api/user` (`PUT`: `"src":"aux"`; `GET`: `"src"` and `"list"` of available
  names): the HTTP routes are in section 3 (V2-06).

### 2.6d xoapp xouser, xouserap: user access point (ADR 0028 decision 4, V2-06)

`xouser.h`, pure C: `xouser_parse(body, len, &req)` reads the `PUT /api/user` body. `src` and `vol_db`
(V2-07v: `has_vol`, `vol_db`) are known; any subset (including `{}`) is accepted. Malformed JSON, a wrong
type (a `vol_db` that is not a number), a duplicate key, depth over 8, over 64 members or a length outside
1..640 (`XOUSER_BODY_MAX`, V2-07d): `XOUSER_E_SCHEMA`. An unknown key, a `src` over 32 characters, or a
`vol_db` that is not a whole number in `XOUSER_VOL_MIN_DB`..`XOUSER_VOL_MAX_DB` (-60..0): `XOUSER_E_RANGE`.
`eq` (V2-07d, ADR 0038; `has_eq`, `eq` as an `xoeq_patch_t`) follows `xoeq_parse`.
`xouser_get_json(s, vol_db, eq, out, cap)` builds `{"src":"aux","list":["aux"],"vol_db":-20,"eq":{...}}`
(no `eq` when `eq` is NULL; 0 if `vol_db` is out of range or `eq` is not valid). `XOUSER_VOL_DEFAULT_DB` (-20) is the volume before any is stored. `xorate_t`/`xorate_allow`: at most 4 calls in any 1000 ms, denied calls use no slot.
`xoeq.h` (V2-07d, ADR 0038), pure C: `xoeq_t` (a `usereq_settings_t` and an `xoeq_style_t`: flat, warm,
voice, bright, bass, night, custom), `xoeq_default`, `xoeq_style_name`, `xoeq_char_name`, `xoeq_style_steps`,
`xoeq_parse(obj, &patch)` (the `eq` object: `on`, `style`, the eight character names as whole steps -2..2,
`sub` -3..2, `peq` as exactly three `{on, f, q, g}` with `f` whole Hz 20..20000, `q` 0.5..4 in 0.01 steps,
`g` -6..3 in 0.5 dB steps; `XOEQ_E_SCHEMA` for types, duplicates and a malformed `peq`, `XOEQ_E_RANGE` for
unknown keys and values), `xoeq_apply(cur, &patch, &out)` (a preset style sets its steps, explicit steps
apply on top, `custom` when they differ from the preset), `xoeq_json` (the `"eq":{...}` text, at most
`XOEQ_JSON_MAX` 480 bytes, no float formatting), `xoeq_sub_mask(cfg)` (slots with a LP1/LP2 at or below
200 Hz), `xoeq_valid`, `xoeq_pack`/`xoeq_unpack` (31-byte NVS record `xover_app`/`eq` with version and
checksum).
`xoapp.h`: `xoapp_user_apply(json, len)` (rate limit, parse, then `xoapp_src_apply`, then the EQ, then the volume; `XO_E_BUSY` over 4 per
second or while a transaction runs, `XO_E_SCHEMA`, `XO_E_RANGE`; nothing changes on error) and
`xoapp_user_json(out, cap)` (0 on error).

`userap_plan.h`, pure C: hand-over state machine (`userap_hand_event/next/done`, `userap_hand_admin_ap_allowed`):
the user AP is stopped before the admin AP starts and started again after the window closes, for every
close reason; the two are never requested together. `userap_pass_valid` (8..63 printable ASCII),
`userap_pass_generate` (12 characters, 32-symbol alphabet without look-alikes), `userap_ssid` (`xover-XXXX`).
`xouserap.h` (target): `xouserap_start`, `xouserap_set_pass`, `xouserap_set_enabled`, `xouserap_show`,
`xouserap_is_up`. NVS namespace `xover_sec`, keys `uap_pass` (string) and `uap_on` (u8, default off: `USERAP_ENABLED_DEFAULT`, V2-27); the
passphrase is never logged. `xonet_ap_start_wpa2(ssid, pass, channel, max_stations)`: visible WPA2-PSK soft-AP
(the user AP uses up to 4 clients and the admin AP channel setting). `adminwin_idf_set_handover(before, after)`:
hooks around the admin AP start and stop. Console: `userap set <pass>|show|off|on|setup`.

Setup network (ADR 0034, V2-13). `portal_plan.h`, pure C: `portal_trig_init/request/saved/failed/tick` and
`portal_trig_take_join` decide when `xover-connect` opens (no network stored; a stored network not joined
for `PORTAL_UNREACH_MS` 120 s, once per outage, re-armed by a join or a save; on request) and closes
(`PORTAL_OPEN_MS` 300 s, `PORTAL_SAVE_CLOSE_MS` 3 s after a save, or the admin window). `portal_dns_answer`
answers one standard query with exactly one question: type A class IN gets one A record (TTL 60 s) with the
setup address, any other type NOERROR without an answer; malformed queries, responses, other opcodes,
compression in the question, names over 255 bytes and messages over 512 bytes are dropped.
`portal_scan_merge` (no hidden names, strongest entry per name, strongest first, at most 16) and
`portal_scan_json` (`{"aps":[{"ssid":"...","rssi":-50,"open":false}]}`, names JSON-escaped).
`userap_plan.h` gains `USERAP_EV_PORTAL_OPEN/CLOSE` and `USERAP_ACT_START/STOP_PORTAL`: rank admin window,
then setup network, then user AP; never two up; a failed setup start drops the request.
`xouserap.h` gains `xouserap_portal_up`, `xouserap_portal_request`, `xouserap_portal_saved`,
`xouserap_portal_scan_json`. Its task (`xo_setup`, core 0) ticks the triggers every 200 ms, answers DNS on
UDP 53 only for soft-AP clients while the setup network is up, scans once after it opens, and calls
`xonet_sta_reload` after a save has closed it. `xonet_ap_start_setup(ssid, channel, max_stations)`: visible,
open, APSTA; the station neither joins nor retries while it is up. `adminwin_idf_set_portal(request, up)`:
the gesture hook and the LED source. `prov_gesture_take_portal` (hold 2 s, release, no second press within
3 s) and `prov_gesture_status_level` (setup up: 250 ms blink; station connected: on; else off).

### 2.5 xocfg: cfgstore (ADR 0023 D5)

`cfgstore.h`, pure C, core 0 only. A/B record of the device JSON over an
injected flash shim `cfgstore_io_t` (read, erase, NOR write; all return 0 on
success). Record: 32-byte header (magic `XCF1`, schema 1, seq, length 1..32768,
CRC-32 over header bytes 0..15 and payload, commit marker at offset 20) then
the payload. `cfgstore_load` returns the committed record with the newest
wrap-safe seq (`E_NONE` if none; `E_PARAM` if `cap < len`). `cfgstore_save`
writes the other slot: erase, header (marker staged), payload, read-back
verify, marker to zero, marker read-back. A record is active only once its
marker is zero, so power loss at any byte leaves the previous record active.
Errors: `OK`, `E_PARAM`, `E_NONE`, `E_IO`, `E_VERIFY` (`cfgstore_err_str`).

`cfgstore_part.h` (target only): `cfgstore_part_io(io)` fills `cfgstore_io_t` from the data partitions of subtype 0x40 (slot 0) and 0x41 (slot 1); `ESP_ERR_NOT_FOUND` if either is missing or smaller than `CFGSTORE_SLOT_BYTES`.
Callbacks use `esp_partition_read`, `esp_partition_erase_range` (whole partition) and `esp_partition_write` (raw NOR, no encryption in v1) and return 0 on `ESP_OK`, -1 otherwise.

### 2.5b xocfg: validation facade (ADR 0023)

`xocfg.h`, core 0 only. `xocfg_validate(json, len, committed, mode, out)` is the
only function the app calls to accept a document. Order, first failure wins:
NULL arguments (`E_PARAM`); `dspprot_cfg_from_json` and `dspchain_cfg_parse`
(`E_SCHEMA`, `E_RESOURCE`, `E_UNPROVISIONED`, `E_PROTECT`); protection block
extraction; output ids by slot; static peak-gain check with each output's
`peak_gain_cap_db` and the optional `peak_gain_limit_db` (`E_PROTECT`,
`E_RANGE`); weighting group-delay check (`E_PROTECT`); in `NETWORK` and `BOOT`
mode the P1 lock against `committed` (`E_PROTECT_LOCKED`, also when `committed`
is NULL). `ADMIN` skips only the P1 lock. On failure `*out` is zeroed.
`xo_err_str` names the 15 `xo_err_t` codes without the `XO_` prefix.
`xocfg_peak_warn(c)` (ADR 0017, amended 2026-12-04) is true when a validated
candidate has an output whose static peak gain (`max_db`) is above
`DSPPROT_STATIC_WARN_DB` (+18 dB); false for NULL or a zeroed candidate.

### 2.5b2 xocfg: response JSON (V1-26)

`xocfg_resp.h`, core 0 only. `xocfg_response_json(cand, id, out, cap)` writes `{"id":"<id>","f_hz":[983 numbers %.6g],"db":[983 numbers %.3f]}` for the output whose id matches in `cand` (grid `dspprot_static_grid`, bound `dspprot_static_bound_db`, about 18 KB). It returns the length, or 0 for NULL arguments, unknown id or too small `cap`. `xoapp_response_json(id, out, cap)` runs it on the last validated candidate under the app transaction lock. `GET /api/response?id=<id>` (no token, station interface only) answers 200 JSON, 400 `E_SCHEMA` for a missing or malformed `id`, 404 `E_NONE` for no active config or unknown id.

### 2.5c xocfg: arenas and build (ADR 0023, amended by ADR 0025)

`xocfg_build.h`, core 0 only. `xocfg_arenas_t` holds two chain arenas of
`XOCFG_ARENA_BYTES` (27536, the measured worst case of 96 sections) and ONE
dedicated protection instance of `XOCFG_PROT_BYTES` (25584, `dspprot_size_max()`).
`xocfg_build` builds only the chain of a validated candidate into the first free
arena, marks it busy and returns its index; `E_BUSY` if none is free, library
errors map to `E_RANGE`, `E_UNSTABLE`, `E_NOMEM`, else `E_PARAM`, and a failed
build leaves the arena free. `xocfg_build_protect(a, cand)` (re)builds the
protection instance at its fixed address; the caller guarantees the engine is
MUTED; a failed build leaves the previous instance untouched.
`xocfg_install_protect(a, engine)` sets the engine hook to that instance with
latency `XOVER_LIMITER_LOOKAHEAD_SAMPLES` (engine MUTED, `E_PARAM` if none was
built; ADR 0026). Chain swaps and releases never touch the
protection instance, so its limiter and thermal state carry across applies; it
is rebuilt only at boot and after an admin commit. `xocfg_release(r)` frees the
arena whose chain is `r` after `dspengine_take_retired`; `xocfg_discard(idx)`
frees an arena that was never activated.

## 3. Configuration file

The graph JSON format in the current schema is retired. The replacement
format uses top-level `v` for configuration version and `fs` for sample
rate. It defines optional input pre-chains and per-output input mixes and
ordered chains. Each output includes mandatory protection configuration.

JSON v1 is defined in `configs/schema.json` with a 2.1 example in
`configs/example_2way_sub.json`. It uses `v`, `fs`, `inputs`, optional `pre`,
and `outputs` containing `id`, `slot`, `in`, `chain`, and optional `protect`.
The schema handles closed local shapes; cross-field uniqueness, channel
membership, protected-record joins, protected limiter bounds, and static
response sufficiency are semantic validation. See ADRs 0012 and 0013.

A documented template is generated from the schema by `tools/gen_config_template.py` (V2-11,
ADR 0032): `web/config-template.jsonc` (whole-line `//` comments on every key: meaning, type,
unit, range, enums, array limits; protection values marked as examples) and its strict copy
`configs/example_template.json`. `tools/check.py` fails when either is stale. The admin page serves
the template at `GET /admin/template.jsonc`.

Unknown keys reject. Physical units are included in key names. Uploaded
configuration cannot modify the separately provisioned `drv`, `amp`, or
`supply` protected block.

## 4. HTTP and configuration lifecycle

The device control interface remains LAN-only with bounded JSON requests and
bearer-token authentication for writes. The endpoint table in section 4.1 is the
implemented V1 contract (ADR 0023 D8); the old `PUT /vars/{name}` graph
endpoint is not normative.

All configuration mutations share one transaction gate. Concurrent mutation
returns `E_BUSY` before building a candidate or writing storage. Preview or
slider movement must not persist configuration. Flash persistence occurs
only on an explicit user commit.

A committed candidate must pass schema, semantic, static protection, and
resource validation before activation. The DSP owner acknowledges activation
at a safe boundary. A rejected or uncertain transition fails closed. The
proposed 250 ms acknowledgement timeout is provisional and requires human
approval. See ADR 0011 for the transaction ordering and unresolved preview /
apply / commit details.

No HTTP or network path can modify the committed protection block outside an
admin window (ADR 0014 P1, P3). The window is armed only by the admin button
or the USB serial command, and while it is open the device serves its admin
page only to clients of its open, hidden-SSID access point; commits still need
the upload token (ADR 0022).

### 4.1 Endpoints (ADR 0023 D8)

`xoweb_srv.h` (V1-22, target only): `esp_err_t xoweb_start(void)` starts the main server on port 80 (control port 32768, 8 handlers, LRU purge, task stack 32768 bytes because `xoapp_apply` validates and builds on the handler stack (about 21.3 KB measured on the board, LOOPBACK-DSP; the PUT log line prints the stack high-water mark); a body receive fails after 3 consecutive recv timeouts). One wildcard handler per method (GET, PUT, POST) answers only on the station address; the request body goes through one static 32769-byte buffer. `xoapp_run` retries `xoweb_start` every second once `xonet_sta_connected()`. No route arms the admin window (S4). After the first successful start it also starts the mDNS responder (V2-08e, ADR 0030): host name `xover` (`xover.local`), service `_http._tcp` port 80, on the station and soft-AP interfaces; a failure is logged and leaves the server running. Network traffic: mDNS on UDP 5353 to 224.0.0.251, local link only (X5).

Pure helpers in `xoweb_req.h` route, bound and map errors. Bodies are JSON,
`Content-Type: application/json`, at most 32768 bytes. Routes answer only
requests on the station address (main) or the admin AP (admin, port 8080).
Anything else, including a wrong method or a trailing slash, is unknown.

| method | path | token | body | success |
|---|---|---|---|---|
| GET | `/` | no | - | `index.html` |
| GET | `/manifest.json` | no | - | web app manifest (`application/manifest+json`, cached 1 day) |
| GET | `/icon.png` | no | - | 192x192 app icon (`image/png`, cached 1 day) |
| GET | `/api/status` | no | - | status object |
| GET | `/api/config` | no | - | active document, or `{"err":"E_NONE"}` 404 |
| PUT | `/api/config` | yes | config document | `{"ok":true}`, or `{"ok":true,"warnings":["W_PEAK_GAIN_HIGH"]}` when an output's static peak gain is above +18 dB (ADR 0017) |
| POST | `/api/config/commit` | yes | empty | `{"ok":true,"seq":N}` |
| GET | `/api/response?id=<out id>` | no | - | `{"f_hz":[...],"db":[...]}` |
| GET | `/api/user` | no | - | `{"src":"aux","list":["aux"],"vol_db":-20,"eq":{"on":true,"style":"flat","rumble":0,...,"air":0,"sub":0,"peq":[{"on":false,"f":1000,"q":1.00,"g":0},...]}}` (ADR 0038) |
| PUT | `/api/user` | no | any of `{"src":"aux","vol_db":-20,"eq":{...}}` (whole dB, -60..0; `eq` any subset of its keys, ADR 0038), at most 640 bytes | `{"ok":true}`; `E_RANGE`, `E_SCHEMA`, `E_BUSY` (over 4 per second or busy) |
| GET | `/api/wifi` (user AP only) | no | - | `{"configured":true,"connected":false,"reason":201,"ip":"0.0.0.0"}` (`reason`: ESP-IDF reason of the last failed join, 0 if none), V2-12, ADR 0033 |
| PUT | `/api/wifi` (user AP only) | setup code | `{"ssid":"...","pass":"...","code":"..."}`, at most 512 bytes | `{"ok":true}` (stored, joining); `E_SCHEMA`, `E_AUTH` (wrong code), `E_BUSY` (5 wrong codes, until reboot), `E_IO` |
| GET | `/admin` or `/` (8080) | no | - | `admin.html` |
| PUT | `/admin/config` (8080) | yes | config document with protection | `{"ok":true}`, or with `"warnings":["W_PEAK_GAIN_HIGH"]` as for `PUT /api/config` |
| GET | `/admin/template.jsonc` (8080) | no | - | documented configuration template (`text/plain; charset=utf-8`, `Content-Disposition: attachment`), V2-11, ADR 0032 |

Port 80 serves both networks (ADR 0028 decision 4, amended by V2-06b). `xoweb_pick_table(on_sta, from_ap,
userap_up, portal_up)` picks the route table per request: station clients get the station routes above; clients of
the user AP (WPA2 soft-AP) get only `/`, `/manifest.json`, `/icon.png`, `/api/status`, `GET` and
`PUT /api/user`, `GET` and `PUT /api/wifi` (V2-12), and only while the user AP is up; any other client (an admin AP client) gets `E_NONE`. The `/api/user` routes need no token.
While the setup network `xover-connect` is up (V2-13, ADR 0034) its clients get `XOWEB_TABLE_PORTAL` only
(`xoweb_route_portal`):

| Method | Path (setup network only) | Token | Body | Answer |
|---|---|---|---|---|
| GET | `/` | no | - | `setup.html` (`Cache-Control: no-store`) |
| GET | `/api/scan` | no | - | `{"aps":[{"ssid":"Home","rssi":-50,"open":false}]}` (found when it opened) |
| PUT | `/api/setup` | no | `{"ssid":"...","pass":"..."}`, at most 512 bytes | `{"ok":true}` (stored; closes in 3 s, then joins); `E_SCHEMA`, `E_IO` |
| GET | any other path | no | - | `302` to `http://192.168.4.1/` (phones then show the page) |

Other methods on other paths get `E_NONE`. `xoweb_wifi_parse_setup` checks the `PUT /api/setup` body with
the `PUT /api/wifi` rules but exactly the two keys `ssid` and `pass`.
`xoweb_route_t` gains `XOWEB_ROUTE_MANIFEST` and `XOWEB_ROUTE_ICON` (V2-09b, ADR 0028 amendment
2026-12-04); `xoweb_route_on_userap` is true for both. They are embedded constants served without
the shared document buffer. Since V2-12 the page has a Wi-Fi password input, shown only when `GET /api/wifi`
answers (user AP clients); browsers may flag it as not secure over HTTP, while the user AP link is WPA2.

`xoweb_wifi.h` (pure, host-tested, V2-12, ADR 0033): `xoweb_wifi_parse(body, &req)` checks the
`PUT /api/wifi` body (exactly `ssid` 1..32 bytes, `pass` empty or 8..64, `code` 10 characters, no
other key, no `\u0000`) and wipes `req` on any error; `xoweb_wifi_code_eq` compares the setup code in
constant time; `xoweb_wifi_locked(fails)` is true from 5 wrong codes; `xoweb_wifi_req_wipe`. The
handler checks bounds, lockout, schema, code, then `xosec_nvs_wifi_set` and `xonet_sta_reload`; the
setup code is the BLE proof of possession (`xoprov_pop_get`). `xoweb_req.h` gains
`XOWEB_ROUTE_WIFI_GET`, `XOWEB_ROUTE_WIFI_PUT` (user AP table only) and `XOWEB_WIFI_PUT_MAX` (512).

Errors are `{"err":"E_..."}` with status: `E_SCHEMA`, `E_RESOURCE`, `E_RANGE`,
`E_UNSTABLE`, `E_EMPTY` 400; `E_AUTH`, `E_NOTOKEN` 401; `E_PROTECT` 422;
`E_PROTECT_LOCKED` 423; `E_UNPROVISIONED`, `E_BUSY` 409; `E_TOO_LARGE` 413;
`E_MEDIA` 415; `E_FAULT` 503; `E_NOMEM`, `E_IO` and unknown names 500;
`E_NONE` 404.

Admin server (port 8080, ADR 0023 D7 amendment, gate `xoweb_admin_gate`). The
gate runs in this order for `PUT /admin/config`:

1. Window closed, sealed, or the client is not on the admin AP: 404 with the
   unknown-path answer, as if the route did not exist.
2. Rate limit (one attempt per second): 409 `E_BUSY`.
3. `Host` or `Origin` not allowed: 403 `E_AUTH`.
4. Token missing or wrong: 401 `E_AUTH`. A bad or missing token counts toward
   the 5-failure limit, which closes the window. `E_BUSY` never counts.
5. Body checks, then the commit. A successful commit seals the window (single
   use) and closes it. Outputs stay muted while the window is open.

The admin window opens only from the admin button (held 5 s after boot) or the
USB console `admin arm`. It closes on the first successful commit, after 300 s,
on reboot, on a second 5 s hold, after 5 failed authentication attempts, or when
no station joins within the connect timeout (ADR 0022). No route opens it.

Shared buffer: the main and admin servers share one 32 KB document buffer under
a lock. Every main-server route except `GET /` and `POST /api/config/commit`
takes that lock, and a request that finds it held gets `E_BUSY` 409.

### BLE provisioning (ADR 0027, V2-02)

A separate boot mode, not a network API. It is entered only by the physical gesture
(`prov_gesture_take_event`, V2-01) or the USB console command `prov start`; both set a one-shot flag
(NVS namespace `xover_sec`, key `prov_boot`) and reboot. Nothing over HTTP, JSON or BLE can set it.
Boot step 1 (`xoapp_run`) reads and clears the flag first (`xoprov_boot_take`); a flag that cannot be
cleared is ignored. In the mode the mute pin stays low (S2), and no audio pipeline, DSP engine or HTTP
server runs.

- Transport: BLE peripheral (NimBLE), name `xover-prov-XXXX` (last two bytes of the BT MAC, upper-case
  hex). ESP-IDF `wifi_provisioning` with `protocomm`, default service UUIDs, so the ESP BLE Provisioning
  app (Android, iOS) and `esp-prov` work. Radio interface: BLE, only in this mode, up to 180 s (X5).
- Security: protocomm security 2 (SRP6a, AES-GCM), user name `wifiprov`. Security 0 and 1 are not
  offered. The proof of possession is 10 characters from `0123456789ABCDEFGHJKMNPQRSTVWXYZ`
  (`xoprov_pop_valid`), generated once from `esp_fill_random` and stored in NVS `xover_sec`, key
  `prov_pop`. It is shown only by the console command `prov pop` (`OK <pop>`), never logged (X2).
- Writes: only the station SSID (1 to 32 bytes) and password (empty or 8 to 64 bytes) through
  `xosec_nvs_wifi_set`, and only after the device joined the network (`WIFI_PROV_CRED_SUCCESS`).
  It cannot read or change the protection block, the upload token or any configuration. Wi-Fi
  credentials are kept in RAM by the Wi-Fi driver, not in its own NVS area.
- End: 180 s timeout, any error or a success all reboot into normal mode; a timeout or error leaves the
  old credentials unchanged. LED: steady while advertising, 1 Hz while a phone is connected.
- Public pure API `xoprov_logic.h`: `xoprov_boot_decide`, `xoprov_timed_out`, `xoprov_pop_from_random`,
  `xoprov_pop_valid`, `xoprov_pop_resolve`, `xoprov_name`, `xoprov_creds_valid`. Glue `xoprov.h`:
  `xoprov_boot_take`, `xoprov_request`, `xoprov_pop_get`, `xoprov_run`. Console parser gains
  `XOCONS_CMD_PROV_START` and `XOCONS_CMD_PROV_POP`.

## 5. Persistent storage

- The committed protection block is a versioned two-slot NVS record
  (namespace `xover_prot`, keys `prot_a`/`prot_b`, ADR 0022), written only by
  a commit inside an admin window. Missing or corrupt means muted.
- The admin AP is open and hidden; its SSID is `xover-admin-XXXX` from the
  soft-AP MAC or the Kconfig `XOVER_ADMIN_AP_SSID` override (ADR 0022). The
  upload token is a per-device NVS secret (X2, T43).
- User configuration uses the existing A/B slot concept, with header,
  version, length, and CRC validation.
- An inactive slot is not considered active merely because it was staged.
  Selector publication follows the human-approved explicit-commit protocol.
- The flash endurance budget and final commit ordering are open human
  decisions. A one-second write-rate floor is not accepted as proof of flash
  endurance.

Exact partition sizes and flash facts remain unverified until confirmed for
the selected module.

## Frozen planning authority

- ADR 0012: chain-per-output architecture and compiled execution tables.
- ADR 0013: protected block and mandatory protection pipeline.
- ADR 0008: per-output limit curves and static conservative response bound.
- ADR 0010: pure protection comparator contract and Step 4 prototype.
- ADR 0011: configuration mutation, explicit commit, and response ownership.
- ADR 0009 timing material, if present in the approved planning baseline,
  remains separate from the chain architecture.
- ADR 0019: dspchain runtime contract (proposed).
- ADR 0020: dspchain configuration parser.
- ADR 0021: dspprot protection DSP (proposed).
- ADR 0022: admin window access point, LED patterns and the protected-block record.

On conflict between this document, an ADR, source headers, or a task bundle,
stop and escalate. No implementation task may infer a missing signature or
safety value.
