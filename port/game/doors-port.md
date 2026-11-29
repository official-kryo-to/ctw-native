# Existing script-door fidelity audit

This audit uses the original ARM64 routines read with `scripts/re/trace.py`, including the called angle, offset,
area, vicinity and event-manager helpers. It corrects the existing native door code used by the restaurant
sequence and safehouse save path. It does not claim the surrounding player-order, dynamic-prop or camera
systems are complete.

## Corrections

* Both opening-fraction branches join before a left shift by one. Previously only the closing branch doubled
  its result, making the opening take twice as much animation progress. Full width begins at progress 75;
  it remains full through 25. The reciprocal multiplies, short truncation and signed upper clamp are preserved.
* The factory reads each dimension as a signed short, logically shifts its sign-extended word, and stores a
  short. Narrowing to an unsigned short before halving changes negative or wrapped dimensions.
* Horizontal heading setup evaluates `fastsin(angle)` and `fastsin(angle+0x4000)` independently. Replacing the
  second call with `cosf` changes fixed-point components; e.g. heading -69 gives forward (-3823,1468).
* Entity turning subtracts coordinates in 32 bits, calls ATan2 with 10430.0f, clamps to [-32768,32767], then
  negates. The previous 10430.378f multiplier and unchecked narrowing change headings and the branch cut.
* Entity offsets load every local component before writing, shift each product separately, and wrap their
  word additions. The native helper now supports aliased input/output and avoids signed-overflow UB.
* Both actions turn immediately when their initial circle contains the player. Entry's TBNZ jumps to DoTurn;
  leave's TBZ jumps to vicinity registration for an outside player, while containment falls through to DoTurn.
  The previous port and this audit had reversed the leave behavior by misidentifying that TBZ target.
* A vicinity event invalidates an old timed callback through Stop and can install a new wait. The new wait's
  first frame must not be consumed in the same tick. The native tick counts down the old wait, processes a
  due vicinity event first, and returns if it fired. Otherwise it processes the old due timer. Both possible
  vicinity targets, DoTurn and CloseDoor, call Stop. The original event manager processes callback lists before
  timers, and Timer.Wait schedules an absolute current-frame + max(frames,1) deadline.

## Routine inventory and mapping

