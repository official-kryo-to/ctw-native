# Forced safehouse placement fragment

Fresh evidence: the safehouse door-placement routine, entity world offset,
world ground-height wrapper, typed/generic ped position and heading wrappers,
entity/ped heading implementations, task hub and task-thread removal routines,
and player/ped virtual tables. The native implementation corrects a reachable
fragment of the existing forced-save path; it does not claim a complete original
placement wrapper, ClearAllOrders or safehouse door-placement method.

The new table format CTWSH003 extends CTWSH002 by eight bytes: the raw signed XY
vector from binary47DE20, appended at offset2040. Its implicit Z is zero as set
by the original call site. Both extractors must emit those same bytes. The
loader retains CTWSH002 support for the previously supported marker/sale paths,
but forced entry without the new vector stops at its placement boundary before
changing the marker, callbacks, cutscene or player position. Loading an older
table after a new one also clears offset availability; stale extracted values
cannot silently supply a missing new-format dependency.

| Original operation | Mapping and remaining boundary |
| --- | --- |
| Read Info pointerE8, XYZ0/4/8; SetPosition(clear=true) | Native copies the selected marker and invokes the real DeadStop effect. Generic world safety/entity clearing, occupied-ped vehicle routing and sector/resource/camera hooks remain absent. |
| Read Info.heading+C; typed Ped.SetHeading | Native retains degrees timesB6, narrowing to short. Its upright heading now calls fastsin(shortAngle) and fastsin(angle+4000) without narrowing the second argument. The live forward vector is consumed by both movement and placement. |
| Read raw binary47DE20 XY, set localZ0; GetOffsetInWorldCoords | Native derives upright right=(forwardY,-forwardX,0), retains forward, and uses the extracted vector. Each signed32-by-signed16 product shifts logically by12 independently; low words are added to the marker modulo32. It does not sum products before shifting or multiply an unquantized float sine by the offset. |
| Handler index290: unsigned(index-7)<=1 | Index7/8 force finalZ0 and disable the force-ground flag. Other indices query from transformed XY with absoluteZ4000. |
| World.GetGroundZForCoord | Existing collision adapter receives the absolute four-unit probe. All original bool options are false. The returned ground Z is consumed without inventing a validity predicate. Original missing-sector return retains that input probe height; loaded sea can return its negative sentinel. Neither branch calls the legacy +100-unit placeOnGround probe. |
| ClearAllOrders | Native retains its existing script-walk interruption, but the actual task-hub/thread ownership and default-order dispatch are absent. No success return is fabricated, and those dependencies remain explicit in source. |
| Final SetPosition(clear=true) | Native stores the resulting XYZ and clears all velocity words via DeadStop. It does not mark standing or change water state as the removed grounding helper did. Full generic placement hooks remain outside this fragment. |

The old native force path used unquantized sine/cosine products, ignored the
index7/8 branch and called a hundred-unit ground probe. Its supported replacement
uses the extracted vector, original arithmetic and original force-ground flag.
The subsequent legacy save/door continuation can position the player again;
the retained flag difference is consumed by actual collision-proof movement.
The intermediate XYZ transformation is independently tested without invoking
that child continuation. The full original vehicle relocation and PDA phase
remain separate dependencies.

Heading details: fastsin converts the full signed integer argument to float,
multiplies by the observed float with bits38C90FD8, calls sinf and truncates its
Q12 result. Existing native literal9.587378e-05 has exactly those float bits.
The original entity heading marks its matrix dirty at7A. Upright forwardZ0
stores sine/cosine at42/44 and zero at46, and corresponding right at3C/3E/40.
The native Player has live forward storage and derives upright right when
needed. Tilted forward instead preserves its vertical component, computes the
horizontal length, dispatches SetForward and orthonormalizes the matrix; those
matrix operations remain absent. Ped heading additionally copies forward to
32A..32E, a cache the native Player does not have. No full heading wrapper is
newly claimed by this correction.

Order-deletion inventory: ClearAllOrders unwraps a ped, tests byte77 bit2 and
returns that bit. A false bit performs no deletion. True dispatches task hub
slot140, removes all tasks, then dispatches ApplyDefaultOrders(false,false) at
slot2D0. The player table selects the player implementation; ordinary peds use
the ped implementation. Hub removal while updating36 sets deferred flag37 and
returns. Otherwise it deletes active and pending lists for threads0/10/20,
then clears word30. Each deletion loop pops the node's next10 link, sets byteB,
dispatches virtual18 cleanup, clears its next pointer, then invokes virtual8
deleting destruction. Native script-walk state cannot represent those effects.
The player default-order path can allocate on-foot or vehicle/hotwire tasks,
query existing task classes and vehicle state, and modify the glove box; the
ordinary ped path additionally depends on collective/wander/drive-by tasks.
Those entire protocols remain excluded rather than replaced with constant
success or a fictional empty task hub.

Position-wrapper inventory: a typed occupied ped routes to its vehicle's
virtual50 setter and returns true. An on-foot ped invokes generic placement
with the caller's clear flag and orientation resetfalse. Generic placement
uses entity radius68 and calls world safety with the actual clearing options;
the ignored boolean still has entity-deletion side effects. It then dispatches
position slot50, optionally rebuilds forward/right/up through78/80/70, and
finally dispatches stop188. The player slot50 adds resource draining and camera
placement when its fade is fully black. Stop188 is the supported simple-mover
stop, while those generic ownership/position hooks remain missing. The optional
orientation branch does not run for this safehouse caller.

No assets, extracted table files, raw instruction listings or binaries belong
in this change. The local ledger accounts for every direct call and constant
in the traced routines, including the explicitly excluded dependencies.
