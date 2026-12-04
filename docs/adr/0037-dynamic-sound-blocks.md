# ADR 0037: dynamic sound blocks (sub extension, dynamic EQ, level compressor, adjustable crossover)
- Status: proposed
- Date: 2026-12-05
- Task: PLAN-V2-SOUND (cards V2-20 to V2-23)

## Context
The V2 cards cover listener EQ and volume-tracking loudness. They do not cover level-dependent
sub extension, content-dependent or level-dependent cuts, level evening for quiet listening, or a
listener-adjustable sub crossover. Protection (ADR 0014, ADR 0021) attenuates a whole output; it
is a safety stage, not a tonal one.

## Decision
1. New dynamic blocks are attenuation-only at run time (ADR 0012). Static boost or makeup is part
   of the designed response and is bounded by ADR 0017 and the volume cut.
2. Order: input dynamic EQ before volume; output blocks (sub extension, resonance bands) after the
   output filters and volume, before protection.
3. The firmware holds no driver data. Detector weighting and thresholds come from the designer.
4. Every block has a bypass that is sample-exact, and is off unless configured.
5. Protection, its record and its lock rules do not change.

This ADR fixes principles only. Schema fields, headers and algorithms need a further amendment in
each card's PR before code (C5).

## Alternatives considered
- Rely on the protection limiter for rumble against kick: it lowers the whole sub, kick included.
- Boosting dynamic EQ: rejected, headroom and the static checks would no longer bound the chain.
- Harmonic bass synthesis: deferred, the sub plays the fundamentals.

## Consequences (include measured data when changing a gate)
No gate changes. CPU, memory and audible behaviour are UNVERIFIED.

## Questions for the maintainer
See docs/questions.md Q39.
