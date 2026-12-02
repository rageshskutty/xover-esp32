# mp3dec prompt bundle (for DeepSeek or any coding model)

Use one stage prompt at a time, in order (S0, S3, S4, S5). Always paste the **Shared preamble** first, then one stage. Do not start a stage until the previous one is merged and its gate numbers are in the PR. Plan: `docs/engineering/08_mp3dec_plan.md`. Review of the baseline: `docs/review/2026-12-02-mp3dec-v2-review.md`.

Attach to the model: the repo (or at least `AGENTS.md`, `host/CMakeLists.txt`, `host/tests/golden/`), and for S0 the file `mp3_decoder_v2.zip`.

---

## Shared preamble (paste first, every time)

```
You are finishing an MPEG-1/2/2.5 Layer III (MP3) decoder component for an ESP32-S3 project.
Repo: https://github.com/rageshskutty/xover-esp32. Read AGENTS.md first; it overrides this prompt.

Component: firmware/components/mp3dec/ (public header include/mp3dec.h, private mp3dec_internal.h).
Push API (keep it unchanged unless a stage says so):
  mp3dec_err_t mp3dec_decode(mp3dec_t *dec, const uint8_t *in, size_t in_len,
      int16_t *out, size_t out_cap, size_t *consumed, size_t *out_samples, mp3dec_info_t *info);
  Caller must drain with in==NULL,in_len==0 until the status is not MP3DEC_OK.
  Output: interleaved s16, one frame per call (1152 or 576 samples per channel).

Hard rules:
- C11, fixed-width types, no VLAs, no heap, no recursion, no float or double inside the decoder
  (host tests may use double). Every loop bounded by a named constant. No magic numbers.
  No global mutable state. No ignored return values. No dead or commented-out code.
  TODO only as TODO(<task id>).
- Host build flags: -Wall -Wextra -Wconversion -Werror, also run with ASan+UBSan.
- Tests first, then code, then docs. Numerics need tests (analytic or golden). Never edit
  host/tests/golden/* and never loosen a test or gate to make it pass; if a gate cannot be met,
  stop and report the measured numbers.
- Never type a spec table (Huffman, band tables, synthesis window) from memory. Take it from
  ISO/IEC 11172-3 / 13818-3 text supplied to you or from the CC0 minimp3 source, through a
  generator script in tools/, and record the source and licence in docs/licenses.md.
  GPL/LGPL/RPSL code (mpg123, libmad, ffmpeg, LAME, Helix) must not be copied or ported.
- Every number you report comes from a command output pasted into the PR under "Evidence".
  Label results HOST-VERIFIED (you ran it) or UNVERIFIED. If you could not run something, say so.
- Spec facts you are unsure of: say so, check them against the golden vectors in
  host/tests/golden/ (m1_*, m2_*, m25_* .mp3 with reference .pcm), do not guess.
- One stage = one branch (task/MP3-Sx-name) = one PR. Do not touch main. Commit messages
  "MP3-Sx: <what>". Fill the PR template.
- Stop and write the question to docs/questions.md (do not guess) when: a spec fact or table
  source is missing, a gate cannot be met, two docs disagree, or a public header change is needed.

Reference for tests: host/tests/golden/*.mp3 and the same-named .pcm (ffmpeg decode, s16le
interleaved, exactly frames*samples-per-frame samples, no delay trimming). manifest.json lists
name, sample_rate, channels. Directory is passed as MP3DEC_GOLDEN_DIR.
```

---

## Stage S0 - repair the baseline

