# 08 - mp3dec plan: MPEG-1/2/2.5 Layer III decoder component

**Status:** proposed, not approved. Task IDs are placeholders (`MP3-S0` .. `MP3-S5`); the maintainer assigns real ones and adds them to `task_state.json`.
**Basis:** hand-over snapshot `mp3_decoder_v2.zip` (Stage 2 of 5), reviewed in `docs/review/2026-12-02-mp3dec-v2-review.md`.

## 1. Goal and boundaries

Decode MP3 byte streams to interleaved s16 PCM on core 0, feeding a ring (T41 / `audiosrc`). Not real time: no DSP-task code (no `*_rt.c`), but the same discipline: C11, no heap after init, no float in the decoder, no recursion, every loop bounded by a named constant, no global mutable state.

Out of scope: resampling to 48 kHz, tag parsing beyond skipping ID3v2/Xing, free-format streams, MPEG-2 multichannel, layers I/II.

## 2. Decisions needed from the maintainer (stop-and-ask items)

1. **Which decoder?** `docs/audio-source.md` names ESP32-audioI2S as the candidate. Confirm this component replaces its MP3 path, or is only a host/reference exercise. Needs an ADR either way.
2. **48 kHz.** The product runs 48 kHz fixed. The golden set is 8-48 kHz. Decide: resample (new task), restrict to 48 kHz MP3s, or reconfigure the clock. The decoder itself outputs the stream's native rate.
3. **Accuracy gate (V3: fixed before the stage that must meet it).** Proposed, per golden file, decoded vs the ffmpeg `.pcm` of the same name, sample-aligned (the `.pcm` files have no delay trimming): frame count equal, max abs error <= 4 LSB, RMS error <= 1.0 LSB. Approve or change *before* S5 starts. If S5 misses it, the answer is an ADR with measured data, not a looser gate.
4. **Budgets (proposed).** `sizeof(mp3dec_t)` <= 20 KiB, decoder stack <= 4 KiB, tables in flash <= 24 KiB, worst-case decode <= 8 ms per MPEG-1 frame (26 ms of audio) on one S3 core at 240 MHz. The time number is HW-VERIFIED by a human only.
5. **Table source.** Huffman (ISO 11172-3 Table 3-B.7) and the 512-entry synthesis window (Table 3-B.3) must come from the standard or from a CC0 source (minimp3 is CC0). Not mpg123 or libmad (GPL), ffmpeg/LAME (LGPL), Helix (RPSL). Record the source and licence in `docs/licenses.md`. Models must not type these tables from memory.

## 3. Stages (one task card = one branch = one PR)

| Stage | Content | Exit gate (all HOST-VERIFIED) |
|---|---|---|
| **S0 baseline repair** | Fix review items B2-B4, C1, C2, C4, C8, C9; adopt the generated `pow43` table or round-to-nearest cube root; `int32` overlap history (Q-format decided and written once); drop dead code; component CMake + host CMake target; test file matched to the code. No new DSP. Still outputs silence. | `python tools/check.py`, host build `-Werror`, ctest green, ASan+UBSan green |
| **S3 Huffman** | All 32 big_values tables + count1 A/B from a verified source file via `tools/transcribe_huff.py`; fast decode (table-driven, not linear scan); correct region boundaries (samples), sign/linbits order; `part2_3_length` accounting. | per-table prefix-free + Kraft sum checks; encode-then-decode round trip over every table entry; 10 golden streams parse with zero Huffman errors and `part2_3` bit accounting exact on every granule |
| **S4 spectrum to subband** | Requantiser fix (top band, short/mixed, pretab, LSF), MS stereo, intensity stereo (MPEG-1 and LSF), short-block reorder, alias reduction, IMDCT (long/start/short/stop, mixed), overlap-add, frequency inversion. | each stage vs a double-precision reference in the host test (not in firmware); max error stated in the PR |
| **S5 synthesis and PCM** | Polyphase synthesis (DCT-32 + window), s16 saturation, wire up the real frame loop, remove the silence path. | accuracy gate in section 2.3 on all 10 golden files; truncated, corrupt and random-garbage fuzz inputs never crash and always make progress |
| **S6 integration** | ADR for the public contract; `docs/api.md`; `docs/licenses.md`; design.md budget row; glue to the audio ring; target build; WCET bench script. | `idf.py build` clean; HW time number recorded by a human in `docs/bringup-log.md` |

S0 must merge before S3. S3 -> S4 -> S5 are strictly sequential (each needs the previous output). S6 can start its docs half after S0.

## 4. Test strategy

- Golden vectors already in `host/tests/golden/` are the end-to-end oracle; never edit them (V3). Locations come from `MP3DEC_GOLDEN_DIR`.
- Not covered by LAME-made vectors: mixed blocks, intensity stereo, free-format, CRC frames. Hand-built synthetic frames are required for those (bit-exact side-info/Huffman construction in the test).
- Mid-pipeline checks use double-precision straightforward formulas inside the host test only.
- Fuzz: truncate at every byte offset of a golden stream; flip random bits; feed 1-byte chunks and whole-file chunks and require identical output.

## 5. Risks

- Fixed-point accuracy may miss the gate with 32-bit paths. Mitigation: decide Q-formats in S0, measure after S4 per stage, not only at the end.
- Short-block and mixed-block details (region boundaries for window-switched granules, LSF scalefactor partitions, 8 kHz tables) are easy to get subtly wrong; the 10 golden files exercise most of them, so run them as soon as S3 can produce `is_int[]`.
- Time budget on the S3 is unmeasured; do not optimise before S5 passes the accuracy gate.
