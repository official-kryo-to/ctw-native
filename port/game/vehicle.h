// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Cars: a port of cPhysical + cVehicle + cWheeledVehicle + CTyre + CEngine and the static-world part of
// cPhysicalIntegrator, in the game's fixed point (20.12 units, Q12 vectors, angles 0x10000 = 360°).
//
// Data: the vehicle info table (resource 1994, 0x138-byte records) - SetPropertiesFromVehicleInfo:
//   +0x28 +0x2A +0x2C  width, length, height (collision box half-size = width*1.1, length*1.1, height)
//   +0x2E..+0x32       centre of gravity (local)       +0x34 drive split (front)  +0x36 brake split (front)
//   +0x38 wheel radius  +0x3A front axle y  +0x3C rear axle y  +0x3E drag
//   +0x40/+0x42 front tyre, +0x44/+0x46 rear tyre, +0x48 grip, +0x4A engine, +0x4C gears, +0x4E top speed
//   +0x50 mass  +0x54 brake force  +0x58/+0x5C tyre params  +0x60 steering lock (degrees)  +0x64 steering rate
//   +0x68 steering reduction with speed  +0x6C engine torque  +0x70 max rpm  +0x74..+0x88 body sway
//
// Each game frame (cVehicle::Process -> cWheeledVehicle::Act -> UpdatePhysics, then cPhysicalIntegrator):
//   UpdateSteering, CEngine::Update (gears, torque curve), CTyre::CalcGroundContact / CalcForces /
//   ProcessTyreVelocity for both axles, CalcForces (tyre forces, drag, gravity), HandleSettling;
//   then RecalcKinematics (forces -> velocities), the swept collision against the world (spheres along the car,
//   the 8 box corners, the ground plane) with impulses (CalcImpactEnv), and springs (FullSpringCollision:
//   the corners float 0.3 above the ground). On flat ground with both axles down the car switches to "simple"
//   physics (no gravity, upright), like the game.
// Not ported yet: boat/helicopter/tank controllers, full vehicle-water behavior and pedestrian population.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "ctw_types.h"
#include "events.h"

class Collision;
struct Model;
struct NodeMatrix;
class SmokeEmitter;
class FireEmitter;

struct VehicleInfo {   // one record of resource 1994
    uint8_t raw[0x138];
    int type() const { return raw[0] | raw[1] << 8; }
    int model() const { return raw[2] | raw[3] << 8; }
    uint32_t paletteMask() const { return raw[4] | raw[5] << 8 | raw[6] << 16 | (uint32_t)raw[7] << 24; }
    std::string name() const;
    int16_t s16(int off) const { return (int16_t)(raw[off] | raw[off + 1] << 8); }
    int32_t s32(int off) const { return (int32_t)(raw[off] | raw[off + 1] << 8 | raw[off + 2] << 16 | (uint32_t)raw[off + 3] << 24); }
};
bool LoadVehicleInfos(std::vector<VehicleInfo>& out);   // needs Assets_Open
bool LoadVehiclePalettes(std::vector<uint8_t>& out);    // gGameDir[5] (cVehicleInfoManager::Init's +0x18)

class Vehicle {
public:
    struct Controls {   // sVirtYoke +0x38, +0x3C, +0x60, +0x8B (the burnout button)
        int32_t throttle = 0, steer = 0; bool handbrake = false, burnout = false;
        // what cDirectVehicleControl also sets: +0xA2 the wheels go straight to the steer (cWheeledVehicle +0xB62
        // 0x20, the steer kept at +0xAF0), +0xA5 braking never turns into reversing (+0xB64 bit 0), +0x9A over 20
        // units a second the body is turned towards its motion (cWheeledVehicle::UpdatePhysics)
        bool steerDirect = false, noReverse = false, alignToMotion = false;
    };

    void init(const VehicleInfo& info, int infoId, const int32_t pos[3], int16_t heading, int palette);
    void act(const Controls& c, bool playerDriving, Collision* col);   // cVehicle::Process / cWheeledVehicle::Act
    void integrate(Collision* col);                                      // cPhysicalIntegrator::Process (this car)
    // frame: gGameFrameCounter, time: gTimeCycle's clock (+0x1DBC, 20.12 hours) for the head lights
    void processAlways(uint32_t frame, uint32_t time, bool remote = false); // remote doors follow snapshots rather than autonomous animations
    void render(const Model* model) const;
    // cPhysicalIntegrator::PhysicalToPhysicalProcess for the cars (before their integrate): moving cars against
    // every other car (sphere pairs -> ResolvePhysicalCollision -> CalcImpactCar). Wakes up parked cars it hits.
    static void collideCars(std::vector<Vehicle>& cars, int playerCar, uint32_t frame);

