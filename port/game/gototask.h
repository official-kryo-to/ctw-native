// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include "aispline.h"
#include "driving.h"
#include "straightline.h"
#include <cstdint>
#include <memory>

class Game;

// Vehicle::SetGoTo and the tasks under it, as the original builds them:
//
//   ApplySensibleGoto: cTargetHarness over
//     cGotoTargetInVehicle (the "sensible" goto), which while the target is near enough drives straight at it
//       (cGotoTargetInVehicleStraightLine, or cAggressiveDriving for a vehicle) and otherwise follows the roads
//       (cGotoTargetInVehicleOnNetwork: cRejoinNetworkInVehicle, then a straight line to each of its spline's targets,
//       the next node from NetworkAStarHelper);
//     or those two straight away when it is not sensible.
//
// Task flags (iAITask +0xC) these ports read: bit 0 ApplyDynamicAvoidance; bit 5 no holding pattern; bit 12 no sampling
// of the car's path in cTarget::WillComplete; bit 17 restricted roads and the GPS's path control; bit 27 yoke +0xA6 (no
// wheeled reader); bit 29 no slowing for the target; bit 30 never completes.
// Not ported, each out of reach of every flag a port calls with:
//  - ApplyQueuingAvoidance (flag 4), ShouldConsiderEvasion (0x2000), ApplyAnyTempAction (0x4000), 0x200's gas, 0x8000's
//    lane steering, 0x10000's IsPositionOffRoad, flag 1's pedestrians through +0x948 bit 10.
//  - cAggressiveDriving's courses of action round its target (flags 8 and 0x10): with neither it drives at the target.
// Not ported, for what is missing from the port:
//  - iAITask::HandleDriveBy and HandleVehicleMountedWeapon (no drive-by, no vehicle weapons on an AI driver).
//  - cVehicle::SignalPossibleTakeDown and PropogateTakeDownTimer in cAggressiveDriving::OnCollision (the port's vehicles
//    have no take-down state).
//  - StandardSlice (the port steps every vehicle every frame, so the time slice is 0).
//  - Boats on the network (+0x64 bit 1): the port's AI drivers are cars, so the position constraints are for land.
//  - The sVirtYoke fields no wheeled vehicle reads: +0x30, +0x70, +0x7D, +0x7E, +0x88, +0x95, +0x99, +0xA3, +0xA4, +0xA6,
//    +0xA7 (set after the straight line has read it), +0xC1, +0xC2.

// What belongs to the car, not the task: cVehicle +0xB66 and +0xB68 in DrivingRecovery (the rest of it the straight
// line's), and the process manager's stuck record for its last frame's movement.
struct CarTaskState {
    DrivingRecovery recovery;
    DrivingStuck stuck;
    bool moved = false;
    int32_t before[3] = {0, 0, 0};
};

struct TaskIn {                  // sTaskIn
    Game& game;
    Vehicle& vehicle;
    CarTaskState& car;
    int speed;                   // cVehicle +0x955 (Vehicle::SetSpeed)
    bool end = false;            // +0x20: the task is told to finish
    bool mayFinish = true;       // +0x23: reaching the target ends the straight line
};

struct TaskOut {                 // sTaskOut
    Vehicle::Controls* yoke;     // +0
    bool done = false;           // +8
    bool success = false;        // +9
    bool remove = false;         // +0xA
    void finish(bool ok) { done = remove = true; success = ok; }
};

class VehicleTask {              // iAITask
public:
    explicit VehicleTask(uint32_t flags) : flags_(flags) {}
    virtual ~VehicleTask() = default;
    virtual void process(const TaskIn& in, TaskOut& out) = 0;
    uint32_t flags() const { return flags_; }
    const VehicleTask* subTask() const { return sub_.get(); }
protected:
    void processSubTask(const TaskIn& in, TaskOut& out);        // ProcessSubTask
    void handleStdTaskRequests(const TaskIn& in, TaskOut& out); // HandleStdTaskRequests
    void addStraightLine(const TaskIn& in, AITarget* target, uint32_t flags);
    uint32_t flags_;
    std::unique_ptr<VehicleTask> sub_;
};

