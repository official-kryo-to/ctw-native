// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include "vehicle.h"
#include <cstdint>
#include <string>

// User-local acceleration, reverse recovery and police target-plan tables, extracted by setup.
class DrivingProps {
public:
    bool load(const std::string& path);
    bool ok() const { return loaded_; }
    bool accelDecel(int vehicle, int gear, int32_t& acceleration, int32_t& deceleration) const;
    // cWheeledVehicle::GetMaxAccelerationFromGear: the table's acceleration for the gear (Q12, no fallback)
    int32_t maxAcceleration(int vehicle, int gear) const;
    bool reverseTimes(int attempt, uint16_t& first, uint16_t& second, uint16_t& pattern) const;
    int32_t reverseSteer(uint16_t pattern, bool secondPhase) const;
    bool policeData() const { return policeLoaded_; }
    bool pursuitOffset(int index, int32_t out[2]) const;
    int pursuitNext(int index) const;
    int pursuitRemap(int index) const;
    int speedValue(int index) const;
    // CTWDRIV4: Vehicle::SetCollisionDamageMultiplier's scale (xmmword_10807A0, set from xmmword_469300 and
    // xmmword_4676C0 at start-up, Q12) and cGotoTargetInVehicleOnNetwork's way points (dword_482134)
    bool wayPointsLoaded() const { return version4_; }
    const int32_t (*wayPoints() const)[3] { return wayPoints_; }
    int32_t collisionDamageScale(int index) const { return version4_ && index >= 0 && index < 8 ? collisionDamage_[index] : 0x1000; }
private:
    int8_t values_[103][5][2]{};
    uint16_t reverseFirst_[4]{}, reverseSecond_[4]{};
    int32_t reverseSteering_[10][2]{};
    bool loaded_ = false;
    int32_t pursuitOffsets_[15][2]{}, pursuitNext_[30]{}, speedValues_[5]{};
    int64_t pursuitRemap_[8]{};
    bool policeLoaded_ = false;
    int32_t collisionDamage_[8]{}, wayPoints_[7][3]{};
    bool version4_ = false;
};

struct DrivingConstraints {
    int16_t steeringLock = 0, turnRate = 0; // angles, 65536 per turn
    int32_t acceleration = 0, deceleration = 0;
};

struct DrivingData {
    int32_t distance = 0, forwardSpeed = 0;
    int32_t targetVelocity[3]{};
    int32_t direction[3]{};   // +0x5C: the unit way to the target
    int16_t angle = 0;
    int32_t side = 0;
    DrivingData(const Vehicle& vehicle, const int32_t target[3], const int32_t* targetMotion = nullptr);
    int32_t steering(const DrivingConstraints& constraints) const;
    int32_t timeToTurn(const DrivingConstraints& constraints) const;
    int32_t speedForSteering(const DrivingConstraints& constraints) const;
    int32_t speedForDeceleration(const DrivingConstraints& constraints) const;
    int32_t gas(const DrivingConstraints& constraints, int32_t desiredSpeed, int32_t maxGas = 4096) const;
};

class DrivingRecovery {
public:
    // ComputeDrivingIK's reversing when stuck (cEntity +0x70 bit 3) or hit head on (cVehicle +0x962): back up for a
    // while, then forward for the last 60 frames; a hit from behind (cGotoTargetInVehicleStraightLine::OnCollision,
    // +0x26) ends it. True while it owns the vehicle's controls. attempts_ and resetAttempts_ are cVehicle +0xB66 and
    // +0xB68, the rest the task's (+0x20..+0x28).
    bool update(const Vehicle& vehicle, const DrivingProps& props, const DrivingData& data,
                bool stuck, Vehicle::Controls& controls, bool bumped = false);
    bool active() const { return active_; }
    void newTask();   // a new cGotoTargetInVehicleStraightLine: its fields zero, the vehicle's counts kept
private:
    uint16_t remaining_ = 0, switchAt_ = 0, pattern_ = 0, resetAttempts_ = 0;
    uint8_t attempts_ = 0;
    bool active_ = false, turnPositive_ = false, hitBehind_ = false;
};

// The native process manager's stuck record for a moving vehicle (0x916498 / 0x9162e0): one that was asked to move and
// moved less than sqrt(1509950) starts a record, and is stuck after 46 frames within a unit of where it started.
struct DrivingStuck {
    bool tracking = false, stuck = false;
    int frames = 0;
    int32_t origin[2] = {0, 0};
    void update(const Vehicle& vehicle, bool requested, const int32_t before[3]);
};

// maths::InterceptPoint's time (cTarget::GetWorldPos): false when the two never meet
bool InterceptTime(const int32_t delta[3], const int32_t velocity[3], int64_t sourceSpeedSquared, int32_t maximum, int32_t& time);

class AIDriving {
public:
    static bool constraints(const Vehicle& vehicle, const DrivingProps& props, DrivingConstraints& out);
    // ComputeDrivingIK's steering, speed and gas (+0xA2 on: the wheels go straight to the steer; +0xA5 while there is
    // speed to be had: braking never turns into reversing). avoiding: a way round something, W27: no slowing for it.
    static Vehicle::Controls towards(const Vehicle& vehicle, const DrivingProps& props,
                                    const int32_t target[3], int32_t speedLimit,
                                    const int32_t* targetMotion = nullptr, bool avoiding = false);
};

// cDirectVehicleControl: a script's order that works the vehicle's controls itself for a while (Vehicle::SetStop(false)
// on thread 0, Vehicle::SetTempAction on thread 2, above whatever the vehicle was doing). It keeps where the vehicle
// was (+0x18) and its heading (+0x28) when told. Ported: the actions kena01, kena03, kena10, KEN_A11, jaoa01 and the
// garages give.
class DirectVehicleControl {
public:
    enum Action {
        Handbrake = 0,       // the handbrake with the wheels straight, for its frames
        HandbrakeLeft = 1,   // the same with the wheels hard left
        HandbrakeRight = 2,       // the handbrake with the wheels hard right, for its frames
        HandbrakeTurnRight = 3,   // HandbrakeTurn to the right
        HandbrakeTurn = 4,   // full throttle on the handbrake, wheels hard left, until it has turned (+0x2A) a quarter
        Forward = 7,         // full throttle, wheels straight
        Reverse = 8,         // full reverse
        Stop = 11,           // brake to a standstill where it was told, holding the heading (Vehicle::SetStop)
        BrakeStop = 12,      // brake at one and a half, nudging the heading straight every 8th frame
    };
    DirectVehicleControl(Action action, uint32_t frames, const Vehicle& vehicle);
    // Process: this frame's yoke (into a fresh one); true when the order is done (that frame still drives)
    bool process(const Vehicle& vehicle, uint32_t frameCounter, Vehicle::Controls& yoke);
    Action action() const { return action_; }
private:
    int32_t at_[2];        // +0x18
    Action action_;        // +0x20
    uint32_t timer_;       // +0x24: frames left
    uint16_t heading_;     // +0x28
    int16_t turn_;         // +0x2A: 0x4000 for the turns, else 0
    uint8_t state_ = 0;    // +0x2D: the turn's counter-steer frames
};