    // doors (cVehicle::OpenDoor / CloseDoor / cVehicleDoor::Update / UpdateDoorMatrix); seats 0..3, 4 = boot
    void openDoor(int seat);
    void closeDoor(int seat);
    bool doorOpen(int seat) const { return doorOpenBits_ >> seat & 1; }   // +0x944 bits 14..18
    bool hasDoor(int seat) const { return seat >= 0 && seat < 4 && doorNode_[seat] > 0 && !debris_[seat].detached; }
    void doorSpawnPoint(int seat, int32_t out[3]) const;   // cVehicle::GetDoorSpawnPointLocalPosition
    void seatOffset(int seat, int32_t out[3]) const;       // cVehicle::GetSeatOffsetLocalSpace
    void localToWorld(const int32_t local[3], int32_t out[3]) const;   // TransformCoords with the entity matrix
    int numSeats() const { return numSeats_; }
    bool hasSiren() const { return infoFlags8e_ & 1; }   // info +0x8E bit 0
    bool openTop() const { return infoFlags8e_ >> 2 & 1; }   // cVehicle::IsOpenTop: info +0x8E bit 2
    int sinkingStyle() const { return (infoFlags8e_ >> 13) & 7; }   // eSinkingVehicleStyle: info +0x8E bits 13-15
    bool siren = false;                                  // +0x98A: the siren is sounding
    bool pursuing = false;                              // +0x948 bit 27: a police vehicle pursuing the player