// cGotoTargetInVehicleOnNetwork: state (+0xF3) 0 rejoining the network; 1 following the spline; 2 on the last link, the
// target on it; 3 there, watching that the target stays on it (every 240 frames); 4 no way there.
class OnNetworkTask final : public VehicleTask, private NodeProvider {
public:
    OnNetworkTask(AITarget* target, uint32_t flags, int16_t factor) : VehicleTask(flags), target_(target), factor_(factor) {}
    void process(const TaskIn& in, TaskOut& out) override;
    int state() const { return state_; }
    const AISpline& spline() const { return spline_; }
private:
    int nextNode(int a, int b, int* lane, int metaNode) override;   // GetNextNode
    void addGoto(const TaskIn& in);                                  // AddGoto
    void setLinkTarget();
    int32_t linkRadius() const;
    Game* game_ = nullptr;
    AITarget* target_;           // +0x18
    AISpline spline_;            // +0x20
    AITarget link_;              // +0x88: the spline's T2
    int16_t factor_;             // +0xF0
    uint8_t wait_ = 0;           // +0xF2
    uint8_t state_ = 0;          // +0xF3
    bool cop_ = false;           // +0xF4
    int network_ = 2;            // +0xF5
    bool hit_ = false;           // +0xF6
    bool recursing_ = false;     // +0xF7
};

// Vehicle::SetGoTo: the harness (with the target its tasks point at) and what the car keeps between gotos.
class VehicleGoTo {
public:
    // ApplySensibleGoto(harness, flags, keepGoing, sensible, distance, factor)
    void setGoTo(const int32_t point[3], uint32_t flags, bool keepGoing = false, bool sensible = false,
                 int32_t distance = 0, int32_t factor = 0x1000);
    void setGoToEntity(uint32_t uid, uint32_t flags, bool keepGoing, bool sensible, int32_t distance, int32_t factor,
                       const int32_t* offset = nullptr);   // offset: from the entity (AITarget::setEntity)
    void clear();                                 // the order removed
    bool active() const { return task_ != nullptr; }
    // cTargetHarness::Process: this frame's yoke; true once the order has finished (that frame's yoke still stands)
    bool process(Game& game, Vehicle& vehicle, int speed, Vehicle::Controls& yoke);
    const VehicleTask* task() const { return task_.get(); }
    const CarTaskState& carState() const { return car_; }
private:
    void apply(uint32_t flags, bool keepGoing, bool sensible, int32_t distance, int32_t factor);
    std::unique_ptr<AITarget> target_;   // +0x18 of the harness (on the heap: the tasks point at it, and this moves)
    std::unique_ptr<VehicleTask> task_;
    CarTaskState car_;
};

// cRejoinNetworkInVehicle::CopyInfoTo: the spline set from the link the vehicle is on, with its parameter there. False
// (distance -0x1000) when there is no link; it remembers the link for 10 frames per vehicle.
bool CopyInfoTo(Game& game, AISpline& spline, const Vehicle& vehicle, NodeProvider* provider, uint32_t flags,
                int32_t& distance);
void ResetRejoinCache();   // cRejoinNetworkInVehicle::Reset

// GetClosest(pos, last, avoid) over the seven way points of cGotoTargetInVehicleOnNetwork (dword_482134): the nearest
// within 4000 units (with `avoid`, only those nearer it than pos is); `last` the index of the last way point. -1: none.
int GetClosestWayPoint(const int32_t wayPoints[7][3], const int32_t pos[3], int& last, const int32_t* avoid);
// HandleFarDistance: a target 750 units or more from `from` gives way to the next way point on the way round to the
// one nearest it; true when it did
bool HandleFarDistance(const int32_t wayPoints[7][3], int32_t target[3], const int32_t from[3]);
// cTarget::ToLinkSpace: how far along the link a position is, its lane and the lanes there; true when it is on the link
bool ToLinkSpace(const RoadNetwork& roads, const LinkTarget& link, const int32_t pos[3], int16_t& ratio, int& lane,
                 int& lanes);
