# Shared follow admission and smooth on-foot turns

Fresh evidence covers the camera follow getter/setter and world wrapper, the
script behind-player wrapper, manager request/update, heading difference,
follow-ped behind/update/turn/spring paths, and car/minigame update admissions.
The local ledger accounts for every direct call and constant of those thirteen
original routines. No complete generic camera manager or restoration is claimed.

The exported shared byte at original E02EF0 was read from the binary as01.
CameraFollowState keeps that shared default-enabled state. Its setter changes
only the byte's value; its getter reads it. It is shared across camera instances,
as in the original, and is not reset by resetting one native follow camera.

The existing sine primitive was also freshly traced: signed-word-to-float
conversion, multiply by float bits38C90FD8, sinf, then truncate the result to Q12.
The native float literal has those same bits and the helper retains the same
input width and truncation. No new lookup table is required.

## Request and admission

| Original routine / state | Native mapping and remaining boundary |
| --- | --- |
| World follow wrapper | The original forwards its bool to the shared base-camera setter. Native callers use CameraFollowState directly; there is no extra per-player result or camera factory. |
| Script behind wrapper | Player ID selects gPlayers entry and manager at player1080, then forwards the int request. Native safehouse uses the actual player's owned FollowPedCam. Only its known smooth request1 is exposed. |
| Manager behind request | Manager byte9 gates requests; enabled by the original constructor. It stores request+1 into byteA. Native requestSmoothBehind queues the supported request2. Disabled-manager, other request values and other camera types remain outside this API. |
| Manager update, request portion | If request exists and active camera is not a sequence camera, original clears its pending tween countEC. Request2 computes abs(short(cameraYaw-targetHeading)); belowE3A skips the behind call, otherwise virtual28 receives smooth=true, custom=false, heading0. Other requests dispatch nonsmooth. The consumed request is cleared. Native consumes its queued smooth request before follow update, uses the same threshold and snapshots target only when the call occurs. Generic tween state/other request modes are absent. |
| Heading difference | Original weak target120 resolves Entity.Heading and subtracts it from camera yawE8; the manager narrows to short before absolute value and the unsigned-short comparison. Native receives the real typed ped heading and performs the same short difference. |
| Follow-ped behind, smooth branch | A missing target emits a debug warning and returns. A valid target with smooth=true stores mode2 at149 and copies its XYZ into128/12C/130, then returns. Native's owned player argument supplies that target; accepted requests store mode2 and copy the actual update target. No position, velocity or heading is snapped by this branch. |
| Follow-ped behind, nonsmooth branch | Original sets pitchD6D8; computes camera offset using fastsin16D8 and either custom heading or target facing; adds height144+2000; constructs temporary yoke2; calls forced-rate ProcessFacingWander and base Update; queries default visibility and may normalize/back off. This branch, its custom heading and its temporary yoke are not implemented by the smooth API. |

Manager Update also owns widescreen amount0D/10, cinematic/cycling states8/15/16,
camera target association and active camera dispatch. The existing native
widescreen object is unchanged. Generic cycling, associated-player lookup and
manager virtual camera lifecycle are absent; the new request path supplies none
of their results. Original request dispatch slots10/28 are IsSequenceCamera and
SetCameraBehindTarget; final slot40 is the active camera Update.

## Follow-ped update and turning

The supported ordinary path now stops when shared following is false and mode149
is zero. The original can still advance base-camera tweenEC in that case; native
has no pending generic tween. With mode2 set, update remains admitted despite
the shared false flag. Target XYZ is copied each frame only while shared follow
is true. A false flag therefore preserves the smooth turn's captured target.

Original player class36/follow-enable byte1195, target weak handle120 and virtual
yoke/aim data have no complete native equivalents. The existing typed player
interface is used; those generic admission/aim modes remain explicit boundaries.
FOV20 approaches1555 at rate80 and rollE6 approaches0 at400 in the original;
native fixed-FOV/roll rendering does not implement those relaxation branches.