| Original routine | Calls, branches, fields and constants; native mapping |
| --- | --- |
| WorldImpl door factory | Calls CreateDynamicProp(model 0xD4, player argument), checks null and virtual type==0x26; success reads signed-short width/height, LSR 1 then stores shorts +4F8/+4FA, hold byte +4FC, sets +4E8 bit9, writes +4F4=0x1F; optional Open(true); returns a DynamicProp handle. Failure constructs an invalid Entity/DynamicProp handle. Native DoorProp construction preserves dimension/hold/open fields. Not ported: shared pool exhaustion, virtual type validation, generic prop lifecycle flags and handle assignment (native shared storage and the supported door type replace this factory). |
| Dynamic door constructor | Calls dynamic-prop base(-1,0xFFFF,model0,player), installs virtual table; speed +4FD=1, progress +4F6=100, hold +4FC from byte, dimensions +4F8/+4FA from input shorts, auto-close +4FF from bool; copies player's initial position via SetPos; state +4FE=0; optional inline Open(true); constructs a non-additive effect renderable and weak prop pointer. Native initial fields and weak PropEffectRenderable correspond; requested position/heading are supplied by the script immediately. Not ported: base prop pool flags and initial player-position side effect before placement (native door objects are constructed at the script position). |
| Dynamic door Open / Close | Print diagnostic; only a reversal from the opposite moving state replaces progress with byte(100-progress); write opening state1 or closing state3; bool auto-close +4FF is the argument's low bit. Native open/close retain this behavior. Not ported: diagnostic Printf (native logging does not expose these door commands). |
| Dynamic door SetSpeed | Diagnostic Printf, then low-byte store to +4FD. Native setSpeed keeps low-byte truncation. Not ported: diagnostic Printf (same reason). |
| Dynamic door Process, animation | Progress +4F6==0xFF skips animation. Zero progress: auto-close selects state4, otherwise state0 and progress100. Nonzero: progress<=50 and state1 reads hold +4FC; nonzero hold sets state2, decrements the hold byte only when the result is nonzero, otherwise auto-close selects state3; zero hold and !auto-close selects state2. Other paths decrement progress by speed +4FD only when (state\|2)==3, saturating at0. Native process preserves these branches, including the original hold/state behavior. Not ported: virtual activation on +4F2==0, +77 mask5 removal, auto-close activation reset/+4EC==-2, SetTimeSlice(2), world-view update, virtual +1A8/+2B8, +4E8 bit9 and bits22..23/+38/+70 removal lifecycle (native script ownership keeps the door alive until callback completion). |
| Dynamic door ManagedRender, opening fraction | Return for progress0 or100; copy entity XY +50/+54 and forward shorts +42/+44/+46; progress>=51 uses unsigned reciprocal 0x51EB851F >>36 on ((progress<<12)-0x32000), subtract from0x1000; other branch uses 0x51EB852 >>32; shared LSL1, SXTH, signed min0x1000. Native openFraction now preserves every operation. The remainder normalizes the facing, reads signed dimensions, constructs fixed vertices and calls DrawTristrip(4) with global rectangle20 then DrawTristrip(3) at rectangle11's centre. The existing GL renderer is retained. Not ported in this audit: a full byte-level vertex/UV and GL submission audit (native rendering uses floats and the existing sprite API); this change claims the fraction correction, not a newly completed renderer. |
| Horizontal entity heading | SXTH heading, fastsin(angle), fastsin(angle+0x4000), short stores for forward(s,c,0) and right(c,-s,0), matrix-dirty flag +7A. Native DoorProp stores the same horizontal vectors. Not ported: tilted-heading branch, orthonormalization and physical quaternion/bounds updates (the script door has an upright matrix and no physical body). |
| Entity world offset | Loads three local words and all signed-short matrix components; SMULL, logical >>12 for each product, word additions with position; writes three words after inputs are loaded. Native offset uses the upright matrix (up=(0,0,0x1000)); all relevant products and wrap/truncation are preserved. No arbitrary tilted door matrix is exposed. |
| Entity TurnTo / ATan2 | Read target XY and entity XY; word-subtract position.x-target.x and target.y-position.y; ATan2 signed-int-to-float, atan2f, multiply float bits0x4622F800, FCVTZS, signed clamp32767/-32768; negate and virtual heading setter; return true. Native turnTo preserves the arithmetic before Player.setHeading. Not ported: arbitrary virtual entity dispatch (this handler only owns the native player). The existing player's heading/motion implementation remains a separate dependency. |
| Door handler DoMainStuff | Temporary Area constructed/released. Action0 entry uses binary offsets (0,0x2000,0) for near point, (0,-0x3000,0) for through point; action1 leave uses (0,-0x2000,0), (0,0x3000,0). Valid door -> world offset, otherwise zero through point. Leave placeInside -> set player at (0,-0x3000,0), TurnTo through; enter radius0x2000, leave radius0x1000. Valid player -> SetGoTo(near,0), SetWalking(true); leave additionally Set(collisionFlags1). Contains(player,scale0x1000) selects immediate DoTurn for either contained action; outside paths register WhenEntersVicinityOf(near,0x1000,DoTurn). Other actions do no work. Native branches agree for the supported two actions and valid owned player/door. Not ported: invalid/deleted player/door handles and arbitrary action values (the native API owns the player and creates a typed door); SetGoTo's AI order allocation/control flags (scriptWalk is the existing native movement dependency). |
| Door handler DoTurn | Stop; valid player -> SetIdle(0,false); Timer.Wait(1,FinishTurn), release temporary callback. Native drops waits/watches, stops scriptWalk, installs one-frame wait. Not ported: SetIdle's AI-order internals and invalid player handles (same movement/ownership boundary). |
| Door handler FinishTurn | Stop; valid player -> TurnTo(through +104/+108/+10C); Wait(1,OpenDoor), release callback. Native state and timing preserved; invalid-handle branch unavailable for the owned player. |
| Door handler OpenDoor | Stop; valid male player -> StartOpenDoorAnim; dynamic door Open(false); PlaySimpleSFX(0x27F,0x3C,0xD,false,bank0,0x3F); door speed2; Wait(5,FinishWalking), release callback. Native player is male, starts the door reaction, opens at speed2 and waits5. Not ported: arbitrary female/deleted peds and full sound API dispatch (native player and existing resident sound playback are dependencies). |
| Door handler FinishWalking | Valid player -> collisionFlags1; male -> SetStopAnim; SetGoTo(through,0xC00000), SetWalking(true), register vicinity radius0x1000->CloseDoor; always Wait(90,CloseDoor); release both callback handles. Native collision flag, target/walk and competing vicinity/timer preserved. Not ported: the full AI order flags/SetStopAnim internals and invalid/female ped branches (existing native player-order implementation). |
| Door handler CloseDoor | Stop; dynamic door Close(false), speed2; Wait(15,FinishClose); release temporary callback. Native state and wait preserved. |
| Door handler FinishClose / Finished | SFX(0x189,0x3C,0xD,false,bank0,0x3F), SetState(Finished). Finished: Stop; valid door Release; valid player, if male SetStopAnim, collisionFlags0 and Release; callback +128 weak proxy valid -> invoke +130 selector masked0x3FFFFFFF. Native drops callbacks, releases its door, clears collision flag and invokes/moves the completion function exactly once. Not ported: full SetStopAnim order internals and generic weak-proxy/virtual sound dispatch (native ownership and existing player/sound APIs); the native wrapper invokes Finished directly in this state transition. |

No extracted assets, binary code or generated tables are required for these fixes. Synthetic regression cases
exercise opening thresholds, dimension sign extension, matrix quantization, aliased/wrapping offsets, turning,
entry/leave branches, all wait boundaries, competing callbacks and release-before-completion behavior.

Validation also reads all four handler offset pairs directly from the supported binary and confirms the two
floating constants' exact bit patterns. A local headless run with an isolated synthetic owned-apartment save
captures the real walk-out sequence through restored control; the showcase captures the apartment scene.
The local audit scripts, synthetic save, logs and screenshots stay in the ignored build directory.
