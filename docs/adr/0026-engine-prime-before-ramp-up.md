# ADR 0026: engine primes the protection lookahead before every ramp-up (S7)

Status: Proposed (V1-32). Changes safety behaviour (AGENTS S7); needs the maintainer's review
(docs/questions.md Q22).

## Context
`dspengine_process` runs the chain, then the protection hook (`dspprot_process`), then the
system gain ramp `sys[s]`. `dspprot` delays the audio by a fixed lookahead of
`XOVER_LIMITER_LOOKAHEAD_SAMPLES` = 576 frames (12 ms; ADR 0014 section 3, ADR 0021). The
engine started the 1000-frame ramp-up in the activation block. For the first 576 frames the
hook output was its old delay-line content (zeros after boot, the old chain's tail after a
swap), so the ramp rose over silence or old audio and the new audio appeared at about 0.55
gain: a step from silence to about -5 dB below the signal, against S7 (">= 20 ms up, no step
larger than -60 dBFS").

Board evidence (LOOPBACK-DSP, slot 0 flat chain, 1 kHz at -30 dBFS, 1 ms window peaks in % of
the steady peak): ramp up `0 0 54 62 66 71 76 81 86 90 95 99`, 1 % -> 99 % in 9 ms (gate
>= 19 ms); ramp down 22 ms (correct). The capture was intact: 14848 frames, max read gap
4961 us, no underrun, resync or TX timeout during the ramp.

## Decision
1. Every RAMP_UP starts with a PRIME phase: the engine runs the new chain and the hook for
   the hook latency with the system gains held at 0 and writes exactly 0 to every output.
   Only then does it call `dsp_gain_set_target(..., 1.0f, DSPENGINE_RAMP_UP_FRAMES)`. This
   applies to activation from MUTED and to the swap branch after RAMP_DOWN.
2. The latency is a parameter of the installed hook:
   `dspengine_set_protect(e, fn, ctx, covered_mask, ceiling_lin, latency_frames)`.
   `xocfg_install_protect` passes `XOVER_LIMITER_LOOKAHEAD_SAMPLES`; a hook without delay
   passes 0 (no PRIME). This keeps dspchain free of any dspprot dependency. `latency_frames`
   above `DSPENGINE_PRIME_MAX_FRAMES` (4800, 100 ms) is `E_PARAM`. Without a hook the engine
   cannot activate a chain (`E_PROTECT`), so the prime is never skipped for a protected slot.
3. PRIME is counted in frames across blocks and ends at a block boundary, so it lasts
   `ceil(latency / n_frames)` blocks (576 frames = 9 blocks of 64), never less than the
   latency.
4. PRIME is reported as `DSPENGINE_RAMP_UP`; the state enum is unchanged. `xoapp_idf.c` takes
   RAMP_UP or RUN as the activation ack (250 ms), `xomute` treats RAMP_UP as running; both
   stay correct because the output is exactly 0 during PRIME.
5. A stop request during PRIME mutes at the end of that block (output is already 0): the
   active chain moves to `retired`, the state to MUTED. If `retired` still holds the chain of
   the swap that just ended, the engine stays in PRIME (silent) until core 0 has taken it, so
   no retired pointer is overwritten (compare-exchange on `retired`). NaN/Inf after the hook
   during PRIME takes the existing fault path.
6. R1: no heap, logging, locks or double; the added RT work is one compare of `prime_left`
   per block; a PRIME block skips the clamp and the system gain.

## Consequences
Activation reaches RUN 12 ms later (25 blocks instead of 16); a swap takes 41 blocks
(55 ms) instead of 32. Host tests with fixed block counts were adjusted
(`test_xocfg_build`). The S7 ramp itself (1000 frames up and down) is unchanged.

## Verification
`host/tests/test_dspengine_prime.c` (real `dspprot` from `configs/examples/loopback_dsp.json`
through xocfg and dspfeed): output exactly 0 for the first 576 frames, envelope never above
the ramp slope from zero, 1 % -> 99 % >= 960 frames, the same for a swap with no old-chain
audio after the ramp-down, stop during PRIME, NaN during PRIME. HOST-VERIFIED. Board
behaviour UNVERIFIED until the LOOPBACK-DSP run is repeated.
