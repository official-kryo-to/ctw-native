// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Boats: a port of cBoat (ClassId 0x29, derives cVehicle -> cPhysical) on the shared Physical rigid-body base.
// The entity, its properties from the vehicle-info table (resource 1994, 0x138-byte records), the per-frame physics
// (cBoat::Act -> UpdatePhysics: steering, engine, CalcForces, HandleFreeze) and the integrate + render. The player's
// yoke, the wake/spray emitters and shore collision are not here (Bateaux D and the cosmetic card).
//
// Flotation (cBoat::GetWaterHeight): buoyancy is sampled at the four XY corners of the collision box (local z = 0).
// Each corner below the water takes an upward spring force 30 * (BoatSpringStiffness * depth >> 12) plus a damper
// 30 * (BoatSpringDamp * -velZ >> 12), applied at the corner so the torque self-levels the hull. The surface under
// each corner rises and falls by up to the wave height (1.0) on its own phase, the wave fading as the boat speeds up.
// Gravity is mass * GravityVector at the centre of gravity.
//
// Propulsion (cBoat::CalcForces): above 1000 rpm the propeller pushes along the rudder's direction at the stern; below
// it a moving hull with the rudder over is pushed sideways at the stern. The water drags the bow and the stern point
// along and across the hull (quadratic), the whole hull along its velocity (quadratic), and a weight 10 units under
// the keel rights it.
#pragma once
#include <cstdint>
#include "physical.h"

class Collision;
struct Model;
struct VehicleInfo;

// The two globals cBoat's translation unit initialises at load (the static initializer at 0x8DA3D4): the engine's idle
// speed *0x1080774 = 300.0 and the wave height *0x1080778 = 1.0. Nothing else in libGame.so writes either.
static const int32_t kBoatIdleRpm = 0x12C000;
static const int32_t kBoatWaveHeight = 0x1000;

// cBoatEngine (cBoat +0x9D8): the propeller's revs, its top speed and how long it takes to get there, and the gear
// (+1 ahead, -1 astern). cBoatEngine::cBoatEngine copies {0, 0, 0, 1} from 0x4671D0 and clears the started flag.
struct BoatEngine {
    int32_t rpm = 0, maxRpm = 0, timeToMaxRpm = 0, gear = 1;   // +0x0, +0x4, +0x8, +0xC
    bool started = false;                                      // +0x10: the first throttle starts from the idle speed
    bool inGear() const { return rpm > 0x3E8000; }             // cBoatEngine::IsInGear: above 1000.0
    void update(uint32_t controlFlags);                        // cBoatEngine::Update
};

class Boat : public Physical {
public:
    // The sVirtYoke fields cBoat::Act reads. Nothing sets the last three yet (the player's yoke is Bateaux D).
    struct Controls {
        int32_t throttle = 0, steer = 0;   // +0x38, +0x3C (only their signs count, unless analogSteer)
        bool handbrake = false;            // +0x60: the water drag takes the BoatHandBrake* factors
        bool fullLock = false;             // +0x99: the steering lock does not shrink with speed
        bool analogSteer = false;          // +0xA2: steer scales half the lock directly
        bool holdReverse = false;          // +0xA5: a negative throttle in reverse gear does not open the engine
    };

    // cBoat::cBoat + cBoat::SetPropertiesFromVehicleInfo, then placed upright at pos/heading.
    void init(const VehicleInfo& info, int infoId, const int32_t pos[3], int16_t heading);
    // cVehicle::Process -> cBoat::Act -> cBoat::UpdatePhysics with this frame's yoke.
    void act(Collision* col) { act(col, yoke); }
    void act(Collision* col, const Controls& c);   // cBoat::Act
    // cPhysicalIntegrator::Process for this body (open water: recalcKinematics + integrateStep).
    void process(Collision* col);
    // cVehicleModelInstance: the model at the entity matrix (rows right / forward / up).
    void render(const Model* model) const;

    int16_t heading() const;   // cEntity::Heading
    int32_t boundRadius() const { return hx > hy ? (hx > hz ? hx : hz) : (hy > hz ? hy : hz); }

    int infoId = 0, palette = 26;
    uint32_t uid = 0;

    Controls yoke;                 // the yoke cVehicle::Process hands to Act (an empty one while nobody drives)
    bool inWater = false;          // cEntity +0x64 bit 1 (cEntity::SetInWater)
    bool waterSplashed = false;    // pending Explosion::AddExplosion(this, pos, 8, ...): it hit the water falling fast

    // cVehicle's seats and doors, which the player's getting in and out read (Bateaux D)
    int numSeats() const { return numSeats_; }                      // info +0x10C
    bool openTop() const { return infoFlags8e_ >> 2 & 1; }          // cVehicle::IsOpenTop: info +0x8E bit 2
    bool jetSki() const { return type_ == 3; }                      // cJetSki (ClassId 0x2A), vehicle type 3
    // cVehicle::GetDoorSpawnPointLocalPosition, with its boat branch (ClassId 0x29..0x2B)
    void doorSpawnPoint(int seat, int32_t out[3]) const;
    void seatOffset(int seat, int32_t out[3]) const { for (int k = 0; k < 3; ++k) out[k] = seatOff_[seat & 3][k]; }
    void localToWorld(const int32_t l[3], int32_t out[3]) const { worldPosition(l, out); }   // TransformCoords
    int seatUser[4] = {-1, -1, -1, -1};   // cSeats: -1 free, -2 the player

