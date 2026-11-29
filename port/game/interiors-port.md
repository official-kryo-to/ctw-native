# Interior port evidence

Source: the supported ARM64 binary (build ID checked by GameBinary), local IDA listing, trace.py and callers.py.
No original instructions, asset bytes or generated tables are included here. This is the implementation audit.

| Original member | Fields, branches and calls mapped to the native port |
| --- | --- |
| Script swap Init, kind 0 | Entry stride 0x88; group/kind/state/target at +0/+4/+8/+C, door count +10, models +14, positions +1C, headings +34, travel +3C, locked +54. Group 0 has models 0x82/0x83, headings -90/0, locked; group 8 has model 0x3C, heading 180, z travel 0x5000. Both reset their world group to zero. Binary pairs are extracted in Python and Rust. Other entries retain the existing implementation. |
| Script swap Update | Stop invalidates previous callbacks; active handler (+9E8) waits 30 frames. Otherwise scan, then wait 10. Frame countdown in tick. |
| ScanForInteriors | Read player's position; signed count > 0; skip nonzero kind and nonpositive door count; 32-bit wrapping x offset 0x53FE8-1, unsigned compare below 0xA7FCF, strict signed y bounds (-0x53FE8,0x53FE8); scan additional doors until one matches. Copy door data and locked flag, reset handler callbacks, Init, then overwrite handler's inside state (+134) with entry target. Continue the outer scan. Native object copies replace Entity handle copy/destruction. |
| Interior constructor | ScriptProcess capacity 10; four Areas, two DynamicProp handles, two Markers. Native members hold the same independent area/prop validity and callback state. Native value construction replaces pool/weak-reference bookkeeping. |
| Interior destructors | Marker/Entity/Area handle destruction, ScriptProcess destruction, deleting destructor's operator delete. Native value/vector destruction replaces handle storage cleanup; explicit world deletion remains in Cleanup. |
| Init | Group +130; door information +138..+1A0; inside state +134=1; closed-position copies +1A8/+1B4. SetupDoors(true), DoSetup; XY leave-vicinity callback at first position, radius 0x78000. The scanner replaces inside state after this returns. |
| SetupDoors | Signed count loops; CreateDynamicProp(model, player 0), assign, SetPosition(false,false), SetRotation(0,0,heading<<12), SetTargetable(false), SetMass(0), Freeze(true). Native frozen props use the prop library's models/shapes and runtime collision owners. False deletes every prop and valid marker. Both paths write animation state zero. |
| DoSetup | Store active=1, inside=0 (+E8/+E9); locked +EA returns. Each door's fixed matrix transforms the two binary offsets; rectangular areas have dimensions 0x5800/0x6333 in XY, 0x5800 high. Then reset callbacks. Rectangular area predicates ignore z, as their type-1 vtable targets do. |
| SetDefaultCallBacks | Stop; locked skips area and vehicle watches. Signed door loop requires both valid Areas. Register enter-vehicle -> DoorToggle. Inside: rear enter/full-outside -> DoorToggle, front enter -> SwapToggle. Outside: front full-inside/full-outside -> DoorToggle, rear enter -> SwapToggle. Register XY leave-vicinity at first current door position, radius 0x78000; AnimateDoors immediately. Watch construction records current containment, including the full-inside/outside vtable targets' fixed 0x2000 margins. |
| DoorToggle | Valid player vehicle and state zero bypass containment; otherwise OR front/rear Contains(player,0x1000) across all doors, AND on foot. Contained and state != 3 -> opening 2; not contained and state != 0 -> closing 1. Reset callbacks. |
| SwapToggle | Stop; vehicle bypasses swap. Inside -> group 0, ClearExtraColours, inside=false; outside -> saved inside state, SetExtraColours(1), inside=true. Group zero additionally sets group eleven to 0/1. Reset callbacks in all cases. |
| AnimateDoors | State 1: each valid door subtracts 0x800 on every nonzero travel axis; SetPosition(false,false); all three equal the closed copy -> state 0. State 2 adds 0x800, compares signed absolute displacement to each travel field, all at least travel -> state 3, and deletes valid markers throughout opening. State 0 restores markers. Only unsigned (state-1)<=1 schedules Wait(1). No clamping or direction-sign multiplication is introduced. |
| SetupDoorMarkers | Signed count loop. False deletes valid marker through Location vtable slot 0. True skips locked/invalid doors. Inside uses binary negative offset and GetHeading-180; outside positive offset and GetHeading. AddBlip(representation 5, range 1), assign, SetAngle, ChangeBlipStyle(palette 7, style 2, sprite scale 0x1000, false), SetChevronType(0). The chevron constructor's world radius remains 0x2000; sprite scale and world radius are separate fields. |
| Cleanup | Stop; only inside resets the group/extra colours, clears inside, and resets linked group eleven when group zero. Delete every door and valid marker; state zero; delete both valid Areas per door; clear active. |

Callbacks taken by address: AnimateDoors, Cleanup, DoorToggle, SwapToggle and script swap Update were checked with the listing's `_ptr` references. The rectangle Contains/full-in/full-out vtable targets and the vicinity callback's squared-distance comparison were traced. ScriptProcess Stop replaces its weak proxy, invalidating queued callbacks; native callback replacement likewise drops the remaining watches after one fires.

Fixed arithmetic: fastsin uses sinf with float 0x38C90FD8 and truncation to Q12. SetRotation multiplies whole degrees by 0xB6, truncates to short, and MakeRotationZ does not truncate its cosine argument's +0x4000. Entity offsets shift each 64-bit product separately before wrapping 32-bit additions. GetHeading uses clamped ATan2 (float multiplier 10430), then UBFX(heading,1,15), multiply 0x2D03, unsigned shift 20.

Not ported: mission-specific changes to the kind-0 locked flags (the corresponding mission scripts are absent). The default entries remain locked/unlocked as Init specifies. No unlocking trigger is invented.

Not ported: the original shared dynamic-prop pool's allocation accounting and its exhaustion path (the native engine has no shared script/world prop pool). The frozen doors use native owned objects; this does not claim a complete general DynamicProp factory.

Verification: synthetic regression coverage for table validation, unsigned/signed scan edges, ignored height, area margins, sliding/rising states, swap colours, linked group eleven and cleanup; full CMake build and CTest; Python unit tests; Python/Rust table parity on the supported binary; local headless closed/open/interior screenshots. Generated files stay ignored under port/build and the data directory.

The extra-colour dependency now saves both current/next weather indices, selects table 7 for both, and immediately
rebuilds interpolators. Clearing restores the shared saved pair and rebuilds interpolators. Original SetExtraColours
stores its whole-hour argument shifted 12; the native API already receives that Q12 hour. Lightning uses the same
saved pair instead of keeping a separate copy in Weather. A synthetic SwapToggle regression verifies the actual
ambient colour output switches to table 7 and returns to the prior outdoor weather blend. Not ported: the clear
operation's RenderLightShadows toggle (the native renderer has no corresponding switch); its original enable test
uses the wrapped clock subtraction by 0x14000 and unsigned comparison against -0xD000.

Running interpolators now retain the original second float (the per-frame slope), rather than rebuilding rounded
fixed values each frame. Initialization retains its signed integer multiply/add/shift rounding, then stores the
float value and the signed delta divided by 2048. Each running frame adds its slope with one float addition; an
hour crossing rebuilds the values and slopes. Game and showcase clock callers use this progression. A synthetic
game-clock test checks the rendered sun direction at a fractional angle and both sides of an hourly boundary.
PDA clock/day sprites, email scheduling and the renderer's original shadow chains remain absent dependencies.
