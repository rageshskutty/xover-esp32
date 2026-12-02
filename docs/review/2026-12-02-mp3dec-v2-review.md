# Review: `mp3_decoder_v2.zip` (mp3dec Stage 2, hand-over snapshot)

Reviewed 2026-12-02 against `main` at 355c223. Label for everything below: HOST-VERIFIED where a command was run, otherwise "by reading" (UNVERIFIED).

## Verdict

**Not ready to merge, and not a working decoder yet.** It is a sound skeleton (header parse, side info, reservoir, API contract) that currently outputs silence. It was not committed to the repo. The plan to finish it is `docs/engineering/08_mp3dec_plan.md`; the prompts for the coding model are `docs/engineering/prompts/MP3DEC.md`.

## Is it already in git?

No. `main` has no `mp3dec` component and no open PR or branch for it. The repo only has the MP3 golden vectors (`host/tests/golden/*.mp3|*.pcm`, `manifest.json`) and `tools/gen_mp3_vectors.py`. There are no review comments on it anywhere (all 20 most recent PRs are unrelated closed PRs).

## Blockers

| # | Finding | How established |
|---|---|---|
| B1 | Output is always silence. Huffman tables exist only for 1 and 2 (3, 5-13, 15-31 are stubs). `count1` is not implemented: in production `mp3dec_huff_decode` returns -1 for every real frame, and under `MP3DEC_TESTING` it fakes success. No MS/intensity stereo, reorder, alias reduction, IMDCT or polyphase. | by reading |
| B2 | `host/tests/test_mp3dec.c` does not compile against the zip's sources: it calls `mp3dec_decode_scalefactors(..., 5 args)`, `mp3dec_region_bounds` and `mp3dec_set_huff_done_cb`, none of which exist. The test is from a different revision than the code. | HOST-VERIFIED (`gcc -std=c11 -Wall -Wextra`, 3 errors/warnings) |
| B3 | Six files are 0 bytes: `mp3dec_huff_data.h`, `mp3dec_requant_table.h`, `tools/gen_mp3_vectors.py`, `host/CMakeLists_snippet.txt`, `host/tests/golden/manifest.json`, `.gitignore`. The repo already has real `tools/gen_mp3_vectors.py` and `manifest.json`; the empty copies must not overwrite them. | HOST-VERIFIED (`wc -c`) |
| B4 | `mp3dec_huff_types.h` defines `hcode_t` and `mp3dec_huff.c` defines it again locally; this breaks the moment the generated data header is included. `mp3dec_internal.h` declares `mp3dec_huff_decode` / `mp3dec_requantise` and the `MP3DEC_TESTING` block twice. | by reading |

The 5 sources do compile clean with `-Wall -Wextra -Wconversion -Werror` (HOST-VERIFIED), so the problems are correctness and completeness, not warnings.

## Correctness bugs

- **C1 `pow2_quarter_Q30[1]` is wrong**: 1276833799, exact is 1276901417 (-5.3e-5 relative). Entries 0, 2, 3 are fine (index 3 is off by 3e-6). HOST-VERIFIED.
- **C2 pow43 accuracy claim is false**: file says "relative error < 5e-5"; worst case over 1..8206 is 1.5e-4 (at is=4), caused by flooring the cube root. HOST-VERIFIED. It also runs a 17-step binary search per coefficient; the generator `tools/gen_requant_table.py` exists but is unused and its output header is empty.
- **C3 Requantiser drops the top band**: loops stop at long sfb 20 (`sfb < 21`) and short sfb 11 (`sfb < 12`), then zero-fill. Band 21 (samples 418-575 at 44.1 kHz) and short band 12 have no scalefactor but must still be requantised with sf = 0. Loses everything above about 16 kHz. By reading.
- **C4 Scalefactor decode is not spec-correct**:
  - reads 22 long bands (band 21 has no scalefactor) and 13 short bands (12 only);
  - short blocks loop window-outer, band-inner; the spec order is band-outer, window-inner;
  - MPEG-1 short/mixed uses `slen[1]`, which was set equal to `slen[0]`, so bands 6-11 use slen1 instead of slen2;
  - MPEG-2 (LSF) ignores the per-`scalefac_compress` partition tables (it hard-codes 6/11/16), and the 400-499 case puts `slen` in the wrong slot;
  - the header comment "scalefactors come after Huffman data" is wrong: part2 (scalefactors) precedes part3 (Huffman).
  By reading.
- **C5 Huffman decode order and regions**:
  - sign and linbits order is wrong. Spec per pair: x linbits, x sign, y linbits, y sign. Code reads both linbits then both signs.
  - region boundaries are compared to `pair_idx` (pairs) but come from sfb tables (samples). Off by 2x.
  - window-switched `region1_count = 36 - big_values` in `parse_side_info` is meaningless (the decoder ignores it, so it is dead and misleading).
  - decoding is a linear scan of the table per symbol (up to 256 entries) with a 25-bit peek, which is slow on the S3.
  By reading.
- **C6 8 kHz (MPEG-2.5) band tables are assumed equal to 16 kHz.** I believe 8 kHz has its own tables (e.g. long boundaries 0,12,24,36,48,60,72,88,...); the file itself says "LOW confidence". Must be checked against `m25_8k_mono_16.mp3`, not guessed. MPEG-2 (22.05/24/16) rows match what I know of ISO 13818-3, but the file says "from memory"; confirm with the golden vectors too.
- **C7 Fixed-point choices will limit accuracy**: `hist` is `int16` Q12 (noise floor around -72 dB), `synth_v` has 512 entries (a direct spec synthesis needs 1024; 512 only works with a specific fast algorithm), and the Q-format is stated three ways (xr Q24 in `mp3dec_internal.h`, Q20 in `requant.c`).
- **C8 Robustness**: resync accepts a single header without checking that the next frame also starts with sync; reserved emphasis is rejected as a bad header (decoders such as ffmpeg tolerate it); CRC is never checked; `encoder_delay`/`encoder_padding` exist in `mp3dec_info_t` but nothing fills them.
- **C9 Hygiene**: `mp3dec.c` and `mp3dec.h` contain non-UTF-8 bytes (Windows-1252 section signs); `MP3DEC_TESTING` adds a global mutable counter while the header promises "no global mutable state".

## What is good (keep)

Header parse, bitrate/sample-rate/frame-length tables, side-info bit layout for MPEG-1 and MPEG-2, `pretab`, MPEG-1 `slen` table, Huffman tables 1 and 2 (match ISO), requantiser exponent maths (Q-shifts derive correctly), the bit-reservoir approach, the push API with the explicit EOS drain contract, no float, no heap, state in a caller-owned struct.

## Repo-rule gaps (AGENTS.md)

- C5: new public header `mp3dec.h` needs an ADR and a `docs/api.md` entry in the same PR.
- X4: new tables from a third-party source need a licence record in `docs/licenses.md`. Do not vendor GPL, LGPL or RPSL code; tables must be transcribed from ISO 11172-3 or from a CC0 source and recorded as such.
- V1/V2: tables marked "from memory" must be verified (golden vectors, Kraft/prefix checks) before they ship.
- C2/C6: every numeric stage needs a test; golden gate numbers need approval before the stage that must meet them (V3).
- Scope question for the maintainer: this decoder duplicates the MP3 path of the candidate library in `docs/audio-source.md` (ESP32-audioI2S). An ADR should say which one is used. Also, the product runs at 48 kHz fixed, while the golden set is mostly 44.1 kHz or lower, so a resampler decision is needed before MP3 playback is useful.