    // damage (cVehicle::DoOnCollisionWorking / Damage / SetHealth / Process / SetDead)
    int health() const { return health_; }
    int32_t mass() const { return mass_; }        // cPhysical::GetMass (+0x1A8)        // +0x99D: 255 = new; smoke below 190, burning below 31
    bool dead() const { return dead_; }
    int burnoutState() const { return burnout_; }   // cWheeledVehicle +0xB63
    // cVehicle::KnockOffDriver, requested by cBike::OnCollision or cVehicle::CheckForDriverFallingOut and carried out
    // by the game (Game::processKnockOffs): the rider leaves the seat at the vehicle's position and is thrown along dir
    struct KnockOff { bool pending = false; int32_t dir[3] = {0, 0, 0}; } knockOff;
    bool canFallOff = false;   // +0x957 (Vehicle::CanFallOffBike / CanFallOffVehicle)
    // cVehicle::Damage for a collision with another vehicle (sDamageInfo type 8, the other one the source): a crime
    // when it is a cop car the player rams (damage 2 or more), and its occupants react when the damage is at least
    // gAggBigHit (12). Carried out by Game::processVehicleReactions.
    struct HitBy { bool pending = false; uint32_t uid = 0; int damage = 0; } hitBy;
    uint32_t lastDamagedBy = 0;   // cEntity::LastDamagedBy (0 nobody, Game::kPlayerOnFoot, else a vehicle uid)
    bool playerDriving() const { return playerDriving_; }   // the player holds it (cEntity +0x77 bit 0)
    void damage(int amount);                      // cVehicle::Damage (collision damage)
    // cVehicle::Damage's DamageDoors and health for a hit that is not a collision: with the car stamped, through the
    // takedown bookkeeping (takeDownHealthDamage). True when it signals a takedown.
    bool damageForTakeDown(uint32_t amount, bool counts, bool direct, int type);
    void loseHealth(int amount, bool bypassPlayerHold = false);   // ... its health (the player's car only catches fire unless type 14)
    void setHealth(unsigned health, bool adjustTakeDown);   // cVehicle::SetHealth
    // SetHealth(health, false) below full health: at 31 or more the burn timer restarts (190 or more would also
    // release the smoke, 255 close the flaps and 0 kill the vehicle; no caller needs those yet)
    void setHealthBelowSmoke(unsigned health);
    void setReplicatedHealth(int health, bool dead); // authoritative snapshot; never queues another explosion
    uint32_t destructionState() const; // shared-world flags: flaps, detached parts, tyres and burn timer
    void getVisual(CtwVehicleVisual& out, uint32_t frame) const;
    void setVisual(const CtwVehicleVisual& state, uint32_t frame, int preserveDoor = -1);
    uint32_t visualFrame(uint32_t frame) const { return frame + visualFrameOffset_; }
    uint32_t visualSource() const { return visualSource_ ? visualSource_ : uid; }
    void setReplicatedDestruction(uint32_t flags, const Model* model);
    struct ExplosionHit { bool reached = false; int damage = 0; int32_t force[3] = {0, 0, 0}; };
    void explosionHit(const struct ExplosionBlast& blast, bool occupiedByPlayer, ExplosionHit* hit = nullptr);
    bool repair();                               // mod API: restore a living vehicle, without resurrecting wrecks
    // cVehicle::Respray: repairs vehicle (SetHealth 0xFF), cycles palette 0..24, plays sound event 0x66
    void respray();
    // GarageHandler::IsValidResprayCar: bitmask 0x3FFFBFE2F for ids 0..0x22, true above 0x22
    static bool isValidResprayCar(int vehicleId);
    // cWheeledVehicle::BurstTyre(ETyreType): pops front (0) or rear (1) tyre; returns true if newly burst (sfx 0x5B)
    bool burstTyre(int tyre);
    bool tyreBurst(int tyre) const { return (unsigned)tyre < 2 && tyre_[tyre].burst; }
    void teleport(const int32_t pos[3], int16_t heading); // rebuild the physics transform, upright and stationary
    // PC (multiplayer mods): any rotation (quaternion x, y, z, w) and motion, left under physics
    void setPose(const int32_t pos[3], const float q[4], const int32_t velocity[3]);
    void orientation(float q[4]) const { for (int k = 0; k < 4; ++k) q[k] = q_[k]; }
    void processDamage(uint32_t frame, bool authoritative = true); // replicas render effects without advancing death
    // cVehicle::IsOnRoof and cVehicle::Process's inverted-car work: every other frame, 1 point of type-8 roof damage
    // and (at speed^2 <= 0xFFFFFFF) SignalPossibleTakeDown ("Takedown by inversion"); sliding at speed^2 >= 0xA000001
    // returns true with the spark's world position and Q4.12 half-direction for AddSpark / AddRoofSparkSfx.
    bool isOnRoof(Collision* col) const;
    bool processRoof(uint32_t frame, Collision* col, bool authoritative, int32_t sparkPos[3], int16_t sparkDir[3]);
    void checkForDriverFallingOut();              // cVehicle::CheckForDriverFallingOut
    void processDebris(const Model* model);
    void explosionDebris(const Model* model);
    bool justDied = false;
    bool inWater = false;                         // cEntity +0x64 bit 1 (cEntity::SetInWater)
    bool waterSplashed = false;                   // pending type-8 water splash on water entry (cWheeledVehicle::UpdatePhysics)
    bool waterKillPending = false;                // pending type-14 drowning kill after 601 submerged frames (cWheeledVehicle::UpdateIsInWater)
    bool diedInWater = false;                     // cVehicle::Damage type 14 skips debris and explosion
    int16_t waterTimer() const { return waterTimer_; }   // cWheeledVehicle +0xB4C
    bool isCarInWater(int32_t& waterZ, Collision* col) const;   // cWheeledVehicle::IsCarInWater
    bool isCarInWater(int32_t& waterZ, int32_t groundZ, bool isLake) const;
    void setInWater(bool on);                     // cEntity::SetInWater
    void updateIsInWater(int32_t waterZ);         // cWheeledVehicle::UpdateIsInWater
    void releaseEffects();
    // what the sound code reads (CTyre +0x50 burst / +0x52 wheel spin / +0x53 on the ground, CEngine rpm, the
    // driver's gas input, the last acceleration)
    struct SoundState { bool rearSpin, frontSpin, frontGround, rearGround, burst; int32_t rpm, maxRpm; bool gas, reverseGear; int32_t accel[3]; };
    SoundState soundState() const;
    // Not ported: cWheeledVehicle::TurnEngine's HeadLightsOn(on, and the clock outside 07:00 .. 20:00) when it is
    // called with the engine off (the port's callers set engineOn directly); updateHeadLights catches up at its next
    // check, one frame in 128
    bool engineOn = false;                        // cWheeledVehicle::TurnEngine
    // the head lights: +0x94C bit 6, which the render reads (cCar::RenderHeadlights)
    bool headLights() const { return headLights_; }
    void setHeadLights(bool on);                              // HeadLightsOn (vtable +0x448)
    void updateHeadLights(uint32_t frame, uint32_t time);     // UpdateHeadLights (vtable +0x468)
    // lights (cCar::RenderHeadlights, cWheeledVehicle::RenderBrakeLights / RenderIndicators)
    bool railBraking = false;                     // a traffic car slowing down (its yoke brake)
    uint8_t indicators = 0;                       // +0x948 bits 7 / 8: 1 left, 2 right
    bool hazards = false;                         // +0x948 bit 9 (Vehicle::SetHazards): both indicators
    // cVehicle::CommonActToSimpleAndPhysics for a yoke whose indicators are set (+0xC5): left +0xC3, right +0xC4.
    // A yoke without them (the player's, or a car left to physics) keeps the last state.
    void setIndicatorsFromYoke(bool left, bool right) {
        indicators = (uint8_t)((left ? 1 : 0) | (right ? 2 : 0));
        if (hazards) indicators = 3;
    }
    void renderLights(const struct WorldCamera& cam, uint32_t frame, Collision* col) const;                       // the car is being removed: let its smoke fade out                        // set on the frame it blew up (the game ejects / kills occupants)
    int seatUser[4] = {-1, -1, -1, -1};
    bool generated = false;   // cVehicle::SetIsGeneratedCar
    // hotwiring (cVehicle +0x944): the class (bits 12-13, eHotWireClass, from the info +0x8E bits 3-4 or
    // Vehicle::SetHotWireMode), parked by a car generator (bit 11) and the immobiliser fired (bit 10)
    int hotwireClass = 0;
    bool carGenerated = false, immobiliserFired = false;
    bool needsHotwiring() const { return hotwireClass != 0 && carGenerated; }   // cVehicle::NeedsHotwiring
    void setHotWireMode(int c) { if (c) carGenerated = true; hotwireClass = c & 3; }   // Vehicle::SetHotWireMode
    // the alarm: +0x96C its countdown, +0x94C bit 1 Vehicle::SetAlarmOnlyTriggersFromHotWire, and the alarm list of the
    // vehicle's listener (+0x5E, Vehicle::WhenAlarmTriggers) that cEventManager::Event queues when it goes off
    bool alarmOnlyFromHotwire = false;
    uint8_t alarmTimer = 0;
    CallBackList alarmCallbacks;
    void whenAlarmTriggers(const CallBack& cb) { alarmCallbacks.add(cb); }   // cVehicle::WhenAlarmTriggers
    // The rest of the listener's lists that the port raises, and what the scripts' handles set (script/vehicle.h).
    CallBackList damagedCallbacks;      // +0x08: every hit the vehicle accepts
    CallBackList deadCallbacks;         // Entity::WhenDead: setDead
    CallBackList inWaterCallbacks;      // +0x20: setInWater, going in
    CallBackList outOfWaterCallbacks;   // +0x24: ... and coming out
    CallBackList resprayedCallbacks;    // +0x52: respray
    CallBackList setOnFireCallbacks;    // +0x56: Fires_SetVehicleOnFire
    void clearCallbacks();              // the listener deleted with the last handle
    uint16_t scriptRefs = 0;            // cEntity +0x38: the scripts' handles on it
    bool scriptKeeps = false;           // `keep` is those handles' doing, not the player's or a mod's
    uint8_t scriptSpeed = 6;            // +0x955: the speed of its orders (cVehicle::ApplyDefaultOrders' 6 at first)
    uint8_t damagePercent = 100;        // +0x9A2
    int handlingId = 0;                 // +0x96E: whose handling it has (Vehicle::SetProperties)
    bool autoLevel = false;             // +0x9A3: recalcKinematics turns it back upright
    uint16_t proofs = 0;                // +0x6E: Entity::SetProofs' bits, and 0x20 (nothing the player does hurts it);
                                        // 0x10 is playerDamageOnly
    uint16_t hitFlags() const {         // cVehicle::CanBeHit: +0x6E, its bit 4 ignored while the player drives it
        return (uint16_t)(proofs | (playerDamageOnly && !playerDriving_ ? 0x10 : 0));
    }
    uint32_t percentDamage(uint32_t amount) const {   // cVehicle::Damage: x +0x9A2 / 100, one at least
        amount = amount * damagePercent / 100;
        return amount ? amount : 1;
    }
    void tryToTriggerAlarm(bool fromHotwire);   // cVehicle::TryToTriggerAlarm
    // cCar::UpdateAlarm (vtable +0x470, after UpdateHeadLights in ProcessAlways): the horn event this frame for the
    // caller to sound (0x46 or 0x50; 0 for none)
    int updateAlarm();
    void stopAlarm();                           // StopAlarm (vtable +0x438): cCar's, or cVehicle's for a bike
    uint8_t screenTimer = 0xFF;   // +0x99C: 255 while on screen, counting down off screen (cVehicle::ProcessAlways)
    uint32_t uid = 0;         // stable id (the game's entity id byte +0x63 = uid & 0xFF)
    int radioStation = -1;    // station selection stays with the vehicle
    // traffic (cVehicle +0x95C, +0xE9, +0x9C8): VehicleSimpleProximityProcess's nearest obstacle ahead
    int32_t leastCollide = 0x3E8000;
    bool blocked = false;
    int32_t lookAhead = 0x6000;   // Rand32Critical(0x3000) + 0x6000
    bool setLeastCollideDistance(int32_t d, bool physics) {   // cVehicle::SetLeastCollideDistance
        if (d >= leastCollide) return false;
        leastCollide = d;
        blocked = true;
        if (physics) setToPhysics(true);
        return true;
    }
    // on rails (cWanderRoads): upright at (x, y, z) facing dir (Q12 unit), moving at speed along it
    void placeOnRail(int32_t x, int32_t y, int32_t z, const int32_t dir[2], int32_t speed);
    void collisionCentre(int32_t out[3]) const;   // +0x1B4
    int32_t boundRadius() const;          // cSimpleMover +0x68 (SetCollisionPrimitiveBox: |half size|)
    // cVehicle +0x94C bit 4 (cWheeledVehicle: the info +0x110 node lies behind the centre): the bonnet and engine
    // are at the back
    bool rearEngine() const { return bootReverse_; }
    bool keep = false;        // not removed when far away (the player's car)   // cSeats: who sits where (-2 = the player)
    // what the last physics step told this car's driving task, until it next acts: hit from behind its centre
    // (cGotoTargetInVehicleStraightLine::OnCollision, +0x26), hit head on by the player's car (DoOnCollisionWorking,
    // cVehicle +0x962)
    bool hitBehind = false, headOnBump = false;
    // cGotoTargetInVehicleOnNetwork::OnCollision: a collision with more than 400 in cPhysical +0x110
    bool hardHit = false;
    int8_t avoidanceFat = 1;                  // +0x958: Vehicle::SetFatForAvoidancePurposes
    bool playerDamageOnly = false;            // +0x6E bit 4: Entity::SetPlayerDamageStatus(1), cEntity::CanBeHit
    int32_t collisionDamageScale = 0x1000;    // +0x948 bits 17-19 through xmmword_10807A0
    bool copDriver = false;                   // the driver the port made is a cop (+0x34C of the seat's ped)
    bool driverIsCop() const { return copDriver && seatUser[0] >= 0; }   // GetDriverPedType == 0xA
    bool doorsLocked = false;                 // cSeats +0x23 (cSeats::LockDoors)
    // +0x9A4, the wanted level this car chases the player with whatever his own is (0: his own). Only the scripts' pursuit
    // cars have one: cVehicle::SetPursuitPretendWantedLevel, which Vehicle::SetPursuitStatus calls.
    uint8_t pursuitLevel = 0;
    // cVehicle::WantedLevelForPursuitPurposes, for the player's own level
    int wantedLevelForPursuit(int playerLevel) const { return pursuitLevel ? pursuitLevel : playerLevel; }
    // the vehicle's listener +0x66 (Vehicle::WhenPursuitOccupantsWouldExit): queued each frame such a car's driver would get
    // out to arrest the player on foot, which only a script lets him do
    CallBackList pursuitExitCallbacks;
    void whenPursuitOccupantsWouldExit(const CallBack& cb) { pursuitExitCallbacks.add(cb); }
    // Vehicle::SetProperties(id): the car handles as vehicle `id` does; its looks, box and spheres stay
    void setProperties(const VehicleInfo& info, int id);
    void makeWheelsSameSpeedAsGround();       // cWheeledVehicle::MakeWheelsSameSpeedAsGround
    // takedowns (cTakeDownProperties): a cop car that closed in on the wanted player is stamped (+0x9A0 its timer,
    // +0x9A1 its health then); taking it down from there (+0x948 bit 14) is cWantedManager::OnTakeDown. The port's
    // one player is gPlayers[0], so the stamp's +0x948 bits 29-30 (the player's +0x1134) are always 0.
    uint8_t takeDownTimer = 0;
    uint8_t pursuitCourse = 0;   // the pursuing cop's cAggressiveDriving +0x42 (Traffic::enforce copies it each frame)
    void propagateTakeDownTimer(const Vehicle& from);   // cVehicle::PropogateTakeDownTimer
    uint8_t takeDownHealth = 0;
    bool takenDown = false;
    void stampTakeDownInfo();                 // cVehicle::StampTakeDownInfo
    void processTakeDownTimer();              // cVehicle::ProcessAlways' first part (last frame's on-screen bit)
    void setTakenDown(bool on);               // cVehicle::SetTakenDown
    static uint32_t takedownDamage(uint32_t amount);   // cTakeDownProperties::TakedownDamage
    // cVehicle::Damage's health for a stamped car (+0x9A0 set), in place of its SetHealth: `counts` (the player did
    // it, or something moving ran into it), `direct` (the player's own weapon types, 0x1C87), the type and, for type
    // 8, the hit before TakedownDamage. True when the damage signals a takedown.
    bool takeDownHealthDamage(uint32_t amount, bool counts, bool direct, int type, uint32_t finalHit);
    // cVehicle::SignalPossibleTakeDown from inside the car's own damage (a collision has no Game): the game installs
    // it around its collision passes (TakeDownSignal). True when the car was taken down.
    static bool (*signalTakeDown)(Vehicle& car, bool force, void* context);
    static void* signalTakeDownContext;