```
TASK MP3-S0: repair the hand-over snapshot and make it build and test green. No new DSP.
Branch task/MP3-S0-baseline. Input: mp3_decoder_v2.zip (Stage 2 decoder, outputs silence).
Add it to the repo at the paths inside the zip, EXCEPT: do not add its 0-byte files
(.gitignore, tools/gen_mp3_vectors.py, host/CMakeLists_snippet.txt, host/tests/golden/manifest.json,
mp3dec_huff_data.h, mp3dec_requant_table.h); the repo already has the real tools/gen_mp3_vectors.py
and manifest.json. Merge the host target from the zip's host/CMakeLists.txt into the repo's
host/CMakeLists.txt (do not replace that file).

Fix exactly this list (each with a test that fails before and passes after):
 1. host/tests/test_mp3dec.c does not compile against the sources (it calls
    mp3dec_decode_scalefactors with 5 args, mp3dec_region_bounds, mp3dec_set_huff_done_cb).
    Make the test match the code; remove tests for things that do not exist.
 2. mp3dec_huff_types.h and mp3dec_huff.c both define hcode_t: keep one definition (the header).
    Remove the duplicated declarations and duplicated MP3DEC_TESTING block in mp3dec_internal.h.
 3. pow2_quarter_Q30[1] must be 1276901417 (round(2^0.25 * 2^30)); re-derive all four with a
    script and assert them in a test.
 4. pow43: replace the per-coefficient binary-search cube root. Generate
    mp3dec_requant_table.h with tools/gen_requant_table.py (fix the generator if needed) and use
    the table; add a test that the worst relative error over 1..8206 is <= 1e-4 (the old code
    measured 1.5e-4 at is=4 while claiming 5e-5; state the new measured number).
 5. Scalefactor decode (mp3dec_decode_scalefactors) per ISO 11172-3 for MPEG-1:
    long blocks: 21 bands only (0..20; band 21 has no scalefactor); bands 0..10 use slen1,
    11..20 use slen2; scfsi groups are bands 0-5, 6-10, 11-15, 16-20 and apply to granule 1 only.
    short blocks (not mixed): 12 bands x 3 windows, loop band-outer, window-inner; bands 0..5
    use slen1, 6..11 use slen2. mixed: long bands 0..7 then short bands 3..11 x 3 windows.
    MPEG-2/2.5: use the standard nr_of_sfb partition tables selected by scalefac_compress
    (ISO 13818-3); if you do not have them in a verified source, stop and ask (do not keep the
    6/11/16 guess). Fix the misleading header comment (scalefactors precede Huffman data).
 6. Parser: require a valid following frame header (or end of input) before accepting a sync;
    accept reserved emphasis values; keep Xing/Info/VBRI skipping; fill encoder_delay and
    encoder_padding from a LAME/Xing tag if present, else 0.
 7. Replace non-UTF-8 bytes in comments with ASCII. Remove the dead region1_count assignment
    for window-switched granules in parse_side_info (decide regions in Huffman code in S3).
 8. Q-format: choose and document once, in mp3dec_internal.h only, one Q-format per buffer.
    Overlap history must be int32 (not int16 Q12). Synthesis V buffer must be sized for the
    algorithm used (state which). Add a static assert that sizeof(mp3dec_t) <= 20480.
 9. Remove the global counter from MP3DEC_TESTING builds (use a counter in a test-only struct).
Done when: python tools/check.py green, ctest green incl. ASan+UBSan, the component still
returns silence for golden files but parses every frame's side info with zero resync errors,
and the PR lists each of the 9 items with its test name and evidence.
```

---

## Stage S3 - Huffman decode

```
TASK MP3-S3: complete Huffman decoding. Branch task/MP3-S3-huffman. Depends on MP3-S0 merged.
Files: mp3dec_huff.c, mp3dec_huff_data.h (generated), tools/transcribe_huff.py,
tools/huff_src/ (the verified source text), host/tests/test_mp3dec_huff.c, docs/licenses.md.

1. Tables: ISO 11172-3 Table 3-B.7: big_values tables 1,2,3,5..13,15..31 (4 and 14 unused) and
   count1 tables A and B. Tables 16..23 share one code set and differ only in linbits
   (1,2,3,4,6,8,10,13); tables 24..31 share another with linbits 4,5,6,7,8,9,11,13.
   Generate the header from a text source with tools/transcribe_huff.py. Source must be the
   standard or the CC0 minimp3 tables, recorded in docs/licenses.md. If you have no verified
   source text, STOP and ask; do not write the codes from memory.
2. Table tests: every table is prefix-free; Kraft sum <= 1 (report any table < 1); x,y ranges
   match max_abs; encode every (x,y) entry then decode it back.
3. Decode per pair, per spec order: code -> (x,y); if x == 15 and linbits > 0 add linbits;
   then x sign if x != 0; then y the same way (y linbits, then y sign). Not both linbits first.
4. Regions are in SAMPLES (sfb boundaries are sample indexes); a pair index p covers samples
   2p and 2p+1; do not compare pair counts with sample boundaries. Long blocks:
   region0 ends at sfb[region0_count+1], region1 at sfb[region0_count+region1_count+2], region2
   to 2*big_values; clip to 2*big_values. Window-switched granules use two regions with
   table_select[0], [1]; verify the boundary (36 samples at MPEG-1) for MPEG-2/2.5 against the
   m2_* and m25_* golden files and say what you measured.
5. count1: after big_values, decode quadruples (v,w,x,y) until part2_3_length bits are used or
   576 coefficients are filled. Table A uses the variable-length code set; table B is 4 fixed
   bits, each output bit inverted. Then one sign bit per non-zero value, in order v,w,x,y.
   Remaining coefficients are zero; return rzero.
6. Speed: table-driven decode (e.g. first-level lookup on up to 8 bits, second-level for longer
   codes), not a linear scan. No allocation; tables in flash.
7. Wire it into the frame loop: scalefactors (part2) then Huffman (part3) per granule/channel
   from the bit reservoir; exact bit accounting: the decoder must end exactly at
   part2_3_length for every granule (excess bits are ancillary; over-consumption = corrupt).
Gate: all 10 golden streams: zero Huffman errors and exact bit accounting on every granule;
tests above green; fuzz (truncate at each offset, random bit flips) never crashes (ASan+UBSan).
Output is still silence in this stage.
```

