# Force-ground flag audit

Read fresh: cPed ForcePedOnGround, Ped wrapper, cPed constructor/Reset,
cPed Integrate, Entity AsPed/IsCollidable, cPed IsCollidable, attachment removal,
safehouse PutPlayerAtSafehouseDoor and SaveFinished. The local assembly search
examined word/halfword/byte accesses covering +338..33B and bit29/byte-bit5 tests.
The one matching cPed bit consumer is Integrate's branch at original 879904.
Other matches at these offsets belong to unrelated objects or adjacent flag bits.

## Flag and native ownership

ForcePedOnGround reads flags at +338, clears mask 20000000, and ORs it back if
the argument's low bit is set. It performs no position/velocity/standing change.
The wrapper AsPed reads Entity+8 and calls that setter. Native Player is already
the typed ped, so its setter writes a bool. Construction sets the flag through
the original 20100000/20100001 stores; Reset preserves it through all its masks.
The native member defaults true and is not changed by damage-state resets.

## Consumer mapped to native Player integration

Integrate first rejects an occupied vehicle handle +2D0, then its >100-unit
height-recovery path queries ground, moves the ped and clears velocity. Those
branches remain unported in the legacy native movement backend. The existing
speed/clearance selection computes GetSpeed then low word of speed*17>>9;
velocity.z +C0 or attachment byte+6C selects a full path, otherwise distance
from +2F8..300 and clearance+320 decides whether simple movement is sufficient.
The fast-clearance branch has no force-ground query, even if the flag is true.

The full path calculates swimming-ahead coordinates, dispatches IsCollidable
and checks collide-against mask F00. A collidable ped uses ConstrainByCollision;
its force-ground flag is not consulted. A noncollidable ped uses simple movement
(the native collisionProof branch). That branch now checks !attached (+6C==0)
and force-ground (+33B bit5), copies the moved XY and wraps moved Z+2800 to a
word before querying ground with four false options. Signed returned ground Z
must be >=FFFF8801 (-30719); loaded-sector sea/no-surface FFFF8800 is rejected. Success changes
only position Z through SetPosition. The flag is not cleared. Existing ordinary
ground classification follows the resulting moved position.

The native ground-query adapter uses the existing Collision::ground backend;
no new model geometry or ground height is substituted. Attachment removal clears
original byte+6C, and native Game skips advance while player.attached is true.
The consumer also explicitly checks the existing attachment bool.

Missing cells are distinct from loaded-sector sea. Original GetGround first
copies the input XYZ to its result. Missing loaded-sector/pointer/data takes
735E60; because its fourth bool is false here, it immediately returns at736148
without replacing the input Z. The native backend has that same missing-cell
return. Therefore this consumer accepts probe Z in an absent cell, raising the
ped by 2800. An added validity gate or invented sea height would change the
original branch; neither is introduced.

## Remainder inventory and existing boundaries

Normal constrained movement still uses its walkable/hit booleans. Original
descending contact with less than 28 movement changes walkability; the native
legacy movement uses its existing check. GetGround at moved Z+28 updates normal
+324..328. Walkable nonwater ground enables standing bit9, clears airborne+348
bit6 and dispatches SetInWater(false). Otherwise signed height difference sets
airborne when >4000 and branches at 999; water type2 and original downward
velocity <=-10000 emit explosion9/scale1000 and clear vertical velocity.
These are existing native ground/swim paths; this change does not claim their
entire arithmetic/event dispatch implementation is newly ported.

The water exit loop tries ahead and current positions, probes +1800, requires
absolute height difference <=17FF, normal Z>=FD9 and nonwater type, sets velocity
towards target height+28 and tests a B33-scaled-radius sphere against maskF00.
Success clears vertical velocity, enables standing and moves the ped; failure
tries the next point. Native climbOut/sphereBlocked remain the existing backend.

The common original tail zeroes vertical velocity when !IsCollidable. Player
class36 then has a first-air-frame grace (+36E) using 1ED0 or 1EA8, and a stuck
counter (+36D) with abs vertical <=FFF and ten-frame standing. The existing
native implementation remains in place after the force-ground branch.

Not ported as full methods: constructor/Reset, generic configurable collide mask,
vehicle handles, altitude recovery, arbitrary virtual position/water/standing
dispatch and original collision-record wrapper lifetimes. The ledger identifies
these original calls without claiming the whole Integrate method is complete.

## Required safehouse integration

PutPlayerAtSafehouseDoor tests unsigned(index-7)<=1. For indexes7/8 it sets the
offset result Z to zero and calls forcePedOnGround(false) before final placement.
Other indexes query ground from offset XY with Z=4000. This is distinct from
Player::placeOnGround's legacy +100 probe and immediate velocity/standing changes.
SaveFinished calls forcePedOnGround(true) only for index8, before clearing print
texts and starting its secondary fade. Index7 is not reset by that routine.
The legacy completion now performs this selective flag setter instead of its
previous unconditional immediate placeOnGround call. Its HUD clear and the
original secondary-fade callback timer remain explicit missing dependencies.
Forced-entry positioning now consumes the extracted CTWSH003 vector and clears
the flag for indexes7/8. The generic placement/task ownership still remains
partial; see safehouse-placement-port.md for that separate inventory.

Synthetic land tests compare
collision-proof movement from Z=1000 with flag true (snaps Z=0) and false
(retains Z=1000), and check setter-only no movement, attachment suppression,
default-enabled state, rejection of the loaded-sector sea sentinel and the
original absent-cell probe-Z result. Native
player updates then prove the stored flag changes the movement consumers.