    // entity matrix (cEntity +0x3C): rows right, forward, up (Q12), position +0x50
    int16_t right[3], fwd[3], up[3];
    int32_t pos[3];
    int32_t vel[3] = {0, 0, 0}, angVel[3] = {0, 0, 0};   // +0xB8 (units/s), +0xEC
    int infoId = 0, palette = 26;
    uint16_t shrapnelColour = 0xFFFF;   // +0x9AA: 0xFFFF = the palette's (cVehicle::cVehicle)
    int32_t hx = 0, hy = 0, hz = 0;   // collision box half size (+0xC4)

    int16_t heading() const;
    int32_t speed() const;
    void velocityAtWorldPos(const int32_t p[3], int32_t out[3]) const { velocityAt(p, out); }
    int gear() const { return gear_; }
    bool physicsActive() const { return physics_; }
    bool isBike() const { return bike_; }        // cBike (class 0x2E, vehicle type 1)
    bool bikeLeaning() const;                    // cBike::IsLeaning: stopped with a foot down
    bool bikeReversing() const { return gear_ == -1; }   // cBike::IsReversing
    uint8_t bikeMounted = 1;                     // +0xB94 (set again when a rider gets on)
    // cBike::GetPedRenderPos: where the rider's upper body / legs are drawn (world, Q12)
    void riderRenderPos(int32_t upper[3], int32_t legs[3]) const;
    void riderRenderBasis(float out[9]) const;
    bool simple() const { return simple_; }
    bool hasHeadlights() const { return infoFlags8e_ >> 8 & 1; }   // HeadLightsOn: info +0x8E bit 8

private:
    struct Tyre {   // CTyre (+0xA00 front, +0xA58 rear)
        int32_t k0, k4, gripMax, grip, axleY, spin, k18, torqueFb;
        int32_t force[3], contact[3], normal[3];
        bool front, burst = false, skid, spinning, onGround = false, slide;
        bool rimSparks = false;   // +0x54: a burst tyre on the ground above 10 units a second scrapes its rim
    };
    struct Rec { int32_t p[3]; int32_t n[3]; int32_t t; int32_t depth; int surface; };   // sCollisionRecord

