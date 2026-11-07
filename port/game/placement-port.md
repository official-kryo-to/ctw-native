# Scripted on-foot placement: stopping velocity

The supported simple-mover stop calls the base entity stop, which returns
immediately, then clears the three velocity words at B8, BC and C0. There are no
branches or other state writes. Native Player.deadStop implements that complete
operation. It preserves position, heading, standing/water flags, attachment and
animation state. A grounding query is a different operation.

The generic script Entity placement wrapper first calls world position safety
with its radius and caller's clearing flag, dispatches position through virtual
slot50, optionally rebuilds the three orientation axes, then dispatches stop
through virtual slot188. The ped vtable maps slot188 to the simple-mover stop.
The typed Ped wrapper routes occupied peds to their vehicle; otherwise it calls
that generic wrapper with its caller's clear flag and no orientation reset.
The native placement adapter remains partial: world safety/entity clearing,
vehicle routing and sector/position hooks are not implemented by copying XYZ.
No successful safety result is fabricated.

Two existing on-foot KEN_A01 callers now invoke the real stop instead of the
previous extra ground query:

| Original callback | Calls, constants, fields and supported correction |
| --- | --- |
| Intro bottom of stairs | Load XY from raw478958, force Z0; player SetPosition(clear=true); SetHeading(90); load goto XY from raw47A498, force Z0; SetGoTo(flags0); SetWalking(true). No branches except the stack guard. Native retains its existing coordinate inputs and walking continuation, stops all three velocity components after placement, restores the missing ninety-degree heading and performs no ground probe. |
| Mission faded initialization | VehicleType.Load(5) at self14E0; VehicleType.Load(15) at self14EC; EnableControls(false,true); load XY from raw479CB0, force Z0; SetPosition(clear=true); SetHeading(135); bind Setup, WhenResourcesLoaded, release callback. No gameplay branches. Native retains its existing position/heading/Setup path, stops all three velocity components and removes its ground probe. The vehicle-resource preloads, script control ownership and resource-completion barrier remain absent and are documented at the native call site. |

The existing float-coordinate expressions for these two placements and the
bottom-stairs destination were checked against raw binary reads: converting
their stored float values to Q12 produces exactly the original word values.
This correction adds no coordinates or extracted table. Original headings are
multiplied by B6 and narrowed to a short by the existing native heading path.

The removed native placeOnGround operation probed one hundred units above the
requested position, replaced Z with the result, cleared only vertical velocity
and marked the player standing. Neither original callback performs that query
or standing-state change. The correct placement-stop path clears X/Y velocity
as well, preventing old movement from carrying across these teleports.

The original callback references were checked: bottom-of-stairs is installed
as intro sequence callback1; faded initialization is the mission's faded-init
continuation. These native callers are already reachable through the first
mission. Neither entire callback nor generic placement is claimed complete.

Synthetic validation asserts the position effect of stopping an already moving
Player, including negative and nonzero velocity on all three axes, and preserves
water, standing, heading, attachment and collision flags. The next movement step
cannot carry the old velocity into the new position. No assets or original binary
output belong here.
