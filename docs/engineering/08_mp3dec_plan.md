# 08 - mp3dec plan: MPEG-1/2/2.5 Layer III decoder component

**Status:** proposed, not approved. Task IDs are placeholders (`MP3-S0` .. `MP3-S5`); the maintainer assigns real ones and adds them to `task_state.json`.
**Basis:** hand-over snapshot `mp3_decoder_v2.zip` (Stage 2 of 5), reviewed in `docs/review/2026-12-02-mp3dec-v2-review.md`.

## 1. Goal and boundaries

Decode MP3 byte streams to interleaved s16 PCM on core 0, feeding a ring (T41 / `audiosrc`). Not real time: no DSP-task code (no `*_rt.c`), but the same discipline: C11, no heap after init, no double in the decoder (float32 for the DSP stages, see 2.4), no recursion, every loop bounded by a named constant, no global mutable state.

Out of scope: resampling to 48 kHz (done downstream by the existing converter), tag parsing beyond skipping ID3v2/Xing, free-format streams, MPEG-2 multichannel, layers I/II.

## 2. Decisions

Recorded from the maintainer's answers of 2026-12-02 (items 1-3), plus one recommendation that still needs a yes (item 4).

1. **Own decoder (decided).** This component is our own clean-room MP3 decoder, written to avoid third-party licence exposure. The MP3 path of ESP32-audioI2S (`docs/audio-source.md`) is not used. Consequence: implement from the ISO formulas; do not copy, port or closely paraphrase any existing decoder's code, comments or table layout. An ADR and a `docs/audio-source.md` update land with S6 (C5, X4).
2. **Sample rate (decided).** The decoder outputs the stream's native rate (8 to 48 kHz) and does no resampling. The existing sample-rate converter takes it to 48 kHz downstream; the 48 kHz pipeline starts after that. Hi-fi consequence: hand the converter more than 16 bits (see item 4), otherwise the 16-bit rounding happens before the converter and is wasted headroom.
3. **Accuracy gate (hi-fi target; supersedes the earlier 4 LSB / 1.0 LSB proposal).** Fixed here before S5 so it cannot drift to fit the result (V3). Two parts, both HOST-VERIFIED on all 10 golden files:
   - **A, s16 output vs the ffmpeg `.pcm`** (sample-aligned, no delay trimming): equal sample count, max abs error <= 2 LSB, RMS error <= 0.6 LSB. 2 LSB is the ISO 11172-4 full-accuracy peak limit; two independent s16 roundings alone can differ by around 0.4 LSB RMS, so 0.6 leaves a little room for the decoder's own error.
   - **B, high-resolution output vs a float64 reference chain** in the host test (same Huffman integers in, double-precision requantise, stereo, IMDCT and synthesis): RMS error <= -110 dBFS, peak <= -100 dBFS. This is the real hi-fi gate; it is what stops 16-bit rounding hiding decoder error.
   If S5 misses a number, the answer is an ADR with measured data and human approval, not a looser gate. The numbers were chosen by the assistant from your hi-fi direction; change them now if you want different ones.
4. **Arithmetic and output format (recommendation, needs your OK before S0).** Use float32 for requantisation, stereo, IMDCT, overlap and synthesis, and integers for bitstream and Huffman. Reason: the S3 has a hardware single-precision FPU with fused multiply-add, so float32 gives about 24-bit mantissa accuracy at good speed with less tuning than 32-bit fixed point; this meets item 3 B with margin and is faster to get right. No `double` anywhere in firmware (software FP on the S3). The baseline's "no float" was its author's choice, not a repo rule (R1 bans double in RT code). Output API in S5: keep the s16 call and add a float32 PCM call for the converter. **Open question: what sample format does your sample-rate converter take (float32, int32 or s16)?** If you prefer fixed point, say so and S0 keeps 32-bit Q-formats with 64-bit accumulation instead.
5. **Budgets (proposed).** `sizeof(mp3dec_t)` <= 20 KiB, decoder stack <= 4 KiB, tables in flash <= 64 KiB (flash is 16 MB; a float32 `pow43` table is 32 KiB), worst-case decode <= 8 ms per MPEG-1 frame (26 ms of audio) on one S3 core at 240 MHz. The time number is HW-VERIFIED by a human only. Accuracy first: no speed optimisation that costs the gate; optimise after S5 passes (table-driven Huffman, skipping the zero region in IMDCT/synthesis, hot loops in IRAM).
6. **Table source.** Huffman (ISO 11172-3 Table 3-B.7) and the 512-entry synthesis window (Table 3-B.3) come from the standard text. A CC0 source (minimp3) is acceptable only as a cross-check or if the standard text is unavailable, recorded in `docs/licenses.md`. Not mpg123 or libmad (GPL), ffmpeg/LAME (LGPL), Helix (RPSL). Models must not type these tables from memory.