    // cPhysical
    void recalcKinematics();
    void integrateStep(int32_t dt);
    void applyWorldForce(const int32_t p[3], const int32_t f[3], int type);
    void worldCG(int32_t out[3]) const;
    void velocityAt(const int32_t p[3], int32_t out[3]) const;
    void placeUpright(const int32_t p[3], int16_t heading);
public:
    void setToPhysics(bool on);
    void deadStop();                                  // cWheeledVehicle::DeadStop
    void setPosition(const int32_t p[3], bool upright);   // Entity::SetPosition on a vehicle
    void moveTo(const int32_t p[3]);                  // cVehicle::SetPos: as it stands, its motion kept
    // cAttachedManager's link of a vehicle to one that carries or tows it, with eAttachSettings 1: it is at `offset` in the
    // other's space, level, and turns with it by at most 4000 a frame. It has no physics and nothing runs into it.
    void attach(const Vehicle& to, const int32_t offset[3]);
    void detach(const Vehicle* from);                 // it goes on at the other's speed, under physics
    bool attached() const { return attachedTo_ != 0; }
    uint32_t attachedTo() const { return attachedTo_; }
    static void moveAttached(std::vector<Vehicle>& cars);   // cAttachedManager::Process, once they have all moved
    void setHeading(int16_t h);                       // cPhysical::SetHeading
    void setVelocity(const int32_t v[3]);             // SimpleMover::SetVelocity on a vehicle
    void blowDoorsOff(int which);                     // cVehicle::BlowDoorsOff(0, 4.0, which)
    // cWheeledVehicle::IsScriptAIUsable: not in water, taken down or on its roof, and above 0x1E health
    bool usableByAI(Collision* col) const { return !inWater && !takenDown && !isOnRoof(col) && health_ > 0x1E; }
    void collisionSpheres(int32_t (*out)[4], int& n) const { spheres(out, n); }   // cPhysical::CalcSpheres
private:
    void setToSimple(bool on);
    bool velocityBelow(int32_t tol) const;
    void spheres(int32_t (*out)[4], int& n) const;
    void bboxVerts(int32_t out[8][3]) const;
    void syncFromIntegrator();
    void followAttached(const Vehicle& to);
    uint32_t attachedTo_ = 0;                         // the other's uid (cEntity +0x6C and the link)
    int32_t attachOffset_[3] = {0, 0, 0};
    int16_t attachHeading_ = 0;                       // how far the other pointed to its left of it when they were linked
    void rebase(bool fromMatrix);   // the integrator's state from the entity matrix (or the position alone)
    void setHandling(const VehicleInfo& info);
    bool collisionHurts(const Vehicle* other) const;   // cEntity::CanBeHit for type 8
    int32_t impactTerm(const int32_t n[3], const int32_t r[3]) const;
    // cWheeledVehicle
    void updateSteering();
    void updateEngine();
    int32_t finalDriveRatio() const;
    void handleGearChange();
    void updateTyres(Collision* col);
    void tyreGroundContact(Tyre& t, Collision* col);
    void tyreForces(Tyre& t);
    void tyreVelocity(Tyre& t);
    void applyTyreForce(Tyre& t);
    void calcForces();
    void handleSettling(Collision* col);
    void updatePhysics(Collision* col, const Controls& y);
    // cPhysicalIntegrator
    void fullCollision(Collision* col, bool meshNear);
    void simpleCollision(Collision* col);
    void fullSprings(Collision* col);
    void simpleSprings(Collision* col);
    void calcImpactEnv(const Rec& r, bool friction);
    void springImpact(const Rec& r);
    static bool resolvePair(Vehicle& a, Vehicle& b);
    static bool calcImpactCar(Vehicle& a, Vehicle& b, const Rec& r, bool first);

