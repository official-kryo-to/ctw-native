# Active-app HUD vertical boundary

Fresh traces: dynamic HUD UpdateAndLayout, HUDText DisplayHelp, sinking app Init,
sinking app/base constructors, sinking app intro/outro and base minigame intro/outro.
The complete UpdateAndLayout field/call/branch inventory is in the local ledger.

The current sinking-car caller requests horizontal1/vertical3 under app type55.
DisplayHelp reads the three-word vertical mapping, so vertical3 requests global4.
For that mode UpdateAndLayout calls RunningApp. With an app it loads word188,
subtracts the total heights of elements without explicit vertical alignment, and
lays those elements out downward from that coordinate. With no running app it
uses the existing top coordinate without subtracting the total height.

The sinking app Init writes word188=1AC immediately before its car/tank help
branch. Its constructor inherits raw default40 from the base constructor, but
Init overwrites that default. Sinking app ProcessIntro/Outro and base minigame
transition methods preserve word188; the only sinking-specific write is Init.
This is a HUD boundary in aspect-corrected1024x768 coordinates, not the host
window's pixel height or the minigame background's height.

Native Hud.update now accepts a nullable active-app boundary and passes it to
Layout.updateAndLayout. Global4 uses a wrapping32 subtraction for an active app;
null uses top. The game caller must supply the actual sinking app's1AC boundary
only while that app is active. Existing global0/1/2/3 and explicit element
alignments retain their current behavior. No full generic layout routine is
claimed: wanted-star top adjustment and kudos layout remain missing interfaces.

Synthetic regression: a dummy Element records the rectangle passed to Reposition
and exposes fixed height. Two default-vertical elements with heights11/37 under
global4 and boundary428 receive Y380/391 and lastBottom428. Removing the app
places them at top40/51 and lastBottom88. Changing the active boundary to500
immediately places them at452/463 and lastBottom500. A third element with explicit
top alignment remains at40 and contributes none of its height19 to the shared
total. No font or game data is required. A headless run opening the actual
sinking-car app verifies the displayed help above the window.

Independent observed discrepancy, not changed: DisplayHelpAligned currently
accepts h/v4 whereas the original unsigned(value-1)<3 validates only1..3. The
current game caller passes1/3, so this does not explain its visible layout bug.

## Full sinking initializer inventory

The initializer is included as evidence for its immediate HUD-boundary field,
not as a newly completed app routine. Its complete35-call/17-constant ledger is
appended to codex-hud-app-layout.ledger. Original direct/indirect calls, branches
and fields are accounted for as follows.

| Original operation and branch | Native mapping or remaining boundary |
| --- | --- |
| Store app18C=1; replay.SetMinigameRunning(true); PDA179D=12 | Native start retains its own active state. Original replay/PDA wrapper fields are absent; no successful replay operation is fabricated. |
| Resource.Load(gameDir26); texture ID at resource154; IsLoaded false -> Load(texture,1) | Existing native directory/background and texture-cache loading. These adapters are unchanged by the boundary fix. |
| Texture handle1EC differs -> release old unlessFFFF, store new, add reference unlessFFFF; free temporary buffer | Existing native asset cache owns texture lifetime and vectors own temporary buffers. Original per-app handle refcounts are not represented. |
| Debug Printf; zero194; PlayPauseStream(ambience6,false) | Debug message omitted without game state. Native counter initialization remains existing. Original app pause-stream ambience wrapper is absent. |
| Style5 tank palette, otherwise car palette; common sprite palette | Original palette-manager protocol absent from the native app wrapper; the existing texture backend is unchanged. |
| ShowBackButton(false); base app Init; Pause(false,true); UseScreenSaver(false); IsTrading true -> EndTrading | Original PDA taskbar, pause/screensaver and trade ownership protocols are absent. The boundary fragment does not supply their effects. |
| ShortcutBar Enabled(0,true), TaskBar Enabled(0,true), TaskBar Visible(false) | Original wrapper control/visibility calls remain absent. Vtable targets verified through TaskBar/ShortcutBar constructors and actual vtables. |
| Allocate/load SS_SinkingCar, store sprite owner130; set188=1AC | Existing SpriteSet loading maps the asset owner. New hudBottom exposes the exact1AC boundary; Game passes it only while the actual sinking app is active. |
| Style5 help1AA, otherwise19C;999999999 frames, font0 wrapper, showNow/clear, no persistent callback,h1/v3 | Existing Game.startSinkingCar car help caller; null native function replaces null callback wrapper. Tank help remains outside the native car branch. |
| Background-memory reset(false,2000,false) | Original tile/palette background memory manager absent. |
| Style5: backgroundsBD/BE at48,420; hide second; transition offset | Tank setup absent. Native does not manufacture a tank result. |
| Styles0/1/2/3 select interiorAC/AB/AE/AD at-40,388; opening transitionF8F8->0 | Existing native interior texture/off_ map the selected car interior. Original PDA opening transition remains absent. |
| Common AF background at0,426; get selected background window; store1F4=1 | Existing native frame texture and fixed render ordering. Generic window handles and wrapper byte1F4 are not represented. |
| Style5 allocates/initializes tank child1C8; other branch constructs sea background1D0, clears1D8, sets order, allocates three ambient bubble arrays1A8/1B0/1B8, initializes car child1C0 | Existing native car/ambient members map the supported car branch. Original DS tile-memory protocol/tank child are absent. Raw ambient vectors were freshly read from the binary and match existing native arguments; no table is added. |
| Player.HasMiniGameTask, lookup iAppTask for type144, nonzero task44 -> app198=1 | Original player task-instance ownership remains absent. No flag is inferred from the new HUD boundary. |
| Exception paths destroy temporary callback and newly allocated children | Existing native vectors/SpriteSet/typed members use RAII. Generic original app-child exception protocol is not a new implementation claim. |

Indirect targets in Init: shortcut bar dispatches container Enabled at slot60;
taskbar slots60/58 dispatch TaskBar Enabled/Visible; tank background slot58
dispatches BgWindow Visible. They remain at the explicit wrapper/tank boundary.
The help text's global4 placement is independent of those absent operations and
is now consumed by the existing live HUD update/render path.