---

## Stage S4 - spectrum to subband samples

```
TASK MP3-S4: requantise, stereo, reorder, alias reduction, IMDCT. Branch task/MP3-S4-spectrum.
Depends on MP3-S3 merged. Files: mp3dec_requant.c, new mp3dec_stereo.c, mp3dec_imdct.c,
mp3dec_tables.c (add IMDCT windows/alias coefficients via a generator script), tests.

Pipeline per granule (spec order): requantise -> stereo (MS/intensity) -> reorder (short) ->
alias reduction -> IMDCT + window + overlap-add -> frequency inversion.
1. Requantise: xr = sign(is) * |is|^(4/3) * 2^((global_gain-210)/4) * 2^-(scalefac_multiplier*(sf+pre))
   with multiplier 0.5 (scalefac_scale 0) or 1; short blocks also 2^(-2*subblock_gain[win]);
   pretab only for MPEG-1 long blocks with preflag. Process ALL bands including long sfb 21 and
   short sfb 12 with scalefactor 0 (the baseline zeroed them: a bug). Keep the Q-format from S0.
2. MS stereo (mode_extension bit for MS): L=(M+S)/sqrt2, R=(M-S)/sqrt2. Intensity stereo
   (MPEG-1: is_ratio = tan(is_pos*pi/12), L=xr*ratio/(1+ratio), R=xr/(1+ratio); is_pos==7 means
   not intensity-coded; bound = above the last non-zero line of the right channel). MPEG-2 LSF
   intensity uses a different scheme; if you lack a verified source for it, stop and ask.
   Use fixed-point tables generated by a script (no sqrt/tan at runtime).
3. Reorder short-block spectra from band/window order to subband order. Mixed blocks: the first
   two subbands (36 lines) are long, the rest short.
4. Alias reduction: 8 butterflies at each of the 31 subband boundaries with the 8 standard
   (ci) coefficients; skip entirely for pure short blocks, only the first boundary for mixed.
5. IMDCT: 36-point for block types 0,1,3 with the matching window, three overlapped 12-point
   for type 2; overlap-add with the stored half; then negate odd time samples of odd subbands.
Tests: each stage against a straightforward double-precision implementation of the same formula
inside the host test (random and structured inputs), with the max error printed and asserted;
hand-built synthetic granules for mixed blocks and intensity stereo (the LAME golden files do
not contain them). No real PCM yet; the output stays silence in this stage.
Gate: all stage tests green with printed max errors; ASan+UBSan green; fuzz inputs never crash.
```

---

## Stage S5 - polyphase synthesis and the accuracy gate

```
TASK MP3-S5: polyphase synthesis filterbank and real PCM. Branch task/MP3-S5-synthesis.
Depends on MP3-S4 merged AND the maintainer having approved the accuracy gate in
docs/engineering/08_mp3dec_plan.md section 2.3 (if not recorded as approved, stop and ask).
Files: mp3dec_synth.c, mp3dec_tables.c (512-entry window D[i] from a generator and a verified
source, never from memory; record source/licence), mp3dec.c (remove the silence path), tests.

1. Per channel, per 32 subband samples: matrixing (DCT-32, may use a fast factorisation) into
   the V buffer, then the windowed 512-tap sum producing 32 PCM samples; saturate to int16
   with rounding. V buffer size must match the algorithm chosen in S0.
2. 18 time slots x 32 = 576 samples per granule; 2 granules per MPEG-1 frame, 1 per MPEG-2/2.5.
   Interleave channels; mono stays mono (channels = 1).
3. Concealment: if a frame is corrupt or the reservoir is short, output a silent frame, set
   info->concealed, keep decoder state consistent (overlap and V buffers continue).
4. Tests: DCT-32 and the windowing against a double-precision direct implementation (printed
   max error); end-to-end: decode each of the 10 golden .mp3 files, compare with the .pcm.
   Gate (per file, from the plan, if approved): same sample count; max abs error <= 4 LSB;
   RMS error <= 1.0 LSB. Print one line per file: name, max err, RMS err.
   Chunking test: feed 1 byte at a time, 997 bytes at a time and the whole file; output must be
   identical. Fuzz: truncate at every offset, flip random bits: no crash, no hang, every call
   consumes input or outputs a frame.
5. If the gate is missed, do NOT change thresholds or the golden files. Report the per-file
   numbers and the per-stage errors from S4 and stop.
Done when: gate met with evidence, python tools/check.py and ctest (ASan+UBSan) green.
```

---

S6 (ADR, `docs/api.md`, licences, audio ring glue, target build, WCET bench) is mixed agent and human work and is written as a card by the maintainer after S5; a human runs and records the hardware timing (HW-VERIFIED).