    // physical state
    int32_t cgLocal_[3] = {0, 0, 0};        // +0x11C
    int32_t collOffset_[3] = {0, 0, 0};     // +0x190 (box centre, local)
    int32_t sphereFirst_[3] = {0, 0, 0}, sphereStep_[3] = {0, 0, 0};   // +0x19C, +0x128
    int sphereCount_ = 2;                    // +0x1D8
    int32_t sphereR_ = 0x800;                // +0x1B0
    int32_t mass_ = 0x1000, invMass_ = 0x1000;       // +0x1A8, +0x1AC
    int32_t invInertia_[3] = {0, 0, 0};      // +0x134 (local diagonal)
    float q_[4] = {0, 0, 0, 1};              // +0x140 (x, y, z, w)
    float rot_[3][3];                         // +0x150 rows = local axes in world
    int32_t cgWorld_[3] = {0, 0, 0};         // +0x164
    float invIWorld_[3][3];                   // +0x170
    int32_t force_[3] = {0, 0, 0}, torque_[3] = {0, 0, 0};   // +0x104, +0x110
    bool physics_ = false;                    // +0x1DA
    bool simple_ = false;                     // +0x956
    int16_t sideRock_ = 0;                    // +0xB52: the rocking of a car on its side (+-0x1E a steer, 0x47 pushes)
    int16_t sideFrames_ = 0;                  // +0xB54: frames on its side (11: a takedown)
    bool collided_ = false, collidedPrev_ = false;   // +0x1DF, +0x1E0
    bool meshNear_ = false;                   // +0x1DE
    bool playerDriving_ = false;              // +0x1E7
    // cBike
    bool bike_ = false;
    int32_t bikeLean_ = 0;                    // +0xB6C: lean into the turn (radians, Q12)
    int32_t bikePitch_ = 0, bikePitchPrev_ = 0, bikePitchV_ = 0;   // +0xB70 / +0xB74 / +0xB84: wheelie (< 0) / stoppie (> 0)
    int32_t bikePrevVel_[3] = {0, 0, 0};      // +0xB78
    int32_t bikeKick_ = 0;                    // +0xB8C: the lean while stopped with a foot down
    bool bikeThrottle_ = false;               // +0xB93
    bool bikeAbandoned_ = false, bikeFastAbandoned_ = false;   // +0xB90, +0xB91
    void bikeAct(const Controls& y);

