// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The game (in progress). Runs the game logic at a fixed 30 frames per second like OS_ApplicationTick /
// cGame::Process, and renders every display frame.
#pragma once
#include "carcam.h"
#include "boatcam.h"
#include "script/menupad.h"
#include "controlwrapper.h"
#include "cargens.h"
#include "followcam.h"
#include "gamehud.h"
#include "mapscreen.h"
#include "pda.h"
#include "pdastats.h"
#include "uitext.h"
#include "localarea.h"
#include "peds.h"
#include "pausescreen.h"
#include "pcsettings.h"
#include "controllerinstructions.h"
#include "devicetext.h"
#include "player.h"
#include "radio.h"
#include "roads.h"
#include "traffic.h"
#include "driving.h"
#include "gototask.h"
#include "savegame.h"
#include "safehouse.h"
#include "script/trade.h"
#include "script/emails.h"
#include "scriptswaps.h"
#include "gpsroute.h"
#include "vehicle.h"
#include "boat.h"
#include "gfx/model.h"
#include "gfx/pedsprites.h"
#include "world/collision.h"
#include "world/props.h"
#include "propdynamics.h"
#include "watercannon.h"
#include "weather.h"
#include "wanted.h"
#include "deathscreen.h"
#include "weapons.h"
#include "particles.h"
#include "fire.h"
#include "smoke.h"
#include "sniper.h"
#include "stats.h"
#include "projectiles.h"
#include "pickups.h"
#include "targeting.h"
#include "sequence.h"
#include "comicscreen.h"
#include "sinkingcar.h"
#include "dumpsterapp.h"
#include "enginesabotage.h"
#include "guitouch.h"
#include "touchpad.h"
#include "devmenu.h"
#include "hotwiring.h"
#include "safecrackingview.h"
#include "drugvanslashview.h"
#include "doors.h"
#include "garages.h"
#include "scriptgarages.h"
#include "script/area.h"
#include "script/missiongarage.h"
#include "script/population.h"
#include "markers.h"
#include "hudtext.h"
#include "contexthelp.h"
#include "script/tripskip.h"
#include "minigamecam.h"
#include "multiplayerworld.h"
#include "mission.h"
#include "actstructure.h"
#include "globalfader.h"
#include "script/cutscenebookend.h"
#include "world/worldrenderer.h"
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

// (cOneShotAnimationTask::AddConstantVelocity over the animation's frames)
void constantVelocity(const PedSprites& ps, int anim, const int32_t delta[3], int16_t out[3]);

class Game {
public:
    Game() { wanted.setTakedownListener(&gameplayHud.takedownHud()); }
    ~Game() { mission.reset(); }             // it takes its props, peds and cameras out of a game that is all there
    bool init(const std::string& dataDir, const std::string& modsDir);
    void run();                             // what is started (newGameOrLoad, startMission) is the caller's
    void shutdown();

    // one fixed game frame / one display frame
    void tick();
    void render(int width, int height);
    bool key(int scancode);   // game input shared by interactive and scripted runs
    Radio radio;
    GameplayHud gameplayHud;
    MapScreen mapScreen;                     // the full-screen cMapApp map (toggled with M)
    void openMap();                          // build (once) + open the big map on the player
    bool mapKey(int scancode);               // pan/zoom/close while the big map is open
    pda::Pda pda;                            // the PDA shell (Gui::cPda)
    MenuPad menuPad;                         // the controller in the menus (script/menupad.h)
    PdaStatsApp pdaStats;                    // the Stats app hosted in the PDA
    bool pdaOpen_ = false;
    int pdaHelpApp_ = -2;                    // the app whose cPdaHelpManager tips are currently registered (-2 = none)
    void openPda(int initialApp = 0);        // open the PDA (Esc/P/Start -> Home; M -> Map)
    bool openSafehouseApp();                 // the save page, from a safehouse; false without the PDA art
    void closePda();
    bool pdaAppUp() const {   // an app other than the HUD's is on the PDA (a minigame's too)
        return pdaOpen_ || mapScreen.isOpen() || hotwiring.active() || sinkingCar.active() || dumpsterApp.active() ||
               engineSabotage.active();
    }
    bool pdaKey(int scancode);               // drive the current app / close while the PDA is open
    void cyclePdaApp();                      // Tab: cycle Stats -> Map -> Contacts
    std::u16string pdaGxt(uint16_t id) const; // PDA text: e_main.gxt, else a neutral "#id" (no baked strings)