    const BoatEngine& engine() const { return engine_; }   // cBoat::Engine
    int32_t steering() const { return steer_; }            // +0xA34, radians
    // cBoat::GetSteeringLockForCurrentSpeed: half the lock, less BoatSteeringReduction for each mph
    int32_t steeringLockForCurrentSpeed(const Controls& c) const;
    bool isPropellerInWater(Collision* col) const;         // cBoat::IsPropellerInWater
    void worldWaterPropellerPos(int32_t out[3]) const;     // cBoat::GetWorldWaterPropellerPos
    void worldPropellerDirection(int32_t out[3]) const;    // cBoat::GetWorldPropellerDirection

private:
    void setPropertiesFromVehicleInfo(const VehicleInfo& info);   // cBoat::SetPropertiesFromVehicleInfo
    void updatePhysics(Collision* col, const Controls& c);        // cBoat::UpdatePhysics
    void updateSteering(const Controls& c);                       // cBoat::UpdateSteering
    void calcForces(Collision* col);                              // cBoat::CalcForces
    void handleFreeze();                                          // cBoat::HandleFreeze
    // cBoat::CalcDragFromWater: the long/lateral quadratic water drag at one hull point (local)
    void calcDragFromWater(const int32_t local[3], int32_t longCoef, int32_t latCoef, int32_t hbLongCoef,
                           int32_t hbLatCoef);
    // cBoat::GetWaterHeight: the spring + damper buoyancy at one hull-box corner (local, z = 0) under a wave of this
    // phase, scaled by waveScale (1.0 at rest, fading to 0 by 13.3 units a second).
    void applyBuoyancyAt(Collision* col, const int32_t localSample[3], int32_t phase, int32_t waveScale);
    void worldPosition(const int32_t local[3], int32_t out[3]) const;    // cPhysical::GetWorldPosition
    void transformNormal(const int32_t local[3], int32_t out[3]) const;  // TransformNormals by the entity matrix
    void propellerDirectionLocal(int32_t out[3]) const;                   // the rudder angle as a local direction
    // cBoat::GetGroundForBoat + the port's water surface: surfaceZ of the water under a world point; false over land.
    bool waterSurfaceZ(Collision* col, const int32_t worldPos[3], int32_t& surfaceZ) const;
    bool isBoatInWater(int32_t& waterZ, Collision* col) const;    // cBoat::IsBoatInWater
    void modelMatrix(float out[16]) const;

    int32_t springStiffness_ = 0;   // +0xa04 (BoatSpringStiffness, record +0x34)
    int32_t springDamp_ = 0;        // +0xa08 (BoatSpringDamp, record +0x36)

    BoatEngine engine_;             // +0x9D8
    uint32_t flags_ = 0;            // +0x9EC: Act's controls (1 ahead, 2 shift gear, 4/8 steer left/right,
                                    //   0x10 handbrake, 0x20 analog steering)
    int32_t frontLong_ = 0, frontLat_ = 0, backLong_ = 0, backLat_ = 0;   // +0x9F0..+0x9FC (record +0x40..+0x46)
    int32_t propellerForce_ = 0;    // +0xA00 (record +0x58)
    int32_t drag_ = 0;              // +0xA0C (BoatDrag, record +0x3E)
    int32_t hbFrontLong_ = 0, hbFrontLat_ = 0, hbBackLong_ = 0, hbBackLat_ = 0;   // +0xA10..+0xA1C
    int32_t steerLock_ = 0, steerRate_ = 0, steerReduce_ = 0;   // +0xA28, +0xA2C, +0xA30 (record +0x60..+0x68, rad)
    int32_t steer_ = 0;             // +0xA34
    int32_t propLocal_[2] = {0, 0}; // +0xA38, +0xA3C: the propeller at the stern, {0, -length}
    uint16_t wavePhase_ = 0;        // +0xA6C
    int32_t bobIndex_ = 0, bobTimer_ = 0;   // +0xA74, +0xA78
    bool freezeHold_ = false, headingHeld_ = false;   // +0xA7C, +0xA7D
    int16_t heldHeading_ = 0;       // +0xA7E
    int32_t placeTimer_ = 0;        // +0xA80
    bool justPlaced_ = true;        // +0xA84 (cBoat::cBoat sets it)
    int32_t analogSteer_ = 0;       // +0xA88
    int type_ = 2;                  // the vehicle type (2 boat, 3 jet ski)
    int numSeats_ = 1;              // info +0x10C
    uint16_t infoFlags8e_ = 0;      // info +0x8E
    int32_t doorOff_[4][2] = {};    // info +0x98 + seat * 8
    int32_t seatOff_[4][3] = {};    // info +0xDC + seat * 12

    friend struct BoatTestAccess;
    friend struct BoatDriveTestAccess;
};