    // wheeled vehicle state
    Tyre tyre_[2];
    int32_t weightFront_ = 0x800;             // +0xAB0
    int32_t brakeForce_ = 0, drag_ = 0, steerLock_ = 0, steerRate_ = 0, steerSpeedRed_ = 0;   // +0xAB4..+0xAC4
    int32_t driveSplit_ = 0x800, brakeSplit_ = 0x800, wheelRadius_ = 0x800;   // +0xB18, +0xB24, +0xB1C
    int32_t steerInputAbs_ = 0, throttleAbs_ = 0, steerAngle_ = 0, traction_ = 0, sticky_ = 0x1000;   // +0xAE8 +0xAEC +0xB20 +0xB2C +0xB3C
    int32_t steerDirect_ = 0;                 // +0xAF0: the steer, while the yoke steers the wheels directly
    uint8_t b62_ = 0;                         // what the driver does: 1 gas, 2 brake, 4 left, 8 right, 0x10/0x40 handbrake
    uint16_t b64_ = 0;
    // burnouts (+0xB63 state: 1 spinning on the spot, 2 released, 3 launched with flaming tyres), their build-up
    // (+0xB40, at most 0x1000) and the window to launch after letting go (+0xB44); info +0x8E bit 9 allows them
    uint8_t burnout_ = 0;
    int32_t burnoutPower_ = 0, burnoutWindow_ = 0;
    bool canBurnout_ = false;
    bool neverFallOut_ = false;   // info +0x8E bit 10: the driver never falls out when it tips over
    int16_t handbrakeTimer_ = 0;              // +0xB4E (reversing with the handbrake)
    int16_t handbrakeTimerHb_ = 0;            // +0xB56 (frames the handbrake is held)
    int32_t lowGearGrip_ = 0x1000;            // +0xB48
    uint32_t groundSkip_ = 0, frameCounter_ = 0;   // CTyre::CalcGroundContact's 1-in-4 ground queries in simple physics
    uint32_t groundFrames_ = 0, settleFrames_ = 0;   // +0xB58, +0xB5C
    // engine (+0x9D8)
    int32_t driveForce_ = 0, maxTorque_ = 0, engK10_ = 0, maxRpm_ = 0, rpm_ = 0, topSpeed_ = 0, finalDrive_ = 0;
    int8_t gear_ = 1;
    uint8_t numGears_ = 3, shiftDelay_ = 0;
    int32_t gripBase_ = 0;                    // +0xB28
    // body sway (cWheeledVehicle::UpdateSuspension / UpdateModelMatrix); angles in radians (Q12)
    int32_t accel_[3] = {0, 0, 0};            // +0xF8: the last force x inverse mass (RecalcKinematics)
    int32_t swayRoll_ = 0, swayPitch_ = 0, swayRollV_ = 0, swayPitchV_ = 0;   // +0xAC8, +0xACC, +0xAD0, +0xAD4
    int32_t wobble_ = 0, tilt_ = 0, wobbleV_ = 0, tiltV_ = 0;                 // +0xAD8, +0xADC, +0xAE0, +0xAE4
    int32_t swayK_[6] = {0, 0, 0, 0, 0, 0};  // +0xB00..+0xB14 (info +0x74..+0x88): stiffness, damping, lean
    void updateSuspension();
    void burnout();   // cWheeledVehicle::Burnout
    void damageWobble();   // cWheeledVehicle::DamageWobble
    friend void Vehicles_AddSkidmarks(class Game& game, const Vehicle& car);
    void modelMatrix(float out[16]) const;
    // OnCollision + DoOnCollisionWorking; contact: the record's +8, where it was hit (nullptr: not reported)
    // fromEntity: what hit it moves (sCollisionRecord +0x31 clear: sDamageInfo +0x2B), when `other` is not a vehicle
    void onCollision(const int32_t force[3], const Vehicle* other, const int32_t* contact = nullptr,
                     bool fromEntity = false);
    void releaseFlap(int slot);   // cVehicle::SetFlap(slot, false)
    bool onItsSide(Collision* col) const;   // cVehicle::IsVehicleOnItsSide
    void staticGeometryTakeDown(const int32_t n[3]);   // cAggressiveDriving::OnCollision against the world
    void aggressiveCollision(const Vehicle& other);    // ... against another vehicle
    void rockOnSide(const Controls& y, Collision* col);   // cWheeledVehicle::Act's car on its side
    void setDead();
    uint8_t health_ = 0xFF;
    bool dead_ = false;
    int16_t burnTimer_ = 0x1E0;                   // +0x970
    SmokeEmitter* smoke_ = nullptr;         // +0x928 (cSmoke)
    FireEmitter* fire_ = nullptr;
    int16_t smokeLife_ = -1;                      // cSmoke +0xA0
    uint8_t smokeColour_ = 0;                     // cSmoke +0xA2
    int32_t smokeOffset_[3] = {0, 0, 0};          // where it is attached (car space)
    int32_t smokeVel_[3] = {0, 0, 0};             // cSmoke +0xA4
    // doors
    struct Door { uint16_t angle = 0; int8_t speed = 0; uint8_t mode = 0; };   // cVehicleDoor (+0x930 + seat x 4)
    Door doors_[5];
    uint32_t visualFrameOffset_ = 0;
    uint32_t visualSource_ = 0;
    struct Debris {
        bool detached = false;
        int32_t pos[3]{}, velocity[3]{}, angular[3]{}, q[4]{0,0,0,4096};
    } debris_[5];
    int32_t pendingDebris_[5]{};
    uint8_t flapBits_ = 0;
    int32_t flapPreviousVelocity_[3]{};
    bool bootReverse_ = false;
    void flapDoors();
    void damageDoors(unsigned damage);
    bool createDebris(int slot, int32_t strength, const Model& model);
    bool debrisNode(int node, const float carMatrix[16], NodeMatrix& out) const;
    int8_t doorNode_[5] = {-1, -1, -1, -1, -1};   // info +0x94..+0x97, +0x110 (model node ids)
    int32_t doorOff_[4][2] = {};                   // info +0x98 (local x, y)
    int32_t seatOff_[4][3] = {};                   // info +0xDC
    uint16_t infoFlags8e_ = 0;                     // info +0x8E
    bool headLights_ = false;                      // +0x94C bit 6
    uint32_t lampResource_ = 0xFFFF;               // +0x608: the head lamp model's resource
    int32_t info_[6] = {};                         // info +0xC4 (rear lamps x, y, z), +0xD0 (headlamps x, y, z)
    int32_t roof_[3] = {};                         // info +0xB8: the roof light
    void renderRoofLights(const struct WorldCamera& cam, uint32_t frame) const;
    uint8_t doorOpenBits_ = 0;
    int numSeats_ = 1;                             // info +0x10C
    void updateDoors(uint32_t mask = 31);
    uint32_t localDoors_ = 0; // locally initiated enter/exit animations retain ownership through closing
    int16_t waterTimer_ = 0;                      // cWheeledVehicle +0xB4C (submerged frames until type-14 kill at 0x259)
    void onEnteringWater();                       // cVehicle::OnEnteringWater
    void setDoorClosed(int seat);
    friend struct VehicleTestAccess;
    friend class PropDynamics;
    friend class AIDriving;
    friend class Fountain;   // cFountainStream::OnCollision applies its jet as a world force
};

