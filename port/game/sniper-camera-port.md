# Sniper lens and culling field of view

Fresh traces cover the original sniper constructor, Update, Set, base SetFov,
RecalculateMatrix and Set. This correction concerns the lens angle carried by
the existing ordinary native scope. It does not claim those entire routines.

The original constructor initializes sniper short3F8 to1555. Update changes
that short toward1555 orE39 in38E steps, then forwards it unchanged to base
SetFov. The base setter stores the same short at20, sets dirty byte22 and
computes sine8/cosineC. RecalculateMatrix divides cosine by sine for the
vertical projection scale. Consequently that stored angle is half the vertical
field of view. Native WorldCamera takes a full vertical angle and its renderer
uses tan(fovY*pi/360). The previous scope adapter multiplied by360/65536 and
halved the intended full lens. It now multiplies by720/65536, as the existing
minigame adapter does.

Native world culling separately builds CameraView from the selected eye/yaw/
pitch and a half-angle. Previously it selected the minigame half-angle but used
1555 for a scoped camera even after zooming. The scope half-angle now reaches
that actual culling state too. Selection follows the same camera precedence:
sequence, dead/arrested, minigame, vehicle, scope, ordinary follow. This change
does not introduce an alternative camera type or alter hotwire restoration.

| Original routine | Complete operation inventory and native mapping/boundary |
| --- | --- |
| Sniper constructor | Base constructor; model-instance constructor; current mission queried twice, flags3FA=(id3C8) and3FB=(id341); virtual20 SetFollowEntity; target XYZ intoB8/BC with absolute Z1E000; target forwardXY times4 adds to XY; pitchE4=C000; global scope model resource handle at asset246 compared to model140, Release/AddRef unlessFFFF; AddToRenderList; sniper3F8=1555. Exception path destroys model/base. Existing native enter owns position/yaw/half-angle and lazy scope model rendering. Mission-specific limits, generic model/render-list/resource ownership remain absent and are not introduced by the angle fix. |
| Sniper Update | Missing target warns/returns. Reset Z1E000. YokeB0 movement uses target Heading plus yoke22, fastsin/cos, signed pad speed66C, optional zoom flag670 scales movement by666. Mission3FB clamps to original rectangle; mission3FA conditionally rejects a quadrant move. Set yawE8 to target Heading. Compute wrapping XY square sum, SBFX low44 and clear low12; range is weapon18 field1C or4E000 for mission3FA. Outside range: unsigned sqrt/truncate excess, Normalise3 and subtract scaled XYZ excess. Zoom flag selects short3F8 towardE39 or1555 by38E with signed short/clamps. Pass that short unchanged to base SetFov, then base Update. Existing ordinary movement/range/zoom backend is retained; special mission predicates and complete base-camera state remain outside this correction. |
| Sniper Set | Scale is double(screenWidth)*raw double47B768 divided by unsigned screenHeight, converted to float then Q12; MakeScale; MakeRotationZ(yaw); translation cameraXY and Z-2000; MatrixMultiply; ModelInstance.SetMatrix; base Set. Existing native scope geometry adapter is retained. No scope geometry scale/resource is changed. |
| Base SetFov | Compare existing20 with input low16; unchanged returns. Otherwise signed-short input stored20, dirty22=1, fastsin(input) stored8 and fastsin(input+4000) storedC. Native scope stores its half-angle and CameraView recomputes the supported culling values; the typed renderer receives the corresponding full angle. Generic base-camera cache/lifetime is not newly implemented. |
| RecalculateMatrix | MakeRotationZ(E8), MakeRotationX(C000-E4), MatrixMultiply; copy resulting nine short matrix entries into94..B4. If dirty22, clear it; use sine8/cosineC, aspect10, near/far14/18 and scale1C to build projection24..60, inverse-cosine and vertical/horizontal frustum shortsC4..CA. Compute inverse-view rows64..90 from the rotation and XYZB8..C0 using signed products and wrapping stores. Existing CameraView.set owns the corresponding native view/culling math; this patch changes its actual scope half-angle input. Full original projection-cache/renderer state remains outside this adapter. |
| Base Set | Mark active camera; convert Q12 projection24..60 and inverse-view64..90 to float; compute clip/frustum plane shortsCC..E2; SetProjectionMatrix, MatrixMode(modelview), SetViewMatrix. Existing native renderer owns its matrices. This correction supplies the correct full vertical angle to that existing backend, without claiming the entire original base Set. |

The selected scope path uses pitchC000 and its actual yaw/position. Original
mission IDs, model handles, weapon lookup, range arithmetic, zoom stepping,
shake, near/far values and matrix ownership are unchanged by this correction.
The existing sine helper was previously traced to signed-to-float conversion,
float bits38C90FD8, sinf and Q12 truncation; it is not replaced here.

Synthetic regression should inspect actual WorldCamera.fovY at1555 andE39,
then scope CameraView.canSee on a point14 units along view-up under an eye30
units up: inside the unzoomed cone and outside the zoomed cone. Culling must
retain a higher-priority vehicle/minigame/sequence/death view when those are
active. No game data is required for those assertions.

Headless check: ordinary game with --weapon18, --pos380 23, frames60, then the
same run with --ui10:key=29,0 to press the actual Z zoom key. Save and inspect
both screenshots. Assets and QA artifacts stay local.