    WorldRenderer world;
    Collision collision;
    PropLibrary props;                       // street furniture (cDynamicPropManager)
    Garages garages;                         // cGarageManager: garages.dat and the doors (kind-1 props)
    ScriptGarages scriptGarages;             // typed garage definitions and inactive safehouse locks
    Markers markers;                         // the mission markers in the world (iPosition's shapes)
    void stepBlips();                        // the radar blips' pop-in, once a frame
    int16_t blipStagger_ = 0;                // cAreaManager +8: how long the next new blip waits to pop in
    // The props around the camera: draw = false collects their lights for the world renderer, true draws them.
    void renderProps(const WorldCamera& cam, bool draw);
    void renderModels(const WorldCamera& cam, int passes);   // PropLibrary::Pass: the props, vehicles and projectiles
    void renderGroundMarks();
    void renderCharacters();
    void renderEffects(const WorldCamera& cam);
    void updateCityEmitters();               // cCityEmitters: steam and fountains from the cells around the player
    void updateWorldObjects();               // city emitters, fountains and knocked-over props
    // cPed::Damage's blood: count calls of cGeneralParticleController::AddBlood for a victim at pos
    void addBlood(const int32_t pos[3], int count);
    // cGeneralParticleController::AddSpark / AddSteamCloud
    void addSpark(const int32_t pos[3], const int16_t dir[3], uint8_t life, bool useAngle, int16_t angle, bool jitter,
                  uint16_t colour, uint16_t colourRand, int16_t scale);
    void addSteamCloud(const int32_t pos[3], uint16_t colour, int16_t scale);
    // cGeneralParticleController::AddVehicleShrapnel: one flake of 20 frames in colour (its size from dir)
    void addVehicleShrapnel(const int32_t pos[3], const int16_t dir[3], uint16_t colour);
    // cVehicleModelInstance::GetShrapnelColour: colour 6 of the car's palette (resource gGameDir[5]), 0x7C1F without it
    uint16_t shrapnelColour(const Vehicle& car) const;
    std::vector<uint8_t> vehiclePalettes;    // cVehicleInfoManager +0x18: 16 RGB555 colours a palette
    std::map<int, std::vector<class Emitter*>> cityEmitters;   // cell key -> its emitters
    std::map<int, std::vector<std::unique_ptr<Fountain>>> fountains;   // cell key -> its fountains (type 1)
    WaterCannon fireTruckCannon;             // cFireTruck's CWaterCannon (vehicle 6)
    bool resprayPlayerCar(int cost = 200);   // GarageHandler::DoneRespray (Pay 'n' Spray)
    int lastResprayGarage_ = -1;             // prevents re-triggering Pay 'n' Spray until leaving the garage
    PropDynamics propDynamics;               // street furniture knocked over by vehicles
    PedSprites pedSprites;
    FollowPedCam camera;
    Player player;
    std::vector<VehicleInfo> vehicleInfos;   // resource 1994
    std::vector<Vehicle> cars;
    // The scripts' goto orders, by the car's uid (Vehicle::SetGoTo, thread 0 of its hub): carControls runs them. What is
    // here outlives the script's handle on the car, as the hub's order does. (Before `mission`, whose handles let go last.)
    std::map<uint32_t, VehicleGoTo> carGoTos;
    std::vector<Boat> boats;                 // cBoat entities (Bateaux B: they appear on the water and float)
    int playerCar = -1;                      // the car the player drives (index into cars), -1 = on foot
    int playerSeat = 0;                      // shared vehicles: 0 drives, 1..3 ride as passengers
    MultiplayerWorld multiplayerWorld;
    FollowCarCam carCam;
    int playerBoat = -1;                     // the boat the player drives (index into boats), -1 = none (Bateaux D)
    FollowBoatCam boatCam;                   // cFollowBoatCam: the camera while the player drives a boat
    bool enterPressed = false;               // the enter/exit button this frame

