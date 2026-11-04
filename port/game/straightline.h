// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include "driving.h"
#include "trafficavoidance.h"
#include <cstdint>

class Game;

// cTarget set to a point (cTarget::cTarget, cTarget::Set): +0x1A / +0x1C the whole-unit position last sampled, +0x1E
// its flags (bits 11..14 the frame modulo 10 it was last checked, bit 10 the result).
class PointTarget {
public:
    PointTarget() = default;
    explicit PointTarget(const int32_t p[3]);
    const int32_t* pos() const { return pos_; }
    // cTarget::WillComplete(vehicle, .., false, nullptr) for a target without a radius: within a radius of half a
    // frame's travel (0x88 << the time slice, x half the speed) plus 3 units (1 from 15 units a second), at least one
    // unit; or, every 8th frame, having just passed the target within 20 units since the last sample.
    // Not ported: SetRadius and ORBIT_SCALE (nothing here sets a radius, so that term is 0), and the entity targets.
    // The time slice is 0: the port steps every vehicle every frame (cEntity::SetTimeSlice is not ported).
    bool willComplete(const Vehicle& vehicle, uint32_t frame);
private:
    int32_t pos_[3] = {0, 0, 0};
    int16_t lastX_ = -1, lastY_ = -1;
    uint16_t flags_ = 0x7800 | 0xC;
};

// cDynamicAvoidance: the course round the obstacle TrafficAvoidance found. Given where the two will meet, it aims past
// the obstacle on the side the target lies (+0x34 is the radii added, inflated when they already overlap).
class DynamicAvoidance {
public:
    // cDynamicAvoidance::cDynamicAvoidance (source and obstacle radii as cVehicle::AvoidanceRadius gives them:
    // SetFatForAvoidancePurposes, +0x958, is not ported and nothing in the port's missions calls it)
    DynamicAvoidance(const Vehicle& source, const TrafficAvoidance::Intercept& hit, const int32_t target[3]);
    // cDynamicAvoidance::Calculate(nullptr, side): the point to steer at
    void calculate(int32_t out[3], bool& side) const;
private:
    int32_t sum_, at_[3], rel_[3], relLen_, targetUnit_[3], targetLen_, target_[3];
};

// cSimpleMover::ApplyDynamicAvoidance(target, nullptr, vehicles, false, nullptr, side, nullptr): true when target now
// holds the way round a vehicle on the way there.
bool ApplyDynamicAvoidance(Game& game, const Vehicle& vehicle, int32_t target[3]);

// Vehicle::SetGoTo at a point, without the sensible route (ApplySensibleGoto with no follow flag: cTargetHarness over
// cGotoTargetInVehicleStraightLine) and cWheeledVehicle::ComputeDrivingIK under it, one per car (its reversing counts,
// cVehicle +0xB66 and +0xB68, outlive each goto; the rest of DrivingRecovery is the task's).
//
// Task flags kena01 gives, the only ones ported: bit 0 (0x01) ApplyDynamicAvoidance, bit 5 (0x20) no holding pattern.
// Not ported:
//  - cGotoTargetInVehicle and its network and aggressive subtasks, entity targets (the police chase uses those).
//  - ApplyQueuingAvoidance (flag 4), ShouldConsiderEvasion (0x2000), ApplyAnyTempAction (0x4000), 0x200's gas.
//  - iAITask::HandleDriveBy (the port has no drive-by) and StandardSlice (see PointTarget).
//  - The sVirtYoke fields no wheeled vehicle reads: +0x70, +0x7E, +0x88, +0x95, +0x99, +0xA3, +0xA4, +0xA7.
class StraightLineDriver {
public:
    enum Flags : uint32_t { kAvoidVehicles = 1, kNoHolding = 0x20 };
    void setGoTo(const int32_t target[3], uint32_t flags);   // SetGoTo: a new task, its recovery state cleared
    void clear() { active_ = false; }                         // the order removed
    bool active() const { return active_; }
    // cGotoTargetInVehicleStraightLine::Process, speed being cVehicle +0x955 (Vehicle::SetSpeed). True once it has
    // finished (the car dead, or at its target): this frame's yoke still stands, then cIdle.
    bool process(Game& game, const Vehicle& vehicle, int speed, Vehicle::Controls& yoke);
private:
    PointTarget target_;
    uint32_t flags_ = 0;
    bool active_ = false;
    DrivingRecovery recovery_;
    DrivingStuck stuck_;
    bool moved_ = false;
    int32_t before_[3] = {0, 0, 0};
};
