# Current state

A playable prototype, not the finished game. This lists what is there; it is not a claim of complete
compatibility with the original.

## What works

- **Start-up:** as on Android: the English legal screen (LegalScreens_ENG.png, fitted and centred on black) for
  exactly five seconds with the game halted, then the loading app (cLoadingAppRing): background 87 and the ring,
  which makes its half-turn over eight frames and holds it until loading is done (at least nine frames). Then the
  new game's intro movie (kena01::cIntroDrive::StartMovie: CTW_iPhone_intro.mp4 with its soundtrack, stretched over
  the window like Android's movie view, the game's music paused) plays until its end, or until something is held for
  more than a second (UpdateMovieCallback). It is decoded by Windows (Media Foundation); other platforms skip it.
- **Cutscenes:** the game's sequences (cSequence, CSS_*.seq): camera paths with their eased moves, frame callbacks
  for the mission scripts and Gui::cTwoDSequenceApp's comic overlay (background panels lit by the time of day,
  character sprites, typed subtitles with the speaker's name, the fade and the skip points). A tap (Enter, Space,
  F or a click) finishes the line or moves on, Escape or holding skips.
- **The first mission (KEN_A01, "Arrival in Liberty"):** the prologue on the plane, the landing, the port, the intro
  movie, Huang on the jetty, getting a car, Uncle Kenny's restaurant and the conversation there, and the apartment
  and its tour, with the mission's objectives and radar blips, and the plane over the sea and landing with its
  shadow, and the clouds, contrails and wingtip vapour of the prologue's sky. the ambush at the port (the escort, the ambushers' cars and the shooting) and the talk in the car over the intro movie, and the police chase past Huang on the way to Kenny's. The GPS routes on the radar to
  the restaurant and the apartment (cGPS: the A* route over the road network, following the player and planning
  again when he leaves it, drawn as the original's strip). The sinking car and its minigame (Gui::cSinkingCar),
  swimming to the shore and the car to steal with its alarm are in.
- **The city:** streets and buildings with their textures, water, animated signs, weather, day and night,
  street furniture, street lights, steam vents and fountains.
- **On foot:** the player character with movement, sprinting and collision. The follow camera counts consecutive
  blocked views and uses the original roof-edge escape and safe above-target recovery.
  Movement now integrates once per tick; weapon-dependent footsteps use the correct upper/leg animation cycle.
- **Gameplay HUD:** the original north-up radar tiles, frame, north marker, rotating player/vehicle arrow and
  health semicircle. The map follows the controlled character or vehicle and uses the original map coordinates,
  clipping and colours. The PC uses the phone radar size. While wanted the map flashes as cRadar does: steady blue
  with one star, blue and red every twelve frames once two stars are lit or a chasing cop sees the player, each colour
  fading in over a few frames, with the map premultiplied by its 0.75 alpha as RenderRadar draws it.
  The weapon wheel pauses world sounds as well as simulation, accepts clicks completed between display frames,
  and releases its pause and textures when closed, reloaded or shut down. Multiline font drawing and measurement
  now agree; a failed font replacement preserves the loaded font.
- **Vehicles:** cars and bikes with the game's handling, getting in and out, damage, lights, skidmarks and sounds.
  Bikes are mounted from the nearer side, as the seat plans' ops 9 and 10 do.
  Hotwiring (Gui::cHotWiringApp) has all three of the original's minigames: easy, hard (drag the cable, a scanner
  reveals a four-digit code, tap each spinning digit as it holds) and medium (unscrew four screws, the panel
  falls, drag two wires into place, the engine starts, twist them four times). A generated car's alarm
  (cCar::UpdateAlarm) counts down from 255: class 1 honks and turns the hazards on every 16 frames, class 2
  flashes the head lights, class 3 honks every frame and flashes them. The head lights are the original's state
  (UpdateHeadLights: on at night with a driver and the engine running, read one frame in 128), not the clock
  at render time. Bullets and melee hits on a car throw a spark and a shrapnel flake towards the shooter, in
  the vehicle's own shrapnel colour or its palette's (cVehicle::Damage, cParticleEmitterShrapnel).
  Skid marks follow cWheeledVehicle / cBike::AddSkidmarks: both back wheels of a car (one track for a bike),
  front marks only while those wheels spin, traffic marking on alternate frames, tyre smoke
  (cParticleEmitterSkidSmoke) and sparks from a burst tyre's rim above 10 units a second. Burnouts work as in the
  original (accelerate + brake when stopped, on the vehicles whose data allows them): the car holds first gear and
  spins its back wheels in dark smoke, steering swings it round on the spot, and letting go of the brake launches it
  with a forward kick, up to ten times the engine power and flaming tyres while the build-up lasts. A damaged
  engine has half its power from health 79 and a fifth once the car burns, and a car at health 159 or below
  rattles its body in contact (cWheeledVehicle::DamageWobble). Bike and scooter riders are thrown off
  in a hard crash (cBike::OnCollision: a collision force above 400, 600 against moving things, 141 for other riders,
  or any knock while the bike lies tipped over) or when the vehicle tips past 60 degrees
  (cVehicle::CheckForDriverFallingOut): they leave the seat at once, lose a point of health and fly off along the
  impact in the original's state-6 tumble before lying down and getting up.
  Damaged doors and hatches swing with acceleration, turning and gravity; detached panels have independent
  motion and the burnt palette. Explosive destruction can tear off the five supported panels.