The original pitch path uses default-visibility virtual58, target128..130,
positionB8..C0, flattened forwardAC..B0, normalized two-dimensional vectors,
line-collision flags80000200 and the overhead66000 probe. Pitch target is D6D8
or C000; spring140 uses gain18F and damping7CE. The native existing visibility
and pitch backend is unchanged; original normalized-vector visibility is not
newly claimed. Position collision uses the existing sphere backend, four
iterations and expanded normal10280. HandleStuckCam is gated by shared following;
base view counting and shake still run during an admitted smooth update.

Before target copying, a player behind turn cancels when its captured XYZ differs
from the actual player's XYZ and player cutscene byte118A is false. Cutscenes
retain that turn while the player moves. Native inCutscene is supplied by Game
and the XYZ comparison occurs at that same stage. Yoke C6 can raise the original
mode afterward; that override is absent from the native interface.

| Turn/spring state | Exact supported operations |
| --- | --- |
| Ordinary turn admission | Signed velocity components are squared and accumulated modulo64; after logical shift12 the original compares the low signed word against40. Native now retains that width/sign instead of comparing an unbounded sum. Mode2 bypasses the stationary-speed rejection. |
| Desired yaw | The supported non-aim branch uses target Heading minus camera yaw, narrowed to signed short. Original custom-angle, aim flags71/B0, yoke heading22 and ped FireDirection branches remain absent. |
| Ordinary opposite heading | Absolute yaw difference above7C72 sets divisor and maximum step to1. Existing ordinary logic is retained. |
| Mode2 | Base divisor10, maximumAAA, spring gain666. If abs difference logically shifted3 is at leastE39, double the maximum and arithmetic-shift the divisor2. Compare absolute difference to signed-short divisor; if larger divide signed difference, guarding zero divisor through the low-short FFFE test. Clamp to signed-short positive/negative maximum. If actual step magnitude is at most27, clear mode149 before adding the step to yaw. |
| Player rate | ProcessFacingWander divides maximum step by3 when local player is absent or cutscene byte118A is false. For the positive supported rates native integer division matches the original5556 reciprocal sequence. Game supplies its actual cutscene state. |
| Ordinary spring | Gain333, existing24-unit projection term from absolute cosine and damping38D. Smooth mode uses the same operation order with gain666. Original X/Y deltas plus facing offsets wrap to words before signed multiplication; vertical target+height, subtraction and2000 addition wrap in order. New native add32/sub32 preserve those widths, including velocity/position additions. |
| Other mode | Original mode1 uses direction byte148, arc5556/AAAA and threshold5557. It remains absent; no mode1 result is produced. |

The original supported turn reads/writes yawE8 and mode149. ProcessFacingWander
reads captured target128..130, height144, pitchE4, positionB8..C0 and spring
velocity134..13C, computes sine/cosine through the existing native helper, and
writes the three velocity/position words. Generic fields and existing backend
operations not changed by this correction are recorded in the ledger.

## Other supported camera families

Car update originally proceeds when shared follow is true, yoke C6 is2, or its
temporary override13F is nonzero. Otherwise only pending base tweenEC can keep
it updating. Native ordinary car follow now pauses on the shared flag; virtual
yoke, temporary modes, generic tweens, FOV/roll relaxation and original
seat/player/mission metadata remain absent. Existing spring, reverse mode134,
reverse count13E, geometry and phone-profile height are unchanged. The original
also handles seat flags8E0, player140/141, script handle2DC0, temporary yaw13C,
mission-dependent height and target collision predicates; those full branches
are not supplied by the follow flag.

Minigame update lazily captures its outgoing right vector/eye once at12D, checks
target120, and admits movement when shared follow or yoke C6 is nonzero; otherwise
only a pending base tween continues. Native start already captures the outgoing
view. Its ordinary update now pauses on shared false without changing frame128,
movement12C, XYZB8..C0, FOV20 or obstruction state. Existing frame/25 sine slide
between13C..144 and148..150 is unchanged. Generic yoke/tween/base-camera state is
outside the native minigame adapter.

The live safehouse caller disables following and queues the smooth request in
ordinary Save, then reenables following at its walk-out delay stage. Full camera
RestoreCamera/RestoreCam remains missing: original type selection, relative
heading, outgoing FOV preservation, cycle-camera ownership and virtual lifetime
cannot be supplied by a flag. The existing partial walk-out documents those
remaining dependencies; no substitute restore result is introduced here.
