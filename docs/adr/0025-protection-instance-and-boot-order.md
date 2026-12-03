# ADR 0025: dedicated protection instance, boot order (amends ADR 0023 and card V1-13)

Status: Accepted (dispatcher decision during the V1-21 review).

## Context
V1-13 built the protection (`dspprot`) into the same arena as each chain and V1-21 installed
the hook of the boot arena once. After the first apply that arena is released and rebuilt
while core 1 still runs the hook on it: a use-after-release on a safety path. A swap also
reset limiter and thermal state through nothing but luck of layout.

## Decision
1. `xocfg_arenas_t` has two chain-only arenas and one dedicated protection instance
   (`prot_mem`). `xocfg_build` ignores the protection part; `xocfg_build_protect` builds it;
   `xocfg_install_protect(a, engine)` installs it. `XOCFG_ARENA_BYTES` 27536,
   `XOCFG_PROT_BYTES` 25584 (total 80656 bytes, below the 96 KiB rule).
2. The protection is built and installed only (a) at boot when the committed document
   validates, (b) by an apply from NO_CONFIG (the first document, which P1 forces to carry the
   committed protection), (c) after the admin window closes, always while the engine is MUTED.
   Chain swaps never touch it (AGENTS S4: protection changes only through the admin window).
3. Activation is never attempted without an installed protection (the engine refuses a chain
   whose slots are not covered, `E_PROTECT`).
4. Boot order (amends ADR 0023 / HLD 3.2): audio clocks and the DSP task first, then DAC init
   (the order verified by the TONE bring-up), then `adminwin_idf_start()`, then steps 6-7.
   The admin glue starts before the unmute because `adminwin_idf_mute_required()` is true
   until its first poll, so the unmute edge could not rise earlier. The window still opens only
   by a physical action or the serial command.

## Verification
`test_xocfg_build`: build protection, chain A, swap to B, release A, rebuild into A's slot;
protection pointer, memory and hook unchanged. Runtime behaviour UNVERIFIED.