- **Explosion effects:** the reference flash's two counter-rotating layers and the generic/ordinary-vehicle
  cloud's birth, motion, darkening, frame-dependent fade and secondary smoke. Generic prop smash effect 28
  queues a unit-scale blast at its jittered centre. Hotdog carts (effects 23 and 30) catch fire; a vehicle or a
  hard hit bursts them at once with a smaller blast, while a soft finishing hit opens a gas jet (cExplosionHotDog:
  a flame and a hiss for 63 frames) that then bursts with a push that does no damage. Molotov and hotdog blasts
  set people, vehicles and inflammable props within seven units alight (AffectEntities' fire radius,
  cDynamicProp::SetOnFire). Generic type-0/type-4 flash, sound and cloud start on the third Process call and retain the
  eleven-call final state. Type-4 debris uses the reference five horizontal fragments, launch, colour, gravity,
  damping and lifetime, each with its smoke trail (cTrailManager / cSimpleTrail: a tapering strip of up to
  twelve points in the fragment's colour). Nearby explosions shake the active on-foot or driving
  camera with the original random stream, amplitude and decay. Fire, flash and explosion clouds use the
  original additive pass before ordinary alpha-blended smoke; the yellow flash no longer darkens the street.
  Generic type-0/type-4 blasts now damage and knock down on-foot people, damage and push vehicles, and apply
  forces and health damage to street furniture. Vehicle and explosive-prop chain reactions queue delayed
  secondary blasts. The optional generic stationary-blast duplicate check follows the reference's cell and
  3D distance gates; it stays off by default, matching Reset.
  Tankers, ammo trucks (and the Rhino, once tanks exist) and smashed petrol pumps blow up as cExplosionBigVehicle:
  a wider blast (15-unit damage, 22-unit force), yellow twirls, then five to ten frames later the explosion
  sound, debris, a ring of cloud puffs that drifts along the pump's impact and the main cloud. A petrol pump also
  leaves a 900-frame petrol fire. Only one explosion-debris emitter exists at a time, as in the original, and
  molotov blasts now throw their debris. Explosion damage kinds and the x1.25 vehicle damage follow the
  reference tables for every type.
- **Street furniture:** the original mass, inertia, force thresholds and rigid-body integration. Loose props tumble,
  collide with the world, cars and other props, and settle; anchored broken remnants keep their placement. Paper,
  wood, glass, garbage and gate slats use the original emitters; a knocked-over bin spills rubbish while it rolls.
  Gate and barrier smash effects 26 and 27 emit six rotating strips with the reference launch, damping,
  floor-stop and fade. Reactive props no longer also block vehicles as immovable scenery. Hydrants tilt about
  their fixed base and emit a water stream, nozzle spray and positional looping water sound. The jet is a solid
  1 x 1 x 10 column (cFountainStream::OnCollision): people in it are knocked down and shoved, vehicles are lifted
  by eight times its velocity and loose props by four, and it puts out fires it reaches (CWaterCannon::PutOutFires,
  saving a burning car); park fountains behave the same way. Street furniture knocked into the water splashes
  (cExplosionWaterSplashPed with all three cParticleEmitterWaterSplash types: droplets, a spreading ring, plumes
  and for big splashes a column) and sinks; the water cannon's nozzle spray no longer gets an invented upward push. Partial blast
  damage retains standing models and collisions; lethal health can smash anchored props without uprooting them.
- **Traffic:** parked cars and cars driving the roads, stopping for pedestrians in their path. Generated traffic
  owns pedestrian drivers; they animate out when the player takes the seat and are released on destruction.
  Closed-car interiors still hide the original pedestrian sprites. Turn signals follow cAISpline::ShouldIndicate /
  InaugerateYoke (the last 10 units before a junction and through the turn) and stay on a car knocked into physics.
  Ordinary drivers retain their task after an impact and steer back to the road, with gear-dependent controls,
  queued-vehicle prediction and timed reverse recovery. Seated drivers no longer block their own cars.
  Drivers react to damage as cVehicle::Damage / GetReaction / cPed::HandleReaction decide: a hard hit (collision
  damage of 12 or more), a bullet or the flamethrower rolls the driver's pedinfo reactions. Civilians mostly floor it
  and race off along the roads under physics (cWanderRoadsUnderPhysics at speed value 0x78) and sometimes jump out
  and run; drivers of slow vehicles always run. Attacking drivers (cKill) still flee instead.
  Spawns use the loaded road-link cache and the original retry/fallback state. Dynamic/mission networks and
  the full task graph still need parity work.
- **Wanted level:** cWantedRating / cWantedManager from the extracted wanted tables. Shooting, beating, tasering,
  burning, running over or killing peds and cops, damaging cop cars, jacking, and explosions from the player's
  weapons are crimes with the original points and instant-star rules. One lit star decays while no cop car is on
  screen (faster further from where a cop last saw him); two or more need cop cars taken down; a lost star stays
  dimmed through the 300-frame no-crime probation. A pursuing cop car that stays within twenty units of the player, or that his car
  hits, is stamped for a takedown; from then it is held at 80 health, and losing more than 75 since the stamp, being
  left on its side, flipped onto its roof (`cVehicle::IsOnRoof` / `cVehicle::Process`, which also damages and sparks inverted cars), smashed into a hotdog cart or petrol pump (`cDynamicProp::Smash2` / `Smash3`), driven into water (`cWheeledVehicle::IsCarInWater` / `cVehicle::OnEnteringWater`, with buoyancy, water drag, splash and 601-frame drowning via `cWheeledVehicle::UpdateIsInWater`), or running head on into a wall at speed takes it down in full view (siren off, panels thrown off).
  Not yet: PIT spins, and takedowns by explosions. The HUD shows the six stars (lit, half-alpha when taken down,
  probation sprite, flashing and popping in as cMiniHud does) and the takedown car icons underneath (`Gui::cTakedownHud` / `Gui::cTdElemtent`: the red cross pops over the taken-down cop car, shrinks, flies into the next car icon, crosses it out and flashes it while keeping the star lit until the animation completes). The population answers it: WantedModifier puts
  more cop cars in the mix per star (capped per level, fewer while a star is dimmed), from two stars on every
  vehicle spawned is a cop (freeing the car off screen the longest when full), and the cop unit and vehicle come
  from GetCopSubType / GetCopsVehicleId. Cop cars give chase (cAggressiveDriving's target sides, rams and
  hold-offs, straight at the player: the road-network route search is not ported), stop within 20 units once the
  player is slow, wrecked or overturned, and the cops get out. On foot they close in, punch at one star and shoot
  pistols from two (subtypes 2 and 3 carry Uzis, subtype 1 at six stars carries the AK47; cArrestOnFoot's AbortKillingOrder rule: an arrest needs the player below 21 health, and from two
  stars standing still or already held). The arresting cop's countdown ends in the "Busted" screen; a cop at the
  driver's door of a slow car (any speed at one star) makes the player get out. Wanted cops spawn at the usual places, not on the original's ring around the
  player; from three stars on while driving, police road blocks (`cRoadBlocks::AddRoadBlock`: cop cars across each lane backed by armed pistol cops) and stinger traps (`cRoadBlocks::AddStingerTrap` / `cStinger::OnCollision` bursting both front and rear tyres via `cWheeledVehicle::BurstTyre`) spawn ahead of the player every 128 frames by the wanted table's chances. Helicopters and the higher levels' units are not ported.
- **Pedestrians:** civilians and cops walk the pavement network of each world sector, using the original zone
  population, spawn schedule, spawn ring, cleanup distance and `pedinfo.bin` looks (gender, body, colours).
  Joggers run, and everyone hurries in the rain. Nearby player vehicles retain the task's run-speed limit;
  pedestrians can roll out of a speeding car's path using scheduled interception checks and the original
  roll quadrants. Fleeing NPCs use their own sprint poses. Pavement/land-road rejoin, timed idle opportunities and
  collision-based stuck records replace the old timed path reversal. Dynamic contacts change velocity before movement, using the original
  1.25-radius body spheres and 0.875-radius static sweeps. Vehicle run-over damage, fatal-task ordering,
  impact drag, grounded sliding and living knockdown/getup transitions follow the Android routines. A body
  stays down while a vehicle is above it. Generic explosions apply distance-based health damage and high
  knockdowns, including zero-damage fringe hits. Seated occupants are protected from direct blasts.
- **Sound:** engines, horns, doors, impacts, object smashing, explosions, the player's footsteps, music, the city,
  rain and airport ambience, and pedestrian screams and falls. Footsteps use the legs while holding the sword
  or using unarmed fight idle; sword and fist swing cues follow the original animation timing. HUD sounds
  continue during pause while world sounds are suspended. Also: blocked traffic's horn patterns (cHorn), sirens
  (toggled with **Q** / **E** in a siren vehicle), weapon reloads and melee hits, the chainsaw's engine, fight
  grunts, pain comments for shot peds, the landing thud of a thrown player and the burnout launch.
- **Death and arrest:** the original death app: the frame breaks into one of the nine shard sets and flies apart with
  the "Wasted" jingle and the WASTED! text (or "Busted"), then the player is reborn six hours later at the nearest
  hospital for $200, or the nearest police station for $100 and without his weapons, and the game fades in.
- **Money and pickups:** cPlayer's money (up to $99,999,999) and the HUD's cash: the green amount slides in, counts
  towards the new total with the original's growing step and tick, shows what is left beside it and slides out
  again (cHudApp::UpdateCash, Gui::cCashMeter). The map's pickups from every sector (health, armour and weapons,
  with the collected-pickup store and five-minute respawns) are drawn from the game's pickup sheet, pulsing and
  fading as cBasePickup::ManagedRender does. A weapon pickup adds ammo, fills an empty slot or upgrades a lesser
  weapon of its kind (ShouldWeAutoPickupThisWeapon); otherwise it waits for the phone's swap box, which the port does
  not have. Peds carry money by the zone's affluence ($10 to $60) and gang members their pedinfo weapon
  (GetAssignedWeapon); a dead ped drops the weapon, or else the money, once the body is still, for about 17 seconds
  while five of the 30 pickup slots are free. Dead bodies lie in their fallen pose for 600 frames, then go. The luck lions the map places swirl with trails and sparkles; the one the save names stands as a statue with its energy glow, and collecting it shrinks it away with the storm, the sound, the stats and the help text (its lightning bolt is drawn by nothing, as in the original). The map's dumpsters stand with their contents and show the search help once mission 0x3B2 is passed; touching the help opens the dumpster search minigame (`Gui::cDumpsterWeaponStashApp`: lid, trash bags, taking or swapping the pickup). Mission pickups are not ported yet.
