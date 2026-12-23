# Changelog

What changed in each release of CTW-Native. A release is the Porter exe with the game inside, so every entry
covers both. The newest is on top; the release workflow publishes the entry of the version it builds.

## 0.8.0

- **Five more story missions**: after the first mission comes KEN_A10 (drive to Ling's and lose the police), then KEN_A02,
  KEN_A11 (chase a man into his gang's alley), KEN_A12 (steal three cars against the clock) and KEN_A03 (sell and buy
  drugs, and get them home); then JAO_A01, where you follow a car, steal it and sabotage its engine in a new minigame.
  Contacts' markers appear on the radar as missions open up, a failed mission can be tried again, and passed missions pay.
- **KEN_A02 redone from the original**: all of the dojo's lessons, Ling and the dumpster, and the fight at the restaurant
  and on its roof, with its scenes, music and camera.
- **Enemies fight properly**: gangs and bosses shoot back, take cover, pop out of it and go round what blocks their shot.
- **Skip the drive**: when you try a mission again after getting past its first part, a help box offers to skip ahead
  (touch it, LB + D-pad up, or T).
- **One control system for keyboard and mouse, controller and touch**: the game notices which one you use and switches at
  once. Help texts, menus and minigames name the right key or button, for Xbox, PlayStation and Nintendo controllers, and
  the on-screen touch controls are the original's and only show on touch. The whole PDA and the hotwiring, sinking car and
  dumpster minigames work with all three. Three controller layouts: Modern, PSP Classic and the original's own.
- **Mission brief**: the PDA's Brief page is the original's, with each objective and what was said during it.
- **Boats** can be driven, with their own camera, by FehlmannDy (not steered by touch yet).
- **Drug trading**: the trade app with dealers in missions, your own bag of goods, and the stash in your safehouse, which
  opens when you go in during a mission.
- **Email**: the PDA's inbox with new-mail icon, reading with pictures, deleting and restoring.
- **Mission garages** take the car you bring, shut the door and hand it over.
- **Safehouse**: going in opens the save page, and you stay inside until you close it.
- **Fixed**: the first cutscene can be skipped from its start; subtitles sit under their speakers on wide screens; help
  and objective text is no longer under the minimap; no more fighting stance while just walking past people; the right
  stick's aim no longer shakes; people and cars no longer vanish under trees; radio and cutscene music play on Linux.
- The project is on Fluxer too: https://fluxer.gg/ueMBaaPT

## 0.7.0

- **In-game PDA menu (`Esc` / `P` / `Start`)**: Replaced the bare pause menu with the real Chinatown Wars PDA desktop, featuring the carousel home screen, interactive GPS Map (`M` to open, click to set waypoint, right-click or `C` to clear, drag/wheel to pan & zoom), Stats (`cStatsApp`), Contacts (`cContactsApp`), Brief, Load/Save slots, Music Player, Multiplayer launcher, and `"i"` contextual help overlays.
- **In-game Graphics, Keyboard & Mouse, Controller & Touch settings**: Saved persistently to `saves/settings.ini`:
  - **Graphics**: Fullscreen toggle (`F11`), VSync, Draw Distance, optional **Weapon HUD Icon** hide/show toggle, and PDA theme.
  - **Keyboard & Mouse**: Native **Top-Down Mouse Aim**, optional mouse crosshair, aim assist, sensitivity slider, mouse-wheel weapon cycling, and live key rebinding with reset defaults.
  - **Controller & Touch**: Optional **PSP Classic** Xbox/PlayStation button layout alongside the Modern layout, analog stick deadzone, and optional touchscreen input + on-screen button overlay.
- **Story progression & Mission 2**: Fixed the story progression blocker after Mission 1 (`KEN_A01` safehouse cleanup + keeping Mission 2's restaurant marker visible while driving) and added the Mission 2 dojo lesson (`KEN_A02`) with melee combos and special moves.
- **Gameplay, world & minigame parity**: Added Ammu-Nation shops, drug dealers, safe cracking, drug-van slashing, bomb disposal, empty-the-boot, magnetic cranes, checkpoint races, gang hostility/turf behavior, flashbang whiteout/daze, underwater explosions, and script pickups.
- **Faster loading, fullscreen & Porter auto-update**: Sped up startup loading with the original animated ring, fixed fullscreen scaling, and gave `CTW-Native-Porter.exe` a built-in self-updater (checks GitHub Releases, verifies SHA-256, updates in place, and restarts).

## 0.6.0

- **Hotwiring minigames**: All three difficulty tiers — easy screwdriver ignition, medium unscrew-panel-and-wire-twist,
  and hard cable-scanner 4-digit code — with touch exit support.
- **Dumpster diving minigame**: Search dumpsters around the city by lifting the lid, tossing trash bags aside, and
  taking or swapping hidden weapons and pickups.
- **Cop takedowns & Takedown HUD**: Ram police cars into walls, flip them onto their side or roof, or knock them into
  petrol pumps, hotdog carts, or water. The new Takedown HUD tracks disabled cop cars with flying red crosses; tipped
  cars can also be rocked back onto their wheels.
- **Police escalation**: Police road blocks and stinger spike strips that blow out tyres at 3+ stars, tougher cops
  firing Uzis and AK-47s, and alarming stolen cars attracting police attention.
- **Pay 'n' Spray & Fire Truck**: Drive into Pay 'n' Spray garages to repair, respray, and clear your wanted level for
  $200. Use the Fire Truck's roof water cannon to extinguish fires and knock people down.
- **Water & sinking cars**: Driving a closed car into water in free roam starts the sinking-car window-smashing escape
  minigame (bikes and open-tops throw you off). Vehicles sink and drown in water, and thrown grenades/molotovs splash
  and detonate in water.
- **Combat, gore & reactions**: Chainsaw hold/cut/blood spray and gib audio, severed limbs flying and resting on the
  ground, flash bangs that white out the screen and daze people, burning pedestrians running in panic, melee swings
  smashing street furniture, punching riders off bikes, armed gang members fighting back, bullet sparks/shrapnel on
  vehicles, parked car alarms, and taser shock screams.
- **World, GPS & polish**: Swirling luck lions and the collectible lion statue, GPS route markers on the road and radar
  zone names, proper night/engine-on headlights, upside-down cars catching fire and scraping sparks, safehouse/interior/
  garage/fade and first-mission fixes, camera roof-escape fix, and Mod API 17.

## 0.5.0

0.4.0 was never published; its changes are in this release too (the second half of the list).

- Saving: after the first mission the apartment is yours. Walk into the green marker at its door to go in and save;
  you come out six hours later, healed and no longer wanted. The game loads your newest save when it starts. Saves
  use the original's slot files (`saves/savegame0`, `savegame1`). The PDA's save screen is not there yet.
- Linux: a Linux download (x86-64) next to the Porter. Unpack it, run `./port-apk.sh your.apk`, then `./GTACTW`.
  It also fixes a Linux build break.
- The first mission plays as the original from start to finish: the prologue on the plane (with its sound), the
  landing, the ambush at the port with the cars' own stops and handbrake turn, the intro movie, the escape off the
  pier with the sinking car and the swim to shore, hotwiring, the police chase, Kenny's restaurant, the apartment,
  its garage, and the safehouse tour.
- Cutscenes: the game's sequences with their camera paths, comic panels, typed subtitles and widescreen bars.
- The HUD's text as the game draws it: the objective line, help boxes (tap them to dismiss), MISSION PASSED, and
  WASTED / BUSTED with the original's timing; radar blips, chevrons and mission markers as the original's sprites.
- Play together: the new Multiplayer mod puts up to eight players in one city (F9 to host or join, T to chat).
  Players see each other walk, drive, ride and shoot, with names and health over them; hits are taken by the
  victim's own game, and joiners share the host's time and weather. CTW Online lists public games; LAN games show
  in the pause screen's browser. Mod API version 13 adds the puppets it uses and pause-screen buttons.
- Money: the HUD's cash counter, the hospital's $200 and the police's $100 when you are reborn.
- Pickups: the map's health, armour and weapon pickups with their five-minute respawns, and dead pedestrians drop
  their money or their gun.
- Police: cop cars chase and the cops get out to beat, shoot or arrest you, ending in the Busted screen.
- Start-up as on Android: the legal screen, the loading ring and the intro movie (hold any key for a second to skip).
- The radar flashes blue and red while you are wanted; bikes are mounted from the nearer side; Enhancements can make
  hit street furniture come loose and tumble.
- Fix the Linux checks, which failed on every run since the mouse-look tests were added.

## 0.3.0

- Add wanted levels, crime reporting, police pedestrians and vehicles, and HUD stars.
- Add the pause screen and the death screen with its shattering effect, Wasted jingle and text.
- Improve traffic reactions, obstacle avoidance, lane rejoining and horns; enter vehicles through the nearer door.
- Add pedestrian social behaviour, correct random pedestrian outfits, and improve crash and landing reactions.
- Add skid marks, tyre smoke, rim sparks, burnouts, damaged-car effects and riders thrown from bikes in crashes.
- Expand fire, explosion and water effects, including hydrants, fountains, sinking props and debris smoke trails.
- Add vehicle sirens, melee and weapon sounds, fight grunts and landing sounds; refine the radio screen.
- Update the Porter's table extraction to include the new game data, matching the Python setup.

## 0.2.0

- Streets feel alive: pedestrians walk the sidewalks in their original outfits, dive clear of speeding cars, and traffic stops for them.
- Smashed bins burst rubbish, and a knocked-over bin spills it as it rolls.
- The city has sound: street ambience, rain and airport hum, plus the missing smash sounds.
- The original radio: press Tab in a car for the station carousel, live equaliser, favourites and volume. The game pauses, like the original.
- Optional on-foot third-person view in the bundled Enhancements mod (V), plus a tidier mod menu (F4) with search and a bigger Cheat Example.
= PSP lighting in the bundled mod menu

## 0.1.1

- Include the current game changes: vehicle physics, radio and audio fixes, and updated game tables.
- Extract the radio mappings and hospital restart points at runtime, matching the Python setup and current game.
- Rebuild the game and mod kit before packaging the Porter, so an older local executable cannot silently ship.
- Stop release builds with an incomplete game payload.
- Fix the Rust 1.98 Clippy failures and show the Windows checks as separate steps. Cache Rust dependencies
  after failed checks so reruns do not start from scratch.

## 0.1.0

- The Porter: one exe that turns your GTA: Chinatown Wars APK (Android 4.4.243) into the PC game. Drop the APK,
  press Port it, play. No Python, no build tools.
- The mod menu (F4) and the example mods come with it, and it can put a shortcut on the desktop.
- Mod menu: nothing overlaps any more - not the game's clock, not the help line, not the vehicle spawner.
