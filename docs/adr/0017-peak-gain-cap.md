# ADR 0017: Peak chain gain cap (bounds stacked EQ boosts)

- Status: Accepted (2026-12-04, maintainer; amended the same day, see "Amendment 2026-12-04" below)
- Date: 2026-11-24
- Task: T31 follow-up (Q7, correction plan H6 open point)
- Relates to: ADR 0014 (firmware protection contract), ADR 0016, Q2 (+12 dB per filter)

## Context
Q2 caps each `filter` entry at +12 dB boost. That does not bound a chain: three
+12 dB PEQ filters at one frequency give a static bound of +36.0 dB
(HOST-VERIFIED with `tools/protection_oracle.py`, Q7). The oracle reports the
static bound `bound_db` but does not compare it with any limit, so such a config
is not rejected. The danger is the peak gain of the whole chain at any
frequency, not the number of boosts: boosts at far-apart frequencies do not
stack.

## Decision
1. Define the chain peak gain as the maximum over the evaluation grid of the
   static magnitude response of the output chain (pre chain, mix weights,
   filters and gain blocks), in dB, relative to the input. This is the existing
   static `bound_db` plus gain blocks; the oracle already computes it.
2. A config is rejected with `E_PROTECT` when the peak gain of any output chain
   exceeds the cap.
3. The default cap is +18 dB (enough for room correction, which is typically
   +6 to +12 dB; blocks a mistake such as three stacked +12 dB boosts).
4. The cap is a protection setting. It is stored with the protection record
   (provisioned, CODEOWNERS path), not in the uploaded config. The web
   interface may supply an optional lower value in the config; a value above
   the record's cap is rejected. The web interface can never raise the cap
   (AGENTS S4). Raising the cap above +18 dB needs provisioning with maintainer
   sign-off.
5. Cuts are not limited by this ADR (Q2 keeps -24 dB per filter).

## Alternatives considered
- Limit the number of boost filters: rejected, it blocks safe configurations
  (boosts at different frequencies) and allows unsafe ones (one +12 dB boost
  plus a gain block of +12 dB).
- A fixed +12 dB or +24 dB cap: +12 dB blocks legitimate tunings, +24 dB is too
  permissive for the first release.
- A web-adjustable cap that can go up: rejected, it breaks AGENTS S4.

## Consequences (include measured data when changing a gate)
T32 implements the schema fields, Python oracle comparison, checker integration,
invalid fixtures, tests and shared vectors. The C protection evaluator remains
for a later task; the vectors are ready for it. The evaluation grid is 1/96
octave from 20 Hz to Nyquist, so a very narrow peak between grid points remains
the already-recorded residual risk.

## Amendment 2026-12-04 (maintainer)
Asked whether +18 dB is too much, the maintainer answered: "now i think even 24db is ok with a
warning message after all the setting is input by the speaker designer after simulation".

1. The largest allowed cap is +24 dB. It applies to the record's `peak_gain_cap_db` and to the
   config's `peak_gain_limit_db` (schema maximum 24; a larger value is `E_SCHEMA`, and the C and
   Python checks also reject it with `E_PROTECT`).
2. The default cap stays +18 dB. A designer raises it per output in the protection block, which
   changes only inside an admin window (AGENTS S4). The web page still cannot raise it.
3. A config whose static peak gain is above +18 dB on any output, but within that output's cap,
   is accepted with warning `W_PEAK_GAIN_HIGH`: in the `PUT /api/config` and `PUT /admin/config`
   responses, on both web pages and in the device log.
4. Without `peak_gain_limit_db`, each output is now held to its own cap. Before, an absent limit
   counted as +18 dB and was rejected against any record cap below 18, so a lower tweeter cap
   needed a global limit that also held every other output. A limit that is given must still not
   exceed any configured output's cap.
5. Unchanged: the evaluation grid, the conservative bound, `E_PROTECT` above the cap, and S6
   fixtures. Raising the default above +18 dB needs another maintainer decision.

Recommended use: tweeter caps around +6 dB, mids around +10 dB, and +24 dB only where a
designed boost such as a Linkwitz transform needs it (ADR 0036). The limiter thresholds still
protect each driver whatever the static gain is.

Evidence (HOST-VERIFIED): `test_dspprot_static` shows the 100 Hz -> 20 Hz transform peak of
21.94 dB rejected at the default cap and accepted under a 24 dB cap; two +12 dB boosts plus
+3 dB (26.9996 dB) are rejected even at 24 dB. `test_xocfg_validate` shows two stacked boosts
(20.9998 dB) accepted with the warning, three rejected, and a cap of 24.5 rejected.
