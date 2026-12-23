// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The people of KEN_A11 (namespace kena11): the man who runs from the house to his gang (cRunner), the gang waiting in the
// alley (cGang) and the two bosses who come for them (cBoss). port/game/missions/kena11.cpp owns them and calls each one's
// tick once a frame.
#pragma once
#include "script/covermanager.h"
#include "script/ped.h"
#include "script/pursuit.h"
#include "script/vehicle.h"
#include "script/world.h"
#include <cstdint>
#include <functional>

namespace kena11 {

constexpr int32_t fx(double v) { return (int32_t)(v * 4096); }   // (toward zero, as the binary's constants are)
constexpr int kGangster = 8;   // ePedType

// A cScriptProcess with the player's and the peds' listeners that the port has no list for: they are watched here
class Actor : public script::Process {
public:
    void tick(Game& g) { g_ = &g; poll(); }
protected:
    script::EntityRef player() const { return script::EntityRef::player(); }
    bool playerDrives(const script::Vehicle& car) const;        // Ped::GetVehicle() == car
    void whenPlayerEntersVehicle(std::function<void()> fn);     // Ped::WhenEntersVehicle on the player
    void whenOutOfVehicle(const script::Ped& ped, std::function<void()> fn);   // Ped::WhenExitsVehicle; ped is a member
};

// cRoute for a ped, with what cRunner::Create asks of it: from point to point, each reached within `radius`, once through
class Route : public Actor {
public:
    std::function<void()> onDone;   // +0x110, called at once
    void start(Game& g, const script::Ped& ped, const int32_t (*points)[3], int count, int32_t radius, uint32_t flags, bool running);
    bool ended() const { return ended_; }
private:
    void update();
    void nextPoint();
    void end();
    script::Ped ped_;                        // +0x100
    script::Area area_;                      // +0x138
    const int32_t (*points_)[3] = nullptr;   // +0x198
    int count_ = 0, index_ = 0;              // +0x1A0, +0x130
    int32_t radius_ = 0;                     // +0x1A8
    uint32_t flags_ = 0;                     // +0x1D4
    bool running_ = false, ended_ = false;   // +0x1CE, +0x181
};

class Runner : public Actor {
public:
    void create(Game& g, const script::Ped& ped, const int32_t (*points)[3], int count, int delay);
    const script::Ped& ped() const { return ped_; }
    void tick(Game& g);
    enum State { kNone, kRoute, kWait, kAttack, kStrafe, kApproach };
    State state() const { return state_; }
private:
    void setDefaultCallbacks() override;
    void dead();
    void route();
    void routeDone();
    void waitForPlayer();
    void trigger();
    void attack();
    void strafe();
    void approach();
    script::Ped ped_;         // +0xE8
    script::Marker marker_;   // +0xF8
    Route route_;             // +0x110
    script::Area area_;       // +0x2F0
    int delay_ = 0;           // +0x300
    State state_ = kNone;
};

class Gang : public Actor {
public:
    std::function<void()> onEnemyDead;   // +0x1B90
    void create(Game& g, std::function<void()> onAttack);
    const script::Ped& ped(int i) const { return peds_[i]; }
    const script::Vehicle& car() const { return car_; }
    script::CoverManager& cover() { return cover_; }
    void tick(Game& g) { Actor::tick(g); cover_.tick(g); }
private:
    void setupGoon(const script::Ped& ped);
    void idle();
    void attack();
    void carDamaged();
    void pedDead();
    script::Area area_;                // +0x1B58
    void removeNodes();
    script::CoverManager cover_;       // +0xE8
    bool carGone_ = false;             // +0x1B00: the car no longer gives cover
    script::VehicleType carType_;      // +0x1B78
    script::Vehicle car_;              // +0x1B68
    script::Ped peds_[2];              // +0x1B08, +0x1B18
    script::Marker markers_[2];        // +0x1B28, +0x1B40
    std::function<void()> onAttack_;   // +0x1B80
};

class Boss : public Actor {
public:
    std::function<void()> onDead;   // +0x140
    void loadCar(Game& g) { carType_.Load(g, 1); }
    void create(Game& g, const script::Vehicle& vehicle);   // invalid: he comes in a car of his own; else as its passenger
    void setEscape(std::function<void()> onEscaped);
    void release();
    const script::Ped& ped() const { return ped_; }
    const script::Vehicle& vehicle() const { return vehicle_; }
    enum State { kNone, kEnter, kPassenger, kAttack, kStrafe, kEscapeToCar, kEscapeInCar, kFleeInCar, kSwerve,
                 kEscapeOnFoot, kFleeOnFoot };
    State state() const { return state_; }
private:
    void setDefaultCallbacks() override;
    void enter();
    void stopCar();
    void getOut();
    void passenger();
    void attack();
    void strafe();
    void strafeEdge();
    void escapeToCar();
    void escapeInCar();
    void nextInCar();
    void fleeInCar();
    void carDamaged();
    void swerve();
    void fightWithoutCar();
    void escapeOnFoot();
    void atPoint();
    void fleeOnFoot();
    script::Ped ped_;                       // +0xE8
    script::Marker marker_;                 // +0xF8
    script::Vehicle vehicle_;               // +0x110
    script::VehicleType carType_;           // +0x120
    std::function<void()> onEscaped_;       // +0x130
    int edges_ = 0;                         // +0x128: how many more times STRAFE sends him to a side
    int32_t side_ = 0;                      // +0x12C: how far, and to which
    script::Area area_, target_;            // +0x150, +0x160
    int spawn_ = 0;                         // +0x170
    const int32_t (*route_)[3] = nullptr;   // +0x178
    int count_ = 0, index_ = 0;             // +0x180, +0x184
    int health_ = 0;                        // +0x188: the vehicle's, when last looked at
    State state_ = kNone;
};

}   // namespace kena11
