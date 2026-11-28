# Stuck-camera roof escape coordinates

This correction changes the existing native obstruction recovery's roof-box
escape line and final camera height. It preserves the existing collision
backend and does not claim the entire generic base-camera update.

Fresh evidence covers the original HandleStuckCam, SetCameraAboveTarget,
FollowPedCam Update caller, base Update, and line-collision wrapper/backend.
FollowPedCam's virtual slot38 resolves from relocated binary vtable bytes to
HandleStuckCam at7268B8. The native caller is FollowPedCam.update after its
position sweep, gated by shared following, before obstruction.count and shake.

| Original operation | Native mapping or existing boundary |
| --- | --- |
| Shared follow byte zero; target weak120 null; unsigned blocked104 below6 | Following is gated at native caller; typed target and collision availability are required by existing recover; blockedFrames below6 returns. Generic weak ownership is absent from the typed camera interface. |
| Save cameraB8/BC/C0; target50/54/58; W23=targetZ+28, W22=cameraZ+28 | Initial vertical line uses targetXY at targetZ+40 and cameraZ+40. Changed additions preserve wrapping low32 words. |
| Query flags200; returned collision box pointer from global collision+10 | Existing Collision.staticLine(...,200,&hit) provides the actual box from the existing loaded static geometry backend. No collision algorithm changes. |
| Hit box: unsigned sqrt of wrapping XY difference squares; distance signed compare12000, flag1 of box1A | Existing close-distance/flag2 branch retained. Its 80002200 line runs from raised target to raised old camera; if blocked calls aboveTarget then returns. |
| Remaining box: replace both lineZ words with W23; copy targetXY, boxXY and halfXY atC/10; wrapping ABS(ABS(delta)-half) | Corrected line endpoint Z now equals raised targetZ, producing the original horizontal escape. Existing gap arithmetic and box-space policy are retained. |
| Compare gaps, X only if Xgap<Ygap; sign negative only for delta<0; offset=(gap+radius+28)*sign4096>>12 | Existing axis/sign/clearance logic retained. Radius is runtime global CameraRadius; initializer sub728D58 writes14CD. No original asset/table is needed. |
| Query80000200; blocked first side subtracts sign*2*(half+radius+28); query80000200 again; blocked returns | Existing side retry and masks retained. |
| Vertical clearance from escaped horizontal endpoint up12000+52000; query80000200; blocked returns | Existing100-unit probe is retained, with low32 wrapping Z addition. Its base now uses corrected raised targetZ. |
| Success copies escapedXY into cameraB8/BC and saved W22 into cameraC0 | Corrected final cameraZ is old cameraZ+40, independent of the horizontal escape height. |
| Initial200 miss: query2200; if hit inline above-target vertical checks | Existing aboveTarget helper retains the original two80000200 probes and cameraXY replacement. |
| Both miss: repeat200; hit returns; otherwise distance>12000 calls SetCameraAboveTarget | Existing repeated query, strict distance threshold and helper call retained. |
| SetCameraAboveTarget: target weak120 suppliesXY; first probe at cameraZ+1E000 down to cameraZ, then targetZ up1E000; any collision leaves camera unchanged; both clear copy targetXY and saved old cameraZ | Existing helper retained. Original boolean result reflects the first probe only; all reachable native callers discard it, so the native helper returns void. |
| Stack canaries, compiler epilogue | Host compiler owns stack protection and ABI. |

Dependency boundary: complete generic camera target/manager/tween ownership and
the full original collision engine are not introduced. Existing native loaded
box queries and typed follow camera already supply this live path. Ordinary
world coordinates are the supported geometric domain; this patch does not
expand the existing XY gap/distance implementation to arbitrary word extremes.

Synthetic fixture uses CollisionTestAccess.cameraTests' loaded cell2020, at
x=-2475*4096,y=-1475*4096. A roof box is centered at(x,y,6*4096), half extents
(4*4096,8*4096,2048), angle0 flags0. Target=(x,y,0), camera=(x-10*4096,y,28*4096)
and obstruction count6. Recovery must produce exactly
(x+4*4096+14CD+28,y,28*4096+28). The horizontal route passes below the roof and
the escaped vertical probe passes beyond its edge. The previous sloped route
hits the roof in both directions and leaves the camera behind it.

Also update the existing near-edge fixture's expected height to28*4096+28.
Retain the five-frame no-recovery, clear-view reset and blocked-overhead tests.
An extra box at escapedXY,z=15*4096 with halfXY=4096,halfZ=2048 must block the
sky probe and preserve the original camera position (no partial XYZ update).
