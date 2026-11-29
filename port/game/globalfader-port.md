# Shared global fader: exact supported state flow

The native shared fader is implemented in globalfader.h/.cpp and is owned by
Game. Its two existing KEN_A01 callers bind external callbacks to their mission.

Fresh traces cover cGlobalFader constructor/Init/SetWhenFadedIn, FadeOutAndFadeIn
constructor/destructor and every state, Camera FadeToBlack/FadeIn with callbacks,
GetScreenBrightNess, both real KEN_A01 Begin callers, the actual derived vtable,
and SetDefaultCallbacks. The derived default-callback target is the base RET.

## Owner and state inventory

The original wrapper contains one pointer initialized to null. Its first Init
calloc-allocates one0x120-byte FadeOutAndFadeIn object and constructs it; later
Init calls reuse it. Both KEN_A01 callers use the actual shared gFader global,
not a member belonging to either mission helper. The native Game therefore owns
one GlobalFader. A lazy unique_ptr owns its typed state, and a separate
ScriptProcess owns its timers and callback generation. This lifetime does not
inherit the mission's wait queue.

Three callback slots start null: E8/F0=when-faded-in, F8/100=setup,
108/110=finished. Constructor delegates script-process construction with a
ten-member callback table, initializes these weak handles and has unwind paths
releasing partial construction. Init overwrites setup/finished, low-bit bool118
and bool119, and signed frame count11C; it does not clear E8/F0. Its final
SetState(Start) invalidates the previous fader timer generation before starting
the new state. SetWhenFadedIn replaces only E8/F0, and requires prior Init.

The original callback virtual+10 target is script OnEvent, which resolves the
low30 member ID and dispatches the actual target. Native external closures
must already be bound with the caller's Mission.callback (or corresponding
actual script callback owner). Invalid external callbacks skip dispatch but do
not cancel independent fader state transitions. Internal callback dispatch uses
the fader ScriptProcess generation and is invalidated by each state change.

| State or operation | Calls, branches and side effects |
| --- | --- |
| Start | GetCamera(player0), brightness=wrapping32(16-(primary level>>12)). Nonzero -> Camera.FadeToBlack(15,DoneFadeOut,true,true), which fades primary114C and secondary1168 to black and schedules its callback16 frames later. Zero -> SetState(Wait) synchronously. It does not inspect or correct secondary brightness in this branch. |
| DoneFadeOut | SetState(Wait), with the ordinary Stop/default-callback transition. |
| Wait | HUD.DeleteQueue, then HUD.ClearAllPrintTexts, then invoke valid setup callback. Read signed frame count11C after that external dispatch; schedule Timer.Wait(count,DoneWaiting). This preserves the original reentrant Init behavior: a callback may replace fields/generation, and the outer routine continues using the then-current fields. |
| DoneWaiting | SetState(FadeBackIn). |
| FadeBackIn | Invoke valid finished callback. Read bool119 after that dispatch. True -> Wait(15,Waited); false -> SetState(WaitedFadeBackIn) immediately. |
| Waited | SetState(WaitedFadeBackIn). |
| WaitedFadeBackIn | Read primary brightness. Unsigned value>15 -> SetState(Finished) immediately. Otherwise Camera.FadeIn(15,DoneFadeingIn,bool118,true): primary always fades in, secondary only when bool118 is set; callback waits16 frames independently of numeric fade completion. |
| DoneFadeingIn | SetState(Finished). |
| Finished | Invoke valid E8/F0 when-faded-in callback. It remains stored and is not consumed or reset; a later Init retains it. |
| Destruction | Release finished, setup and when-faded-in weak handles, then script-process destruction invalidates its timer proxy. Native owned state/process/function objects provide those typed lifetimes. Game lifetime ends this state; deleting or stopping an external mission target merely expires the external callbacks. |

Timer.Wait clamps a signed count<=1 to1. Native after() applies that clamp
before ScriptProcess.wait; newly scheduled timers inside the current dispatch
retain their full duration. No new EventManager loop reordering is introduced.
The generic shared event-list capacities/priorities/listener infrastructure and
original script member-ID/pool ABI remain the existing runtime boundary; this
fader uses the supported typed timer/weak-generation path.

## Native integration

The game library includes globalfader.cpp, and Game stores its shared instance
beside the two ScreenFade fields. Replacing a mission does not reset that object.
Game.tick calls globalFader.tick immediately after updateSequence and
before screenFade.tick/secondaryFade.tick and Mission.tick. Sequence callbacks
run before the original event-frame advance: a wait they create can count
during this event pass. Mission callbacks run after that pass in the native
orchestration and begin counting on the next tick. This placement preserves
that known admission distinction without claiming the generic event runtime.
KenA01.fadeOutAndFadeIn now delegates to:

`g_->globalFader.init(*g_,callback(std::move(setup)),callback(std::move(finished)),true,true,frames)`.

Both actual Begin callers pass those true/true flags and15 setup frames.
The existing scene/sequence behavior outside this correction remains partial.
SetWhenFadedIn remains available for later callers. Current KEN_A01 does not
install it; its null default is original, and tests exercise persistence.

Both Begin callers first StartCutscene(false,0). Plane Begin also loads sound
bank13, preloads PlaneLand sequence with identifier46 and installs event
callbacks0/1/F/1C/1D before calling gFader. Native existing scene resource/setup
adapters are not newly completed by replacing this fader; the callback targets
remain IntroSetup and IntroFinished in both real callers.

## Synthetic regressions

- Begin from clear primary/secondary with an objective and info string queued.
  The initial fade affects both. After15 ticks the numeric fades are black but
  setup has not run. Tick16 clears both relevant queues before setup; tick31
  invokes finished; tick46 starts the fade-in on both; tick62 invokes the stored
  when-faded-in callback. Numeric fade completion cannot trigger it early.
- Begin with primary black but secondary clear. Setup occurs synchronously and
  secondary is not forced black; the initial16-frame fade branch was skipped.
- secondaryFadeIn=false leaves secondary black after a nonzero-brightness start,
  while primary still fades in. delayFadeIn=false removes only the extra15 wait.
- If finished makes primary clear before WaitedFadeBackIn, unsigned brightness16
  skips the final fade and invokes when-faded-in immediately. No unnecessary
  secondary fade is performed in that branch.
- Reinit during an outstanding timer cancels the old internal timer generation,
  preserves when-faded-in, and uses the newly stored flags/frame count/callbacks.
- Invalidate/destroy an external ScriptCallbackOwner after Init: its setup and
  finished closures no longer dispatch, but the independent fader still performs
  its fades/timers/HUD clear. This catches accidental use of Mission.wait.
- setupFrames0 or negative clamps to a real one-frame wait; newly scheduled work
  during setup cannot execute in the same timer pass.
- The callback is copied before dispatch to preserve closure storage during a
  reentrant Init that replaces the stored slot. This does not consume the stored
  callback or add a generation early-return absent from the original.

The regressions use synthetic Game state, queued HUD strings and real fade
objects. They require no game data and run in the existing port-regression test.