- **Random numbers:** the original four-stream generator and seed.
- **Radio:** the original radio app (**Tab** in a car): the station carousel (the original's quarter-step scrolling,
  swipe sound and "Music Player" heading), the equaliser driven by the music, favourite stars and the volume meter,
  with the game paused. Stations start at C rand() offsets like cWavStream::RandomiseRadioStart. The PDA frame
  around it is still drawn in a PC style.
- **Smooth motion:** the game runs at the original 30 ticks a second; vehicles, people, loose props and the camera
  are drawn between ticks, so motion is smooth at any refresh rate.
- **Multiplayer:** the bundled **Multiplayer** mod: up to eight players in one city over UDP (**F9** to host or
  join, **T** to chat). Everyone sees the others walk, drive and ride with their names and health over them; hits
  on another player are taken by that player's own game; joiners take the host's time and weather. Traffic,
  pedestrians, the police and pickups stay each player's own. See the [modding guide](ctw-modkit/README.md#playing-together).
- **Mods:** the mod menu (**F4**). A mod is one folder with any mix of texture replacements and a C or C++ DLL.
  The API covers vehicles, the player, pedestrians, the world, traffic, radio, custom cameras, game events, saved
  settings and menu items. The bundled **Enhancements** mod adds an option (on by default) that makes hit street furniture come loose and tumble (API v12 `set_prop_physics`) instead of the original's fixed tilts, and an optional third-person camera (**V**) and
  PSP-style lighting. API v6 exposes interpolated explosion shake; Enhancements applies it to third person.
  API v7 adds skinned character resources and interpolated player/pedestrian render overrides. The Porter offers
  optional user-supplied LCS Android 2.4.379 character import and lets users choose premade mods.
  API v8 exposes skinned clip bounds and absolute animation time. Imported knockdowns advance on the simulation
  clock and settle on their animated body bounds; donor size is fitted from standing width rather than a guessed
  multiplier. API v9 adds full vehicle attachment frames, the owning vehicle handle, animated-joint drawing and
  continuous impact/recovery clocks. Imported riders follow bike lean and pitch; the mod selects chopper,
  dirt-bike or sport-bike donor poses for the corresponding CTW bikes instead of using scooter poses everywhere.
  API v13 adds puppets (characters a mod moves, such as other players), screen projection, the player's vitals and
  damage, and full vehicle poses. See the [modding guide](ctw-modkit/README.md).
