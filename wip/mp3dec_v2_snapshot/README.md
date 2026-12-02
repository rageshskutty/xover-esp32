# mp3dec v2 snapshot (UNVERIFIED, not part of any build)

Verbatim copy of `mp3_decoder_v2.zip` (Stage 2 of the MP3 decoder), preserved so work can continue from it. It lives under `wip/` on purpose: it is not discovered by ESP-IDF, not referenced by `host/CMakeLists.txt` and not run by CI.

Known state (details: `docs/review/2026-12-02-mp3dec-v2-review.md` on branch `docs/mp3dec-plan-and-review`):
- outputs silence; Huffman tables only 1 and 2, no count1, no IMDCT or synthesis
- `host/tests/test_mp3dec.c` does not compile against these sources
- empty files kept as received: `.gitignore`, `tools/gen_mp3_vectors.py`, `host/CMakeLists_snippet.txt`, `host/tests/golden/manifest.json`, `firmware/components/mp3dec/mp3dec_huff_data.h`, `mp3dec_requant_table.h` (the repo's real `tools/gen_mp3_vectors.py` and golden `manifest.json` must not be replaced by these)

Next step is task MP3-S0 (repair), which moves the repaired files into `firmware/components/mp3dec/`. See `docs/engineering/08_mp3dec_plan.md`.