// Installs Vehicle::signalTakeDown for the collisions run while it lives (Vehicle::collideCars, the props' hits)
struct TakeDownSignal {
    TakeDownSignal(bool (*f)(Vehicle&, bool, void*), void* context)
        : prevF_(Vehicle::signalTakeDown), prevC_(Vehicle::signalTakeDownContext) {
        Vehicle::signalTakeDown = f;
        Vehicle::signalTakeDownContext = context;
    }
    ~TakeDownSignal() { Vehicle::signalTakeDown = prevF_; Vehicle::signalTakeDownContext = prevC_; }
    TakeDownSignal(const TakeDownSignal&) = delete;
    TakeDownSignal& operator=(const TakeDownSignal&) = delete;
private:
    bool (*prevF_)(Vehicle&, bool, void*);
    void* prevC_;
};

// A head light pool's matrix rows 0 and 1 from the hit's normal (HELPERGetRayCollision, after its line collision)
void HeadlightPoolMatrix(const int16_t normal[3], int32_t row0[3], int32_t row1[3]);
// The pool's lift off the hit and its unit axes (rows 0 and 1 normalised) from Collision::Ground's normal
void HeadlightPoolAxes(const float normal[3], float lift[3], float ax[3], float ay[3]);

// cWheeledVehicle::AddSkidmarks / cBike::AddSkidmarks (vehicleskids.cpp)
void Vehicles_AddSkidmarks(class Game& game, const Vehicle& car);
