# Completion accounting

The original completion sum reads the script section and the live stats section
of the same save block. Native stats live in Game.stats until SaveCurrent copies
them into the save block. The gameplay setters therefore take that live StatsData
explicitly. Reading the last saved stats snapshot would use stale lions and time.

The complete input inventory is:

| Original file field | Contribution |
| --- | --- |
| Mission statuses at 478, indices 25..62 hexadecimal, inclusive | 10 per two-bit value 3 |
| Package words 4B0..4BC, bits 0..99 | 1 per set bit |
| Jump word 4C0, bits 0..29 | 2 per set bit |
| Ambient words from 4C4, pairs 0..84 | 4 per nonzero pair |
| Achievement bytes C26..C2D | 10 per nonzero byte |
| Encounter bytes C1D..C24 | Unsigned byte times 10, except sentinel 80 hexadecimal |
| Counter bytes C5E..CAD | Unsigned byte sum |
| Safehouse word 4AC, bits 0..20 | 3 per set bit |
| Live stats halfword 6C, original file 244 | Unsigned lion count |

Scalar loops cover every original SIMD lane and unfolded safehouse branch. The
raw-read vector at 467650 contains induction indices 0,1,2,3; it is compiler loop
machinery, not an extracted gameplay table. Original widening byte reductions
cannot overflow: the maximum combined raw score is 107598.

Conversion preserves the unsigned score shifted left 44, signed high multiply
by 0165E032538713BF hexadecimal, arithmetic shift 15, logical sign correction,
logical shift 20, unsigned multiply by 64000 hexadecimal, logical shift 12 and
low 32-bit result. These successive truncations matter. Raw score 1465 yields
exactly 100 shifted left 12; 1466 yields more than 100.

The checker calls that sum. Only equality with 64000 hexadecimal and an existing
zero stats word 8 copy live totalPlayingTime at word 4 into word 8. A nonzero
timestamp stays unchanged. Zero playing time copies zero without a sentinel.
The stack-protection failure path is compiler machinery.

The ownership setter obtains the script section, selects word index shifted
right 5 at script 34, replaces the selected bit with the argument low bit and
tail-calls the checker. The mission setter selects word index shifted right 4,
replaces the selected two-bit pair with argument AND 3 and tail-calls the same
checker. Native storage supplies the section directly. The real callers are
Safehouses.purchase and KEN_A01's mission-pass callback. Two-argument mutators
remain explicit raw-data adapters for constructing synthetic saves.

Not ported: the remaining gameplay completion setters (their dealer, package,
jump, ambient, encounter and achievement gameplay owners are absent). No inert
setter shells are added. The original lion increment has no checker call, and
SaveCurrent is not a checker caller, so neither gets an invented hook.

Not ported: the final-house achievement reward and following achievement store
(ContextHelp lacks the pending-reward queue and retry protocol required before
that store). Purchase retains its preflight boundary. Its regression starts with
that achievement already unlocked, exercises the real ownership setter, keeps
the snapshot deliberately stale, and verifies the completion timestamp in the
subsequently written save slot.
