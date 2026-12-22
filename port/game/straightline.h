// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include "aispline.h"
#include "driving.h"
#include "trafficavoidance.h"
#include <cstdint>

class Game;

// cTarget: a point, a point with a radius, a link position (a spline's target) or an entity (a vehicle, by uid). +0x1A /
// +0x1C the whole-unit position last sampled, +0x1E its flags (bits 11..14 the frame modulo 10 it was last checked, bit
// 10 the result).
class AITarget {
public:
    void set(const int32_t p[3]);                     // Set(tv3d)
    void set2d(const int32_t p[2], int32_t radius);   // Set(tv2d, radius)
    void setEntity(uint32_t uid);                     // Set(cEntity)
    void setEntity(uint32_t uid, const int32_t offset[3]);   // Set(cEntity, tv3d): x to its right, y ahead, z up
    void setLinkTarget(const LinkTarget& link);       // what cAISpline::ShuffleDown leaves in its T2
    void setRadius(int32_t radius);                   // SetRadius
    bool isEntity() const { return kind_ == Kind::Entity; }
    uint32_t entity() const { return entity_; }
    bool valid(const Game& game) const;               // IsValid: an entity still there, a link with both its nodes
    // GetWorldPos(mover, seed): an entity as it is, or with a mover where the two will meet; a link with the seed's wobble
    void worldPos(const Game& game, const Vehicle* mover, int seed, int32_t out[3]) const;
    // WillComplete(vehicle, .., noSample, nullptr): within the radius plus half a frame's travel (0x88 << the time slice,
    // x half the speed) plus 3 units (1 from 15 units a second), at least one unit; or, every 8th frame, having just
    // passed the target within ORBIT_SCALE times the radius (at least 20 units) since the last sample.
    // The time slice is 0: the port steps every vehicle every frame (cEntity::SetTimeSlice is not ported).
    bool willComplete(const Game& game, const Vehicle& vehicle, bool noSample = false);
private:
    static void meet(const Vehicle& target, const Vehicle* mover, int32_t out[3]);
    enum class Kind { None, Point, Entity, Link };
    Kind kind_ = Kind::None;
    int32_t pos_[3] = {0, 0, 0};
    bool hasRadius_ = false;
    int32_t radius_ = 0;         // +8 with flag bit 0
    uint32_t entity_ = 0;        // +0x10
    bool hasOffset_ = false;     // flag bits 2 and 3: pos_ is the offset from the entity
    LinkTarget link_;
    int16_t lastX_ = -1, lastY_ = -1;
    uint16_t flags_ = 0x7800;
};

// cDynamicAvoidance: the course round the obstacle TrafficAvoidance found. Given where the two will meet, it aims past
// the obstacle on the side the target lies (+0x34 is the radii added, inflated when they already overlap).
class DynamicAvoidance {
public:
    // cDynamicAvoidance::cDynamicAvoidance (source and obstacle radii as cVehicle::AvoidanceRadius gives them:
    // SetFatForAvoidancePurposes, +0x958, is not ported and nothing in the port's missions calls it)
    DynamicAvoidance(const Vehicle& source, const TrafficAvoidance::Intercept& hit, const int32_t target[3]);
    // the same from the source's position (cEntity +0x50), for a source that is not a vehicle (a ped: its radius is
    // the intercept's, cVehicle::AvoidanceRadius being for vehicles only)
    DynamicAvoidance(const int32_t source[3], const TrafficAvoidance::Intercept& hit, const int32_t target[3]);
    // cDynamicAvoidance::Calculate(nullptr, side): the point to steer at
    void calculate(int32_t out[3], bool& side) const;
private:
    int32_t sum_, at_[3], rel_[3], relLen_, targetUnit_[3], targetLen_, target_[3];
};

// cSimpleMover::ApplyDynamicAvoidance(target, nullptr, vehicles, false, ignore, side, nullptr): true when target now
// holds the way round a vehicle on the way there. ignore: a vehicle's uid not to go round (the task's own target).
bool ApplyDynamicAvoidance(Game& game, const Vehicle& vehicle, int32_t target[3], uint32_t ignore = 0);