- **Stats:** cStatsManager's counters (kills, explosions, playing time, days, distances, time in a vehicle and more)
  are kept as in the original save section and shown in the PDA's Stats app.
- **Saving:** after the first mission the apartment is yours: walk into the green marker at its door, facing the
  door, and you go in, save and come out six hours later, healed and no longer wanted, or use **Load / Save** inside
  the PDA (**Esc** / **P**). Saves are the original's slot files (`savegame0` / `savegame1` in `saves`, 3504 bytes).
  Inside, the PDA's save page stays open until you close it; during a mission the safehouse opens the drug stash.
- **The story after the first mission:** cActStructure's missions, prerequisites and rewards, and the contacts' markers
  that start them. In order: KEN_A10, KEN_A02 (*Pursuit Farce*), KEN_A11, KEN_A12, KEN_A03 and JAO_A01 (with the engine
  sabotage minigame). Gangs and bosses shoot, take cover and pop out of it (cCoverManager, cCoverPed). Each has an
  automatic test on synthetic data; what each leaves out is listed in its file in `port/game/missions` (KEN_A02:
  `port/game/kena02.cpp`).
- **Trip skip and mission brief:** a second try at a mission offers to skip its first part (cTripSkip: KEN_A02, KEN_A10,
  KEN_A11), and the PDA's Brief page is the original's tree of objectives and lines (cScriptTextTree).
