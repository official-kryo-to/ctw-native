# Script garage and safehouse integration audit

Evidence is the supported ARM64 listing, traced locally by mangled symbol, with
raw constants extracted from `libGame.so`. The native class is `ScriptGarages`;
the original class is `GarageManager`, distinct from `cGarageManager`.

## Definitions and packed positions

Original manager record base `0x278`, stride `0x40`: physical garage pointer +0,
type +8, handler index +C, locked byte +10, marker +18, inside center +30.
Count is manager +B6C; handler count +E98, handler pool +B88 with stride 188.
`load` resets native definitions and reads all 27 Add descriptors in original
call order from `CTWGAR01` (see both extractors for the complete address list).
Add's signed capacity check `count>26`, physical nearest lookup, inside-area
Location/Position call, center copy, position insertion, type-3 lock/removal,
handler=-1 and count increment map to `add`. Native areas are owned values;
the original temporary Area reference/destructor has no separate native object.

The position list stores 12-byte `{i32 x,y; i16 z; u8 id,flag}` records. Manager
initialization gives it count 0, capacity 27 and radius `0x47FF4`. Native storage
has that capacity, total/active bytes and a halfword cursor. Add copies the first
inactive slot to the old total when the two differ, overwrites the active slot,
logically shifts Z by four before a short store, stores old total as ID, clears
flag, increments both counts and resets cursor. Remove scans the active prefix;
when flagged, the leave callback returns immediately for a negative handler,
then the flag is cleared. It decrements active, swaps the complete packed record
with the last active entry and resets cursor. Reinstate scans only the inactive
suffix, increments active, swaps with the old first inactive slot and resets
cursor. Position lookup scans all entries and returns the end index if absent.

Not ported: generic position-list grid staggering (`msNextGridOffset +=0x8000`),
allocator/deallocator, proximity scanning, radius use and enter/leave weak-proxy
registration (the native storage handlers do not exist). A flagged removal that
requires an active handler stops before mutation. No position scan is run with
fabricated enter/leave callbacks.

Not ported: the rest of original initialization: car-preserver +F98/+FA0 reset
and WhenEntersVehicle callback; +E9C reset; loaded/replay-guarded 21 save-car
records using raw `0x47FAB8`, vehicle ID 7F, palette 1A and GarageSaveInfo;
+B70/+B72/+B74/+B7C utility state and marker cleanup; Wait(1,CheckGarages),
GarageEntersArea/GarageLeavesArea registration. Vehicle resources, preserved
vehicle lifetime and storage/control handlers are missing. `load` consequently
initializes definitions only and does not claim full original initialization.

## Lookup and locks

Nearest lookup filters type unless type=4. Handler !=-1 entries require
includeActive and bypass the inactive lock filter; other entries require
unlocked or includeLocked. Every delta wraps to signed 32 bits. Signed squares
sum modulo 64 bits, logically shift 24, then narrow to unsigned 32 bits. Strict
unsigned less-than replaces the current limit and ID; ties retain the first.
Empty count returns -1. Safehouse lookup passes true,false,type 0,limit E10.

Safehouse lock lookup passes true,true,type 0,limit E10, then independently tests
the full squared sum as signed 64 bits against `0x23FFFFFF`. No match or a larger
distance explicitly does nothing. Unlock stores false and reinstates the
position, including when a handler is active. Locking a negative-handler record
stores true and removes its position. The all-safehouses operation iterates
exactly the first 21 records and changes type 0 only. Native preflight prevents
partial mutations when a required dependency is unavailable.

Not ported: active-handler locking calls LockGarage, then Cleanup, sets handler
-1, decrements count and sets its position flag 2. LockGarage stops its process,
clears +17D, plays close SFX, sets +17D, closes the physical garage, enables
exit-car, resumes OJs outside missions and releases a valid vehicle +130.
Cleanup stops, closes nonempty type 0/3 garages (stored ID !=7F, state !=2) or
opens other types (state !=0), gates one SFX through +17D, deletes valid marker
+150, releases vehicle +130, enables exit-car/resumes OJs outside missions,
resets VehicleType +170/+174 through resource Release/AddRef with FFFF sentinel,
clears +168/+17C/+17E, sets +E8=-1 and clears callbacks +F0/+100/+110. Native
vehicle/resource/control/OJ ownership does not provide those operations; locks
stop before that branch. The physical door renderer is never used as a fake
storage handler.

The mission garages (type 3) have their live handler in `script/missiongarage.*`,
which does the above for them. `GarageManager::SetGaragesFree` stores +E9C/+E9D;
GarageEntersArea copies them to the handler (+180/+181), so they count from the
next time the player comes near. Native: the respray flag, for the type 2 garages.
Not ported: +181, the free bombs (no bomb shop).

## Safehouse callers

Initialization applies each nonzero garage's final lock state in definition
order, with no live handlers. Original repeated Remove calls when some initial
statuses become 3 have no further effect on already-inactive records. Setup
locks a sale house and unlocks other statuses before making its prop or marker;
there is no apartment-index exception. Missing definitions or an active-handler
lock dependency stops before presentation.

Purchase preflights dependencies, then debits wrapped negative price and records
property spending unless free, unlocks a nonzero garage, stores status 2, writes
the save bit, repeats active-handler info's unlock and updates each status !=3
blip through its info routine. The native handler references its manager info,
so the original second status-2 write addresses the same object. The original
manager's active flag/index correspond to native nonidle active handler state.
LoadSaveInfo replays free purchases for owned entries before choosing current
safehouse; saved -1 writes current=0. Its nonzero owned current garage unlocks
before the existing partial save continuation.

Not ported: achievement 7's setter when not already unlocked and total ownership
becomes exactly 21. The save byte is script +7AE+7; the ownership count reads
bits 0..20 of script +34 (the original vector shifts count those same bits).
The setter first calls DisplayRewardMessage(achievement+49B,help 40,true,false),
writes its low bool bit and calls CheckFor100PercentComplete. Those reward and
completion systems are absent, so this purchase stops before charging. Loaded
saves retaining an already-unlocked byte can still replay purchases.

Not ported: sale PDA/mission-restarter/overlay handoff, active garage storage and
the remaining save/camera/entity-cleanup dependencies listed in
`safehouses-port.md`. Sale markers now work for garage-equipped houses without
claiming those missing interactions. Synthetic regression tests exercise
unsigned narrowing, strict limits/ties, active/locked filters, packed list order,
lock radius, dependency boundaries, house presentation, purchase and load replay.