    int spawnCar(int infoId, const int32_t pos[3], int16_t heading, int palette = -1);   // index or -1
    int spawnBoat(int infoId, const int32_t pos[3], int16_t heading, int palette = -1);  // a boat (type 2), on water
    // The spawn menus (the mods' spawn_vehicle, the dev menu): a boat put on open water near `from`, the nearest spot
    // ahead of `heading` first, facing it. Index or -1 when there is no open water within 60 units. Tooling, not a
    // routine of the original (it creates boats from mission scripts and cAmbientBoatManager only).
    int spawnBoatNear(int infoId, const int32_t from[3], int16_t heading);
    bool openWater(float x, float y, float radius);   // water under the point and all round it at radius
    // a boat's frame: cVehicle::Process -> cBoat::Act with its yoke, the water splash it raised, then the integrator
    void stepBoat(Boat& b);
    struct BoatYokeSpan { int from = 0, to = 0; int32_t throttle = 0, steer = 0; };
    std::vector<BoatYokeSpan> scriptedBoatYoke;   // testing: every boat's yoke over these frames (--boat-yoke)
    int boatFrame = 0;                            // frames stepped, for scriptedBoatYoke
    bool removeCar(int index);               // maintains task/player indices, releases effects and emits removal
    CarGenManager carGens;
    RoadNetwork roads;   // ai.bin
    Traffic traffic;
    Pedestrians peds;                        // random pedestrians on the pavement network
    Weather weather;                         // weather changes, rain and lightning (weather.cpp)
    WeaponManager playerWeapons;             // the player's cWeaponManager (weapons.cpp)
    BulletTraces traces;                     // cBulletTraces
    MuzzleFlashes muzzleFlashes;             // cMuzzleFlashes
    BloodEmitter* blood = nullptr;           // LocalGeneralParticles' cParticleEmitterBlood
    SparksEmitter* sparks = nullptr;         // its cParticleEmitterSparks
    ShrapnelEmitter* shrapnel = nullptr;     // its cParticleEmitterShrapnel (AddVehicleShrapnel)
    SteamEmitter* steamClouds = nullptr;     // its cParticleEmitterSteam (AddSteamCloud)
    SkidSmokeEmitter* skidSmoke = nullptr;   // its cParticleEmitterSkidSmoke (AddSkidSmoke)
    void addSkidSmoke(const int32_t pos[3], const int16_t velocity[3], bool dark);   // AddSkidSmoke
    Fires fires;                             // cFire
    Smokes smokes;                           // cSmoke (fire style 5, water explosions)
    SniperScope scope;                       // cPlayerAsSniper / cSniperCam
    Stats stats;                             // gStatsManager (cStatsManager)
    WantedManager wanted;                    // the player's wanted level (cPlayer +0x400, wanted.h)
    DeathScreen deathScreen;                 // Gui::cDeathArrestApp (deathscreen.h)
    static constexpr uint32_t kPlayerOnFoot = 0xFFFFFFFFu;   // Vehicle::lastDamagedBy: the player himself
    // crimes.cpp: cops seeing the player and cWantedManager::Process (from updatePopulation, as cPlayer::Process
    // runs it just before cPopulationManager::Update); the player's crimes against a ped (sDamageInfo type, after
    // the damage), against a cop car (cVehicle::HandlePlayerCrime; sourceCar 0 = the player on foot) and jacking
    void updateWanted();
    void pedCrime(const Pedestrians::Ped& victim, int damageType);
    void copCarCrime(Vehicle& car, int damageType, int damage, uint32_t sourceCar);
    void jackCrime(const Vehicle& car);
    uint32_t arrestingCop = 0;              // cPlayer::ArrestingCop, a stable pedestrian handle
    bool arrestGrabbed = false, arrestStopVehicle = false;
    bool arrested() const { return arrested_; }
    bool policeRestartsAvailable() const { return !restart_.police.empty(); }
    bool beginArrest(uint32_t cop);         // cPlayer::Arrested, after the arrest task's countdown
    PlayerTargeting targeting;               // the player's auto-aim (cPlayerSensorCone, targeting.cpp)
    // cPlayer +0x112C: the player's money, 0 .. 99,999,999 (a new game starts with none)
    int32_t money = 0;
    void giveMoney(uint32_t amount);         // cPlayer::GiveMoney
    void takeMoney(uint32_t amount);         // cPlayer::TakeMoney
    bool giveWeapon(int type, int ammo, bool replace);   // cPlayer::GiveWeapon: counts the weapons picked up
    bool damagePlayer(int amount);           // PC (multiplayer mods): a hit another player's game reports
    bool playerFiring = false;               // the fire button is held on foot this frame (multiplayer mods)
    Pickups pickups;                         // gPickupManager (pickups.h)
    DumpsterManager dumpsters;               // gDumpsterManager (dumpsterapp.h)
    Projectiles projectiles;                 // grenades, molotovs, flashbangs, mines and rockets (projectiles.cpp)
    int weaponCycle = 0;                     // input: -1 previous / +1 next weapon this frame
    bool flyKickPressed = false;             // input: special-melee (fly-kick) pressed this frame
    // padplay.cpp: a controller's presses while playing, and the weapon wheel's from it
    void padPlay(int16_t inputYaw);
    void padWheelButton();
    int playKey(int k) const;
    bool padOwnsKey(int k) const;
    // mods (PC aiming): fire at this world point instead of along the facing; the upper body turns to it
    struct AimOverride { bool on = false; int32_t target[3] = {0, 0, 0}; } aimOverride;
    bool screenToWorld(float x, float y, int width, int height, float out[3]) const;   // the drawn camera's ray
    bool worldToScreen(const float p[3], int width, int height, float out[2]) const;   // false: behind the camera
    // The player's view of the world for the game logic (localarea.h): the frame scheduler, the loaded sectors,
    // the camera frustum and the cLocalAreaKnowledge pavement links.
    FrameScheduler scheduler;
    WorldSectors sectors;
    CameraView view;
    LocalArea localArea;
    FrameScheduler::Schedule pedSchedule, carSchedule;   // cPopulationManager +12 (peds) / +14 (vehicles)
    void updateView();                       // cBaseCam::RecalculateMatrix of the game camera
    void updateHudText();                    // the HUD's texts and boxes, and what touches them (HUDText::UpdateText)
    void processNavigationText();            // local zone transition and its misc caption, before physics
    void updateSectors();                    // the held sector and cPlayer::UpdateCriticalArea
    void updatePopulation();                 // cPopulationManager::Update
    void updatePopulationAtFocus();          // one bounded generation pass, selected host/client interest
    const int32_t* populationPosition() const { return populationOverride_ ? populationCentre_ : player.pos; }
    void collectSectors();                   // cWorld::GarbageCollection: deletes what is in unloaded sectors
    int pedPopulation() const;               // cPlayer::GetPopulation(network 1)
    int carPopulation() const;               // cPlayer::GetPopulation(network 0)
    // cPlayer::GetPopulation(network 0) as sPopStats: the vehicles by their driver's ped type (cVehicle +0x964; 1
    // for a car without one). Returns the total.
    int carPopulationByType(int out[20]) const;
    bool forceFreeVehicle(bool cops = false);   // cGlobalPopulationManager::ForceFreeVehicle(false, cops)
    int randomPalette(const VehicleInfo& info) const;
    uint16_t cameraYaw() const;
    uint32_t nextUid = 1;
    bool populationOverride_ = false;
    int32_t populationCentre_[3]{};
    uint32_t populationCursor_ = 0, populationFrame_ = 0;
    bool canSee(const int32_t pos[3], float radius) const;   // the drawn camera's frustum (rendering only)
    void spawnGenerated(int infoId, const int32_t pos[3], int16_t heading, int palette);   // cCarGenManager -> CreateRandomCar
    void focus(int32_t out[3]) const;           // the player (or his car)
    void viewCamera(WorldCamera& cam) const;    // the active camera
    void removeFarCars();                       // cVehicle::ShouldBeDestroyed
    void enterOrExit();
    // getting in and out (cGetInVehiclePlayer / cNewGetInVehicle, cExitCarPlayer / cExitCar): the ped walks to the
    // door, the door opens, the get-in animation slides him into the seat; getting out brakes first, opens the door
    // and plays the get-out animation.
    struct CarTask {
        enum Op { None, GotoDoor, OpenDoor, SlideIn, Braking, ClimbOut, LeaveBoat } op = None;
        int car = -1, seat = 0;
        int door = 0;                   // the door spawn point walked to (bikes: the nearer side)
        int32_t off[3] = {0, 0, 0};     // attached offset (car space)
        int16_t heading = 0;            // attached heading (relative to the car)
        int16_t vel[3] = {0, 0, 0};     // cOneShotAnimationTask::AddConstantVelocity, per frame
        int32_t end[3] = {0, 0, 0};     // get out: where the ped ends up (car space)
        bool jacked = false;            // the jack crime has been registered (cNewGetInVehicle::HandleJackCrime)
        bool shuffle = false;           // plan {6, 1}: in by the passenger door, then across to the driver's seat
        int32_t waypoints[3][3]{};       // multiplayer passenger approach, in the moving car's local frame
        int waypointCount = 0, waypointIndex = 0;
        bool boat = false;              // `car` indexes boats (a boat's getting in or out)
        bool onCar(int index) const { return op != None && !boat && index == car; }   // busy with cars[index]
        int exitState = 0, exitOp = 0;  // cExitCar for a boat: its state (+0x2C) and exit op (+0x24)
    } task;
    // A boat (Bateaux D): getting in (cNewGetInVehicle), the player's yoke (cPlayer::FillInDrivingYoke) and getting
    // out (cExitCarPlayer / cExitCar)
    void startEnterBoat(int index);
    bool boatDoorClear(const Boat& b, int seat);   // the world part of cVehicle::IsDoorValid, its boat branch
    void finishEnterBoat(Boat& b);
    void startExitBoat();
    bool tickBoatTask(bool stickHeld, int16_t stickHeading);
    Boat::Controls boatControls();                // cPlayer::FillInDrivingYoke's fields cBoat::Act reads
    bool boatExitValid(const Boat& b, int op, bool boatRule);   // cExitCar::CheckExitValidity
    // cExitCar::CanGetOutOfCarInThisPosition
    bool boatExitClear(const Boat& b, int op, const int32_t seat[3], const int32_t exit[3], bool boatRule);
    int boatExitOp(const Boat& b);                // cExitCar::GetExitOffset's plan: the first valid exit op
    void startEnter(int target = -1);
    int vehicleToEnter(int target = -1, int* boat = nullptr) const;   // FindSuitableVehicles: the nearest he can get in, or -1 (`boat`: a boat is nearer)
    void carDoorTarget(int32_t out[3]);   // next approach waypoint, then the actual door
    bool doorClear(const Vehicle& c, int seat);   // the world part of cVehicle::IsDoorValid
    void finishEnter(Vehicle& c);                 // cNewGetInVehicle::RunPostEnterSeat for the player
    void startExit();
    bool tickTask(bool stickHeld, int16_t stickHeading);   // true while the task drives the player
    const Model* carModel(int infoId);
    uint32_t frame = 0;
    bool clockRunning = true;
    float speedScale = 1.f;              // mods: player speed on foot and in a vehicle
    float gameSpeed = 1.f;               // mods: simulation speed (the clock follows it)
    float renderDistance = 120.f;        // units of city loaded around the camera (the game: one block ring)
    void setRenderDistance(float units);
    void shakeNearExplosion(const int32_t pos[3]);
    void cameraShake(float out[3]) const; // interpolated world-space offset for custom cameras
    void addPropExplosion(const int32_t pos[3], int16_t scale = 4096); // Smash2's generic type-zero blast
    // Explosion::AddExplosion for the weapons: 0 grenade, 1 mine, 3 rocket (all cExplosionGeneric),
    // 2 cExplosionMolotov, 5 cExplosionFlashBang
    void addWeaponExplosion(const int32_t pos[3], int type, int16_t scale = 4096);
    // Explosion::AddExplosion for types 6 (big vehicles) and 7 (petrol pumps): a cExplosionBigVehicle, whose
    // clouds drift along the velocity when it is faster than about 0.6 units a second
    bool addBigExplosion(const int32_t pos[3], int type, int16_t scale, const int32_t velocity[3]);   // false: a duplicate
    // Explosion::AddExplosion for type 11: a cExplosionHotDog, a gas jet along the (normalised) velocity, or
    // straight up when the velocity is tiny, that bursts after about two seconds
    void addHotDogExplosion(const int32_t pos[3], const int32_t velocity[3]);
    // Explosion::AddExplosion for types 8 and 9: a cExplosionWaterSplashPed. sourceMass: the mass of the physical
    // entity that fell in (scale 4 x mass, at most 3), or -1 for none (scale 2 for type 8, 1 for type 9). Nothing
    // happens while ten splash emitters are alive.
    // projectileOwner: the splash's entity is a projectile (ClassId 0x13..0x21: a grenade 0x1B, a molotov 0x1C)
    void addWaterSplash(const int32_t pos[3], int type, const int32_t velocity[3], int32_t sourceMass,
                        bool projectileOwner = false);
    // Explosion::AddExplosion(source, pos, 10, ...): a cExplosionWaterExplosion (a grenade going off in water)
    void addWaterExplosion(const int32_t pos[3]);
    // cVehicle::KnockOffDriver(source, dir): the driver warped out at the vehicle and given its type-21 hit
    void knockOffDriver(Vehicle& car, const int32_t dir[3]);
    void pullPlayerOutOfCar();           // Gui::cSinkingCarApp::PullPlayerOutOfCar -> cVehicle::RemovePed
    void processPlayerInVehicle();       // cPlayer::Process: alarming-car crime 0xC + free-roam sinking car trigger
    bool allowSinkingCarAutoStart = true;   // cPda +0x1745 (PDAImpl::AllowSinkingCarMinigameAutoStart)
    // cVehicle::SignalPossibleTakeDown: true when the car was taken down (cVehicle::SetTakenDown, cPlayer::OnTakeDown)
    bool signalPossibleTakeDown(Vehicle& car, bool force);
    static bool signalTakeDownHook(Vehicle& car, bool force, void* game) {
        return static_cast<Game*>(game)->signalPossibleTakeDown(car, force);
    }
    void onTakeDown(uint32_t vehicleUid = 0, bool pretend = false);   // cPlayer::OnTakeDown (cMiniHud::OnTakedown + cWantedManager::OnTakeDown)
    // The script processes' HandleDataEvent(cTakeDownDataEvent) for a car with a pretend level (the event's +0x20): called
    // at once, in cPlayer::OnTakeDown, not queued
    CallBackList pretendTakeDowns;
    // What a script waits for from the player's own listener (script::ScriptPlayer's When...): cPedListener +0x2C6 the wanted
    // level changed, +0x2D2 the stars flash in a no-crime period, +0x2CE it is over, +0x2EA the radar turned blue, +0x306 a
    // police bribe collected
    struct PlayerListener { CallBackList wantedChanges, wantedFlashes, noCrimeSucceeded, radarBlue, policeBribe; } playerListener;
    // cSmoke::CreateSmoke(owner, pos, life, colour): a cSmoke of its own (not a vehicle's) at pos
    void createSmoke(const int32_t pos[3], int16_t life, int8_t colour);
    void enableExplosionRadiusCheck(bool enable) { explosionRadiusCheck_ = enable; } // native script switch; off at Reset
    struct FreeCamera { bool on = false; WorldCamera cam; } freeCam;   // mods: replaces the game camera
    // cutscenes (cutscene.cpp): the playing sequence (cSequenceManager), its camera and the comic overlay
    std::shared_ptr<Sequence> sequence;
    SequenceCamera seqCamera;
    ComicScreen comic;
    bool cutscene = false;               // CameraImpl::StartCutscene: no HUD and no player control
    // a mission's StartCutscene that spans several sequences: cutscene stays on (and the sequence camera where the
    // last one left it) between them
    bool scriptCutscene = false;
    // cScriptSequenceBase::LoadSequence + cSequence::Play: null when the file is missing. The callbacks set on it
    // before the first tick fire from frame 0 on.
    // cScriptSequenceBase::PlaySequence -> cSequence::Play: bars is CameraImpl::StartCutscene's (1 in every kena01 call)
    Sequence* startSequence(const std::string& name, bool loop = false, bool bars = true);
    std::shared_ptr<Sequence> loadSequence(const std::string& name);   // the two halves of startSequence
    Sequence* playSequence(std::shared_ptr<Sequence> seq, bool loop = false, bool bars = true);
    // cSequence::SetSceneMusicAndStart: this eAmbience at once, until the sequence stops (nothing without a sequence)
    void setSceneMusicAndStart(Sequence* seq, int ambience);
    void setFirstCamera(const Sequence& seq, int frames);   // before it plays: the camera goes to its first key
    void stopSequence();
    void updateSequence();               // cSequenceManager::Update, at the start of each game frame
    void unloadSequence();   // a stopped 2D sequence's app goes (cSequence::UnLoad): the city renders again
    void renderCutscene(int width, int height);
    void renderMissionHud(int width, int height);
    void renderHudAndText(int width, int height, bool hudShown);
    void gameCamera(int32_t eye[3], uint16_t& yaw, uint16_t& pitch) const;   // the camera updateView builds
    // What cRadar::GetScreenSpaceFromWorldSpace asks the player's camera for the top-screen blips: the x and y it
    // measures from (cBaseCam::GetTargetEntity's position, or the camera's own when ShouldTopScreenBlipsUseTarget is
    // false, as the sniper's is), whether it is cSniperCam and its fov. False for the cameras whose follow entity
    // (cBaseCam +0x120) the port does not hold.
    bool topScreenCamera(int32_t reference[2], bool& sniper, int16_t& fov) const;
    bool cutsceneKey(int scancode);      // a tap moves on, Escape skips (the hold to skip)
    script::CutsceneBookend cutsceneBookend;   // gpCutsceneBookend (before `mission`, which lets go of it when it ends)
    // missions (mission.h): the running script, the screen fade, its objective line and radar blips
    std::unique_ptr<Mission> mission;
    bool startMission(const std::string& name, const std::string& scene = {});   // false: no such mission, or scene of it
    ScreenFade screenFade, secondaryFade; // player +114C/+1168; the Android game renders the first state
    GlobalFader globalFader;
    // cCamera's widescreen bars (+0xD the way they are going, +0x10 how far): cCamera::SetWideScreeneffect from
    // CameraImpl::StartCutscene (bars on when asked) and EndCutscene (off); cCamera::Update moves them a tenth a
    // frame, and cCamera::DrawWideScreenBars draws them while they are out at all, black at that alpha
    struct Widescreen {
        int8_t dir = 0;
        float amount = 0.f;
        void set(bool on) { dir = on ? 1 : -1; }
        void update() {
            if (!dir) return;
            amount = std::fmaf((float)dir, 0.1f, amount);
            if (amount <= 0.f) { amount = 0.f; dir = 0; }
            else if (amount >= 1.f) { amount = 1.f; dir = 0; }
        }
    } widescreen;
    void renderWidescreenBars(int width, int height) const;
    ControllerInstructions controllerInstructions;   // cIPhonePad's, at the bottom of the screen
    HudText::Hud hudText;                // HUDText: g_ObjectiveText and g_HelpText in g_DynamicHud
    ContextHelp contextHelp;             // gpContextHelp: the help box's owner
    TripSkip tripSkip;                   // gpTripSkip: the drive a second try may skip
    SaveGame saveGame;                   // cSaveGameMgr / SaveGameImpl
    TradeManager trade{saveGame};        // gTradeManager: the player's and the stash's drugs
    Emails emails{saveGame};             // PDAImpl's emails, Gui::cEmailManager and the new mail icon
    GpsRoute gps;                        // cGPS (gRadar + 0xA0): the route on the radar
    Safehouses safehouses;               // cSafehouseManager and its handler (the save at the safehouse)
    ScriptSwaps scriptSwaps;             // cScriptSwapManager
    ActStructure actStructure;           // gpActStructure: the wanted cap and the defaults between missions
    // SaveGameImpl::HelpDisplayed(id[, set]): the bit for each help shown once a game (the save's script section)
    bool helpDisplayed(int id) const { return saveGame.helpDisplayed(id); }
    void setHelpDisplayed(int id, bool shown = true) { saveGame.setHelpDisplayed(id, shown); }
    // CScriptMain::Setup: the newer save (SaveGameImpl::TryAutoLoad) where KEN_A01 is passed starts at its
    // safehouse; otherwise a new game, with the first mission
    void newGameOrLoad();
    // HUDText::DisplayWinLose ("MISSION PASSED" / "MISSION FAILED") as the mission's end shows it
    void showWinLose(const std::u16string& text, int frames);
    SinkingCar sinkingCar;               // the sinking-car minigame (cSinkingCarApp), over everything while it runs
    TouchScreen touchScreen;             // gTouchScreen: the left mouse button is its pointer 1
    void hotwireOver(uint32_t uid, int cls, bool success, bool quit);   // cPlayerInVehicleHotwire::OnFinished for the car uid
    void updateTouch();                  // UpdateTouch, for the mouse and the fingers
    bool minigameKey(int k);             // PC extra: a key while a minigame runs
    TouchPad touchPad;                   // gIPhonePad: the on-screen buttons and stick, with fingers of their own
    void flashButton(int button, int times) { if (touchControlsShown()) touchPad.flashButton(button, times); }
    // the throw a finger is aiming: its direction in the world (20.12) and power, 0..128
    bool touchThrow(int32_t dir[2], int32_t& power) const;
    bool touchPointerDown = false;       // (the pointer's button as UpdateTouch saw it last frame)
    bool pdaTouchPrev_ = false;          // the PDA shell's own mouse-as-touch pressed-edge latch (handleTouch)
    // cGenericPlayerMiniGameTask for the sinking car: the app with the game's sound, fade and splash; drowned, the
    // player dies (cSinkingCarApp::Process state 5). done(escaped) runs after SetFinished.
    bool startSinkingCar(int style, std::function<void(bool escaped)> done = nullptr);
    // the dumpster search (dumpsterapp.h): cDumpsterManager::LaunchDumpster's ScriptPlayer::SetDumpsterStart gives the
    // player the minigame task that runs the app (startDumpster); each frame the app on the PDA (processDumpsterApp).
    // dumpsterSprites: SS_Dumpster.bin (read from the WAD the first time it is needed).
    DumpsterApp dumpsterApp;
    std::vector<SpriteDef> dumpsterSprites;
    void initDumpsters();                                 // the manager's and the GUI's hooks (init)
    void startDumpster(bool randomStuff, int16_t heading);
    void processDumpsterApp();
    // sabotaging an engine (enginesabotage.h): ScriptPlayer::SetEngineSabotageStart, the app each frame, and its end
    EngineSabotageApp engineSabotage;
    void startEngineSabotage(const CallBack& complete);
    void processEngineSabotage();
    void closeMiniGamesAndLoadHud();
    // the running PDA app on the window layer: its container (cPda's input goes to it) and ortho mode (cPdaApp +0x128)
    Gui::ContainerWnd* pdaWindow();
    int pdaOrtho() const;
    // hotwiring (hotwiring.h): the app while the player sits in a car that needs it (cPlayerInVehicleHotwire);
    // cHotWire's record: the vehicle types learnt and the successes a class (at most 15); a mission's
    // ScriptPlayer::WhenSucceedsHotwire / WhenFailsHotwire (onHotwire) and SuppressHotwireTimelimit
    HotWiring hotwiring;
    // dev-menu visual minigames (PC addition): the ported safe-cracking / drug-van-slash logic drawn with the game's
    // own loaded sprites, started from the dev menu's Minigames+ page.
    SafeCrackingView safeCrack;
    DrugVanSlashView drugVanSlash;
    void startSafeCrack();
    void startDrugVanSlash();
    bool safeCrackOn_ = false;    // the safe-cracking view is active (its logic exposes no active() flag of its own)
    bool mgPrevDown_ = false;     // the previous mouse-button state, to turn the mouse into down/move/up for a view
    // cMinigameCam: the active camera while a minigame has it (it replaces the driving camera)
    MinigameCam minigameCam;
    void startMinigameCam(int32_t scale);   // cHotWiringApp::Init_*Mode: along the view's right vector
    // the view of the camera being switched away from in a car: the minigame camera's while it is the active one
    // (cCamera::SwitchToCam deletes it), else the driving camera's
    void leaveCarView(int32_t eye[3], uint16_t& yaw, uint16_t& pitch, uint32_t& blockedFrames);
    bool gameCameraForced() const { return seqCamera.active || minigameCam.active(); }   // over a mod's free camera
    // cCamera::SwitchToCam / RestoreCam over one frame: the player's own camera (driving or on foot) takes over the
    // minigame camera's view (cHotWiringApp::Shutdown when hotwired; EndCutscene(1, true))
    void restoreCam();
    void leaveFootView(int32_t eye[3], uint16_t& yaw, uint16_t& pitch);   // the on-foot view a new camera starts from
    void playerFollowPoint(int32_t out[3]) const;   // the player cPed's position (in a car: its seat)
    uint32_t hotwireLearnt[4] = {0, 0, 0, 0};
    uint8_t hotwireAttempts[4] = {0, 0, 0, 0};
    std::function<void(bool success)> onHotwire;
    bool suppressHotwireTimer = false;
    void updateHotwire();   // cPlayer::ApplyDefaultOrders' hotwire task, once a frame
    std::vector<RadarBlip> blips;
    PopulationSettings population;       // what the script set of cPopulationManager
    script::State script;                // the scripts' callbacks and markers; after all it touches, so that it goes first
    script::MissionGarages missionGarages;   // GarageManager's live handlers
    bool exitCarDisabled = false;        // cPlayer +0x1184 bit 15 (ScriptPlayer::SetDisableExitCar): cExitCarPlayer does nothing
    uint32_t scriptDrive = 0;            // the car whose goto (carGoTos) drives the player in it; 0 none
    static constexpr int kPluginBlips = 0x40000000;   // ids from here on are the plugins' (set_radar_blip)
    // HUDImpl::DisplayObjective(id, 0, 210, true, true, ..) as the missions call it: the queue cleared first
    void showObjective(const std::u16string& text, int frames = 0xD2);
    void addBlip(const int32_t pos[3], uint32_t rgba, int id, int marker = -1);   // marker: eMarkerRepresentation
    // CreateChevron(marker, pos, degrees, type, palette, style): a blip whose world marker is an sMarkerChevron, in
    // the colour HUDImpl::ChangeBlipStyle gives the palette (palette - 5), on the radar for styles 0 and 1
    void addChevron(const int32_t pos[3], uint32_t rgba, int id, int degrees, int type, int palette, int style,
                    int32_t size = 0x2000);
    void removeBlip(int id);
    std::u16string mainText(int id) const;   // e_main.gxt
    std::u16string pdaCoText(uint16_t id) const;  // e_pda_co.gxt (AppText PDA_CO): PDA Contacts address strings
    std::u16string pdaText(uint16_t gid) const;   // e_pda.gxt (AppText PDAText) by global id: index = gid - 0x52f
    // ScriptPlayer::HasDeathArrestBeenExecuted: wasted or busted until the death watcher is done
    bool deathArrestExecuted() const { return deathTimer_ >= 0; }
    // WorldImpl::CreateDynamicProp for scripts: a prop model (ePropModel = the prop definition) placed by the
    // mission, turned by SimpleMover::SetHeading / SetPitch (65536 = a full turn), drawn with the world
    struct ScriptProp { int id, prop; int32_t pos[3]; uint16_t heading; int16_t pitch; };
    std::vector<std::unique_ptr<Contrail>> contrails;   // FXImpl::CreateContrail for scripts
    // a mission driving things itself: cars (Vehicle::SetGoTo's yoke), the player walking (Ped::SetGoTo +
    // SetWalking) and the player held in a one-shot animation (Ped::SetPlayAnim)
    std::map<uint32_t, Vehicle::Controls> scriptCarControls;
    struct ScriptWalk { bool on = false; int32_t target[3] = {0, 0, 0}; bool walking = true; } scriptWalk;
    bool scriptAnim = false;
    Vehicle::Controls carControls(Vehicle& car);   // its order's, else a script's, else the traffic AI's
    // A script's cDirectVehicleControl on a vehicle (on its driver's orders, when someone drives it): it works the
    // controls until it is done. Vehicle::SetStop(false) on thread 0, Vehicle::SetTempAction on thread 2, above the
    // vehicle's own orders, which carry on after it; both only with a driver in it, as at each of kena01's calls.
    std::map<uint32_t, DirectVehicleControl> directControls;
    // Vehicle::SetStop: now - cPhysical::DeadStop, then a cIdle (nothing on the controls); else a Stop order (a
    // cIdle too for vehicle class 0x2C, which no caller here stops)
    void setStop(Vehicle& car, bool now);
    void setTempAction(Vehicle& car, DirectVehicleControl::Action action, uint32_t frames);   // Vehicle::SetTempAction
    void clearCarOrders(const Vehicle& car);   // Vehicle::ClearAllOrders
    VehicleGoTo& newCarGoTo(Vehicle& car);     // thread 0's order goes and the car is under physics: set the goto on this
    // Vehicle::SetWandering(true, flags, factor) for thread 0. False: no driver to give the order to.
    bool setCarWandering(Vehicle& car, uint32_t flags, int32_t factor, int speed);
    static constexpr int kScriptFountains = -1;         // fountains' key for FXImpl::CreateFountain from scripts
    std::vector<ScriptProp> scriptProps;
    bool garageDoor(int garage, Collision::Prop& out);   // its door, when the world has it
    std::vector<std::shared_ptr<DoorProp>> doors;   // WorldImpl::CreateDoor for scripts (processed with the props)
    ScriptProp* scriptProp(int id);
    void removeScriptProp(int id);
    void renderScriptProps();
    bool uiPaused = false;               // a full-screen app (the radio) has paused the game
    // A panel of the game that is used with the pointer is up: the pause screen, the radio, the weapon wheel, the
    // developer menu, the hotwiring and sinking-car minigames. A mod's mouse look gives the cursor back for it.
    bool cursorNeeded() const;
    bool touchControlsShown() const;   // by themselves while a finger is what was used last; always, if set so
    // The original HUD pause screen, opened by the PC binding Esc / controller Start.
    bool pauseOpen = false;
    PauseScreen pauseScreen;
    PcSettings pcSettings;
    DeviceText::Settings deviceText{pcSettings};   // PC extra: the keys and the layout the help texts name
    bool quitRequested = false;
    bool startupScreens = true;          // init holds the legal splash and the loading app (off for shot tests)
    void setPause(bool open);
    bool pauseKey(int scancode);
    void renderPause(int W, int H);
    bool interpolate = true;             // PC: draw between the last two 30 Hz ticks (interpolation.cpp)
    float renderAlpha = 1.f;             // how far the display frame is between them, 0..1
    struct ControlYaw { bool on = false; int16_t yaw = 0; } controlYaw;  // mods: on-foot input relative to this yaw
    float fovOverride = 0.f;             // mods: vertical field of view in degrees, 0 = the camera's own
    // mods: the look of the picture (CtwRenderStyle); the defaults are the game's own (postfx.cpp)
    struct RenderStyle {
        float lightPools = 0.f, headlightPools = 0.f, tint[3] = {1.f, 1.f, 1.f};
        float sepia = 0.f, saturation = 1.f, contrast = 1.f, brightness = 0.f, vignette = 0.f;
        bool graded() const {
            return sepia > 0.f || saturation != 1.f || contrast != 1.f || brightness != 0.f || vignette > 0.f ||
                   tint[0] != 1.f || tint[1] != 1.f || tint[2] != 1.f;
        }
    } renderStyle;
    void applyGrade(int width, int height);   // postfx.cpp: the colour grade of renderStyle over the drawn world
    bool showDebug = false;              // the debug overlay (the F3 menu's Overlay page)
    bool showCollision = false;          // collision and road diagnostics drawn in the world (same page)
    DevMenu devMenu;                     // F3: the developer menu (devmenu.h)
    // the game reads the keyboard: no mod text field or menu has it, and the developer menu is closed
    bool gameKeyboard() const;
    float fps = 0.f;                     // display frames per second, smoothed (the debug overlay)
    bool scriptedInput = false;          // testing: use scriptedMove instead of the keyboard
    float scriptedMove[2] = {0, 0};
    int scriptedState = 2;               // Player::MoveState while scripted input moves
    bool scriptedFire = false;           // testing: hold the fire button
    bool scriptedThrow = false;          // testing: hold the throw (secondary weapon) button
    std::string dataDir, modsDir;
    bool sprintHeld_ = false;
    GamepadButtons padButtons_;          // the original's cPad words, its throw and its lock (controlwrapper.h)
    GamepadThrow padThrow_;
    GamepadLock padLock_;
    int32_t padThrowDir_[2] = {0, 0};
    uint8_t padBehind_ = 0;              // the yoke's +0xC6: 2 asks for the camera behind the player
    bool padStops_ = false, padWheelHeld_ = false, padMapHeld_ = false, padKickHeld_ = false;
    bool burnoutHeld_ = false;           // the PC's burnout button (accelerate + brake) was down last frame
    int scriptedDrive = 0;               // testing: 1 = hold throttle, -1 = hold brake/reverse
    int scriptedSteer = 0;               // testing: -1 left, 1 right
    int scriptedHandbrakeFrame = -1;     // testing: hold the handbrake from this frame on
    int scriptedBurnoutFrom = -1, scriptedBurnoutTo = -1;   // testing: hold the burnout button over these frames
    std::vector<int> scriptedEnterFrames;   // testing: press enter/exit on these frames
private:
    std::map<int, std::unique_ptr<Model>> models_;
    RestartTables restart_;
    struct Explosion {
        int32_t pos[3]; int delay; int type = 4; bool fired = false; int16_t scale = 4096;
        // cExplosionBigVehicle (types 6 and 7): +0xA0 counter, +0xA4 state, +0xAC heading, +0xAE moving
        int32_t counter = 0; uint8_t state = 0; int16_t heading = 0; bool moving = false;
        int16_t dir[3] = {0, 0, 0}; int sfx = -1;   // cExplosionHotDog (type 11): +0xAC jet direction, +0xA6 sound
    };
    std::vector<Explosion> explosions_;
    bool explosionRadiusCheck_ = false;
    bool queueExplosion(const Explosion& explosion);
    void processVehicleDeaths();
    void processKnockOffs();             // cVehicle::KnockOffDriver for the vehicles that asked for it
    void processVehicleReactions();      // the occupants' reactions to collision damage (Vehicle::hitBy)
    void affectExplosion(const Explosion& explosion);
    void affectBlast(const struct ExplosionBlast& blast);   // cBaseExplosion::AffectEntities
    // cBaseExplosion::DazeEntities: the people within reach (a squared distance, Q12) take a daze of up to `strength`
    void dazeEntities(const int32_t at[3], int32_t radius, int32_t reach, uint32_t strength);
    void processBigExplosion(Explosion& explosion);         // cExplosionBigVehicle::Process
    void processHotDogExplosion(Explosion& explosion);      // cExplosionHotDog::Process
public:
    // The end of cVehicle::Damage: GetReaction(cSimpleMover::GetAction(info), source) for the vehicle's driver, for
    // damage of sDamageInfo type `type` (a collision, 8, only from gAggBigHit = 12 on). The source is the player
    // (sourceCar 0) or a vehicle (its uid); at: where the threat is.
    void vehicleReaction(Vehicle& car, int type, int damage, uint32_t sourceCar, const int32_t at[3]);
private:
    void processSplashExplosion(Explosion& explosion);      // cExplosionWaterSplashPed::Process
    void processWaterExplosion(Explosion& explosion);       // cExplosionWaterExplosion::Process
    struct Smoke {                       // a cSmoke made by CreateSmoke (vehicles keep their own)
        SmokeEmitter* emitter = nullptr; // +0x98
        int32_t pos[3];
        int16_t life;                    // +0xA0 (negative: for ever)
        int8_t colour;                   // +0xA2 (-1: no puffs)
        bool dead = false;
    };
    std::vector<Smoke> smokes_;
    void processSmokes();                // cSmoke::Process for each
    unsigned explosionParticleCount(const int32_t pos[3]) const;
    void finishShortFrame();             // the effects, sound and plugin updates of a frame that ends early
    void processTimeCycle();
    void drawDebug(int width, int height);   // F3 (debughud.cpp)
    template <class V> void killInVehicle(V& car);
    template <class V> void pullPlayerOut(V& car);
    void updateDeath();
    bool arrested_ = false;
    bool bustedDisplay_ = false;
    // cDeathArrestWatcher (cPlayer +0x1104): its state and its timer (+4, -1 when idle)
    int deathState_ = 0, deathTimer_ = -1;
    void processDeathWatcher();
    bool seqTap_ = false, seqSkip_ = false;   // cutscene input since the last frame
    bool seqSkipEarly_ = false;               // Escape in a cutscene whose sequence has yet to start
    bool seqPadDown_ = false;                 // BButtonDown: a face button was down last frame
    // sequences that ended, freed at the start of the next frame (their callbacks may still be running)
    std::vector<std::shared_ptr<Sequence>> retiredSequences_;
    void retireSequence();
    int deathFrames_ = -1;          // frames since the player died (the death paths set it to 0 with the camera)
    bool deathStarted_ = false;     // updateDeath has seen this death
    std::vector<std::u16string> mainText_;   // e_main.gxt
    std::vector<std::u16string> pdaCoText_;  // e_pda_co.gxt: the PDA Contacts address/phone strings (AppText PDA_CO)
    std::vector<std::u16string> pdaText_;    // e_pda.gxt: the PDA text table (AppText PDAText), incl. the help tips
    UiText uiText_;                          // e_stats.gxt: the PDA Stats labels (StatsText, id >= 0x52E)
    int32_t deathEye_[3] = {}, restartFallback_[3] = {};
    uint16_t deathYaw_ = 0, deathPitch_ = 0;
    bool deathCameraSettled_ = false;
    // render interpolation (interpolation.cpp)
    struct Pose { int32_t pos[3]{}; int16_t right[3]{}, fwd[3]{}, up[3]{}; };
    struct Applied {
        enum Kind { Car, Player, Ped } kind;
        uint32_t uid = 0;
        Pose saved{}, set{};
        bool basis = false;
    };
    struct Interp {
        int32_t shake[3]{};
        int shakeCamera = -1;
        bool shakeValid = false;
        std::map<uint32_t, Pose> cars, peds;
        int32_t player[3]{};
        WorldCamera camera;
        bool cameraValid = false, valid = false;
        std::vector<Applied> applied;
    } interp_;
    WorldCamera renderCam_;
    bool renderCamValid_ = false;
    void snapshotPoses();
    void applyInterpolation();
    void restoreInterpolation();
    bool poseTarget(const Applied& a, int32_t*& pos, int16_t*& r, int16_t*& f, int16_t*& u);
    // Core PC mouse aim, right-stick twin-stick aim, and optional touchscreen controls overlay
    bool coreMouseAimActive_ = false;
    bool coreAimOnPed_ = false;
    float coreAimX_ = 0.f, coreAimY_ = 0.f, coreAimKick_ = 0.f;
    int coreAimPrevAmmo_ = -2, coreAimPrevType_ = -1;
    bool corePadAimActive_ = false;
    bool touchControlsLive() const;   // the pad takes fingers: it shows, and nothing is over the game
    void turnToCamera(int32_t dir[2]) const;   // a direction on the screen (x right, y up), in the world (20.12)
    void touchActions();              // the pad's buttons that open something
    bool helpBoxKey_ = false;            // PC extra: the key that touches the help box was pressed
    void updateCoreAim(int16_t inputYaw);
    void renderCoreAimAndTouch(int W, int H);
    friend struct GameTestAccess;
};

Game& TheGame();