- **Boats:** they float and can be driven, with cFollowBoatCam (by FehlmannDy). A touch screen does not steer them yet.
- **Trading and email:** the trade app with a dealer in missions, the player's and the stash's goods, and the PDA's email
  app (inbox, important and deleted mails). Only missions and spam send mail; there is no stock market.
- **Mission garages:** they open for the player's car, drive it in, shut and tell the mission.
- **PDA and Pause Menu:** **Esc** / **P** / controller **Start** opens the PDA (`Gui::cPda`: Home carousel with
  real app icons, white title bar, clock, contextual `"i"` help bubbles, **GPS Map** with click-to-set route via **M**,
  **Settings** with Graphics/VSync/Fullscreen/Draw Distance/Weapon HUD Icon toggle/PDA Themes, Top-Down Mouse Aim,
  rebindable keyboard keys, **Modern**, **PSP Classic** or **Original** controller layout, Touch Screen & Audio, **Load / Save**,
  **Stats**, **Contacts**, **Brief**, **Music Player**, and mod entries like **MULTIPLAYER**).
- **PC extras:** the device in use (keyboard and mouse, controller or touch) is noticed at once, and help texts, menus and
  minigames name its keys or buttons; game controllers (Xbox, PlayStation and Nintendo names, twin-stick aim), the
  original's touch pad on a touch screen, native Top-Down Mouse Aim, fullscreen (**F11** / **Alt+Enter**),
  and Linux builds. Persistent settings save to `saves/settings.ini`.
- **Tools:** the Porter, which makes the game from your APK and lets you pick which bundled mods to include, and a
  showcase viewer for the game's assets.