## 3. Stages (one task card = one branch = one PR)

| Stage | Content | Exit gate (all HOST-VERIFIED) |
|---|---|---|
| **S0 baseline repair** | Fix review items B2-B4, C1, C2, C4, C8, C9; adopt the generated `pow43` table or round-to-nearest cube root; float32 arithmetic and overlap/V buffers per 2.4; drop dead code; component CMake + host CMake target; test file matched to the code. No new DSP. Still outputs silence. | `python tools/check.py`, host build `-Werror`, ctest green, ASan+UBSan green |
| **S3 Huffman** | All 32 big_values tables + count1 A/B from a verified source file via `tools/transcribe_huff.py`; fast decode (table-driven, not linear scan); correct region boundaries (samples), sign/linbits order; `part2_3_length` accounting. | per-table prefix-free + Kraft sum checks; encode-then-decode round trip over every table entry; 10 golden streams parse with zero Huffman errors and `part2_3` bit accounting exact on every granule |
| **S4 spectrum to subband** | Requantiser fix (top band, short/mixed, pretab, LSF), MS stereo, intensity stereo (MPEG-1 and LSF), short-block reorder, alias reduction, IMDCT (long/start/short/stop, mixed), overlap-add, frequency inversion. | each stage vs a double-precision reference in the host test (not in firmware); max error stated in the PR |
| **S5 synthesis and PCM** | Polyphase synthesis (DCT-32 + window), s16 saturation, wire up the real frame loop, remove the silence path. | accuracy gate 2.3 A and B on all 10 golden files, plus a float32 PCM output call; truncated, corrupt and random-garbage fuzz inputs never crash and always make progress |
| **S6 integration** | ADR for the public contract; `docs/api.md`; `docs/licenses.md`; design.md budget row; glue to the audio ring; target build; WCET bench script. | `idf.py build` clean; HW time number recorded by a human in `docs/bringup-log.md` |

S0 must merge before S3. S3 -> S4 -> S5 are strictly sequential (each needs the previous output). S6 can start its docs half after S0.

## 4. Test strategy

- Golden vectors already in `host/tests/golden/` are the end-to-end oracle; never edit them (V3). Locations come from `MP3DEC_GOLDEN_DIR`.
- Not covered by LAME-made vectors: mixed blocks, intensity stereo, free-format, CRC frames. Hand-built synthetic frames are required for those (bit-exact side-info/Huffman construction in the test).
- Mid-pipeline checks use double-precision straightforward formulas inside the host test only.
- Fuzz: truncate at every byte offset of a golden stream; flip random bits; feed 1-byte chunks and whole-file chunks and require identical output.

## 5. Risks

- Accuracy: measure after each stage against the float64 reference, not only at the end of S5. If fixed point is chosen instead of float32, the -110 dBFS gate is the risk.
- Short-block and mixed-block details (region boundaries for window-switched granules, LSF scalefactor partitions, 8 kHz tables) are easy to get subtly wrong; the 10 golden files exercise most of them, so run them as soon as S3 can produce `is_int[]`.
- Time budget on the S3 is unmeasured; do not optimise before S5 passes the accuracy gate.
