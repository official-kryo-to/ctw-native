// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cCoverPed: one ped of a CoverManager (covermanager.h, which is what a mission uses). He goes to the node his manager
// gives him, crouches there, comes out by turns to shoot at his target, and leaves it when the target is upon him or
// behind the cover, or when the node goes.
//
// Not ported: cCoverPed::AcquiredTarget and Ped::WhenAcquiresTarget (a ped with threats and no target takes the one his AI
// sensor cone locks on: the port has no cAISensorCone), so without SetTarget he gets one only from whoever hurts him.
#pragma once
#include "script/ped.h"
#include "script/pursuit.h"
#include <cstdint>
#include <functional>

namespace script {

enum PopOutType {   // ePopOutType: how he comes out of a node
    kPopOutOpen = 1,       // to its open point (as 0 and any other)
    kPopOutBothSides = 2,  // there, or as far to the other side
    kPopOutStand = 3,      // he stands up where he is
    kPopOutStandOrOpen = 4,
    kPopOutAny = 5,
};

enum PresetActionType { kPresetIdle = 0, kPresetFlee = 1, kPresetAttack = 2, kPresetKill = 3 };   // without a node, with a target

struct CoverNode {
    enum State { kUnused = 0, kFree = 1, kTaken = 2, kFar = 3 };
    int32_t pos[3] = {-0x1000, -0x1000, -0x1000};    // +0
    int32_t open[3] = {-0x1000, -0x1000, -0x1000};   // +0xC
    int32_t facing[3] = {0, 0, 0};   // +0x18: ten units long, away from the cover's back
    int angle = 0;                   // +0x24: degrees
    int32_t minDistance = 0;         // +0x28: a target nearer than this drives him out
    int32_t range = 0;               // +0x2C: he comes out for a target within it
    int popOut = 0;                  // +0x30
    int state = kUnused;             // +0x34
};

// A distance as the cover code takes it: the root of the sum of the squares; -0x1000 for an entity that is gone
int32_t CoverDistance(const Entity& entity, const int32_t point[3]);
// Whether the entity is behind the node's facing
bool BehindNode(const CoverNode& node, const int32_t at[3]);

class CoverPed : public Process {
public:
    enum Flags : uint32_t {   // +0x138
        kDiveFromCars = 1, kAlwaysDiveFromCars = 2, kDiveFromExplosions = 4, kAlwaysDiveFromExplosions = 8,
        kTargetMustStand = 0x10,   // no fire at a target that is down
        kPanicOnFire = 0x20, kKillFlags = 0x800000,   // 0x3000000 with every cKill
    };
    struct Waits { int inCover[2] = {30, 61}, inOpen[2] = {30, 61}; };   // frames, each from the first up to the second

    std::function<void()> onTargetNode, onLostCover, onNoCover;   // +0x150, +0x160, +0x170: called at once
    uint32_t flags = 0;
    bool run = false;                // +0x13C
    Waits waits;                     // +0x140

    const Ped& ped() const { return ped_; }
    const SimpleMover& target() const { return target_; }
    const CoverNode* node() const { return node_; }
    bool inCover() const { return inCover_; }
    void SetTarget(const SimpleMover& target);
    void Reset(bool clearOrders);

private:
    friend class CoverManager;
    using State = void (CoverPed::*)();
    void setDefaultCallbacks() override;
    CallBack call(State fn) { return process().call([this, fn] { (this->*fn)(); }); }   // cScriptProcessBase::Call
    void to(State state) { setState([this, state] { (this->*state)(); }); }
    void later(int frames, State fn) { wait(frames, [this, fn] { (this->*fn)(); }); }
    bool fit() const { return ped_.IsValid() && ped_.IsAlive(); }
    bool targetDown() const;
    bool targetInRange(int32_t range) const;
    bool flanked() const;
    uint32_t running() const { return run ? 0xC00000 : 0; }
    uint32_t killFlags() const { return flags & kKillFlags ? 0x3000000 : 0; }
    void moveTo(const int32_t point[3]);
    void freeNode();
    void letGo();
    // the states
    void idle();
    void hasTarget();
    void moveFromCover();
    void outInOpen();
    void moveToCover();
    void moveToOpen();
    void waitInCover();
    void hasLostCover();
    void noCoverFound();
    void attack();
    void dead();
    void finished();
    // the callbacks
    void atOpen();
    void atCover();
    void goToCover();
    void goFromCover();
    void findTarget();
    void nearTarget();
    void checkCover();
    void targetDead();
    void resetIdle() { Reset(false); }
    void resume();
    void panic();
    void dive();
    void diveFromCar();
    void diveFromExplosion();
    void damaged();
    void died();

    Ped ped_;                        // +0xE8
    CoverNode* node_ = nullptr;      // +0xF8: one of the manager's
    int threats_[3] = {0, 0, 0};     // +0x100
    int threatCount_ = 0;            // +0x10C
    SimpleMover target_;             // +0x110: a ped or the player
    int32_t targetNode_[3] = {-0x1000, -0x1000, -0x1000};   // +0x120: the node he is to take (none: all -0x1000)
    int preset_ = kPresetIdle;       // +0x12C
    bool toldNoCover_ = false;       // +0x130
    bool withoutTarget_ = false;     // +0x131: he takes cover with no target too
    bool hasNode_ = false;           // +0x132
    bool inCover_ = false;           // +0x133
    bool gone_ = false;              // +0x134: dead and let go, for the manager to count
};

}   // namespace script