- **Police road blocks:** at three or more wanted stars while driving, a road block spawns across a road ahead -
  police cars parked in a line with armed cops to either side (cRoadBlocks::AddRoadBlock), cleared with the rest of
  the pursuit. The star threshold and the spawn cadence are approximations.
- **Traffic lights:** controlled junctions run the original 1024-frame signal cycle (cTrafficLightManager), and the
  traffic holds at an approach whose axis is not the one flowing.
- **PDA and its apps:** the PDA shell (`Gui::cPda`) with GPS Map (including live click-to-set GPS route), Settings
  (Graphics, Controls + Keybinds, Controller + Touch, Audio), Load/Save/New/Quit, Stats, Contacts, Brief, Music
  Player, and mod entries (`MULTIPLAYER`), Email, opened with **Esc** / **P** (**M** jumps straight to the GPS Map). Trade
  Info and Ammu-Nation remain marked unavailable pending their story systems.
- **Shops and the drug market (dev menu):** the ported Ammu-Zone weapon store economics (cAmmozoneApp pricing with the
  discount / on-offer rules, basket, affordability and the purchase charge) and the drug market (cStockMarket price
  fluctuation within the per-tier bands and cTradeManager's buy / sell), driven from the developer menu's Economy page;
  there is no in-world shop, and dealers trade only in missions.
- **PDA minigames (in progress):** the logic of safe-cracking, bomb disposal, empty-the-boot and drug-van-slash is
  ported and runnable from the dev menu; safe-cracking and drug-van-slash are drawn with the real minigame sprites
  (SS_SAFECRACKING, the van backgrounds and SS_DrugVanSlashing). The other two minigames' rendering and the full PDA
  app wiring are not done.
- **Safehouse garage:** the garage nearest the first safehouse opens as you drive up to it and closes as you leave
  (a PC-port approximation; the original's area-trigger car storage is not ported).
- **Ported components, not yet wired into normal play:** the building / garage door handlers (cDoorHandler's
  turn / open / walk / close states), race checkpoints (cCheckpointBlips / cCheckpointTT), the scrapyard magnetic-crane
  control (cMagneticCraneApp), street-vendor behaviour (cVendor), the building-swap manager (cBuildingSwapManager), the
  trash-bag prop (cBinBag), pedestrian comment selection (cPedComment), a gang hate / hostility monitor (cGangMonitor),
  and a player melee / shot action detector for mission scripts (punch and shot today; fly-kick and roundhouse await
  the stage-2 melee combo). The mission framework gains a countdown timer, objective counters and the
  pass / fail-with-reward path.

**F3** shows the debug overlay and collision diagnostics. The keys are in [CONTROLS.md](CONTROLS.md).

## Not there yet

- Missions after JAO_A01, full combat, the rest of the police response (helicopters, SWAT and the
  higher levels' units, route-finding pursuit) and the rest of the original gameplay HUD.
- The GPS's 3D world markers along the road, Trade Info / Ammu-Nation PDA apps, and HUD fades. The radar
  work is a subset of the HUD, not complete UI parity.
- Pedestrians do not talk, or use building doors or attractors; armed peds (such as gang members carrying Uzis) whose `cPed::HandleReaction` rolls `Attack` now fight back against the player with `cKill` instead of fleeing, while unarmed `Attack` reactions still flee.
  Traffic is cars only.
- Pedestrian physics still needs the full collision-cache ordering/limits, collision flags that stop AI movement,
  pinned-body crush-damage behavior, sprite pose-height interpolation and other combat damage/reaction types.
  The implemented vehicle impact paths do not constitute complete death physics.
- Full explosion entity ordering/limits, immunity and source-reaction flags, prop weapon/fire damage integration
  and health ownership, specialised duplicate-check exclusions and explosion pool limits; the vehicle
  death-cause and chain scheduling still need full parity.
  The generic vehicle impulse is consumed after integration to avoid losing it to parked-car settling, an
  adaptation pending the native entity scheduler. Prop health resets at the port's existing cleanup distance,
  not the native sector/entity lifetime. Other specialised explosions, and the original shared particle-pool capacity/update ordering remain
  incomplete. Secondary smoke currently uses one emitter per burst.
- Driving a closed car into water in free roam now auto-starts the sinking-car escape minigame (`Gui::cSinkingCarApp`, with `PullPlayerOutOfCar` on escape), while open-top vehicles and bikes knock the player off (`cPlayer::Process`); driving an alarming car in front of a cop at wanted level 0 registers crime `0xC` every 8 frames. Gate slats retain the original zero-height
  floor test; this does not fix the remaining waterfront mesh/collision clipping reports.
  Specialised prop smash branches, the shared vehicle-fragment pool,
  complete carjacking reactions and specialised traffic/task branches remain incomplete. The Fire Truck's roof water cannon (`cFireTruck::Act` / `KnockOverPeds` / `CWaterCannon::PutOutFires`) sprays when pressing Fire while driving, and Pay 'n' Spray garages (`cVehicle::Respray`, `GarageHandler::IsValidResprayCar` / `DoneRespray`) repair, respray and clear wanted levels for $200.
- Scripted, aiming and specialised cameras, shake through camera-mode/death transitions, and the hidden-player
  visibility aid.
- The jet ski, helicopters and the tank.
- The SDK covers what is ported (v10 adds giving the player weapons, v11 switching them, v13 multiplayer); wanted
  levels, money, missions, saves and custom audio remain unavailable to mods.
- Weapons: the weapon table, cWeaponManager (slots, switching, ammo and clips, reloads), the weapon wheel and HUD button, and firing for the pistols, SMGs, shotguns, rifles and the minigun (accuracy spread, wall hits, peds and vehicles hit, damage and deaths, bullet traces, fire sounds); fists, nightstick, bat and chainsaw hits; the original auto-aim (cPlayerSensorCone: target priorities and distance bands, the 45-degree fire cone, the turning fire direction and the target marker); the RPG, grenades, molotovs, flash bangs and proximity mines (cBaseProjectile physics, bounces, fuses, the throw power and its arc, explosion types 0 to 3); the sword's delayed swing hit; cMuzzleFlashes (per-weapon flash type, size and jitter, drawn additively); wall ricochet sounds (AddRicochet); armour absorption and the radar's armour arc; blood drops (cParticleEmitterBlood) for bullet, minigun, melee and run-over damage; the flamethrower (its pilot light, flame particles, smoke and setting people and vehicles on fire); burning (cFire: burning people take damage until they die, vehicle fires, molotov ground fires and petrol flames that ignite whoever walks into them, sliding fires that stop at walls, and the looping fire sound); the taser (its dart, wire, electric arc, sparks and steam, shocks that end with the victim on fire, and its charge); the sniper rifle's scope (the top-down scope camera and model, zoom, and shots that hit whoever is under the crosshair). Every melee weapon also hits street furniture, with one hit sound per thing hit. The chainsaw holds a ped at 10 health with his blood spraying and the gib sound, and letting go makes the cut that kills him; chainsaw and blast kills throw the ped back and can sever his limbs, which fly, land and lie as long as the body does. A flash bang whites out the player's screen and dazes the people near it, mission peds included (their orders wait for the daze); burning peds stagger and run about. Not yet: the cut body's two halves drawn apart, the other weapons' water splashes, the gamepad lock-on and target cycling, hit reactions and AI peds using their guns. Grenades and molotovs splash when they land in water, and a grenade that goes off in water makes the water explosion (a push with no damage, a ring, droplets, plumes and black smoke). Muzzle flashes stay up for one simulation tick (the original clears them after one 30 Hz draw).
  Character model overrides work for mobile DFF/ANPK/PVR assets; general model/material/shader interfaces and
  rigid object spawning are still missing.
- The DS/PSP multiplayer modes (Single and Season Race, Stash Dash, Defend the Base, Liberty City Survivor, Gang
  Bang) are not in the mobile game; the Multiplayer mod is free roam. They are an idea for a separate mod, made
  from the PSP build since the Android binary has none of their logic.
- The third-person camera and imported LCS people are PC additions. The donor roster uses Toni and LCS civilian
  appearances, with approximate clip mapping and joint fitting; it does not reproduce Huang or every CTW
  pose. Some effects remain overhead artwork and look thin from low angles. See
  [third-person character support](ctw-modkit/THIRD_PERSON_ASSETS.md).

## Supported copy

Only GTA: Chinatown Wars for Android **4.4.243** (the arm64 build). A few lookup tables are read from its game
binary when the APK is ported; they are never part of this repository.
