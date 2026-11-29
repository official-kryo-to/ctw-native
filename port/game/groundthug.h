// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// kena02::cGroundThug - the cover/lookout melee enemy from the kena02 mission scripts of the Android
// 4.4.243 ARM64 libGame.so, ported as a reusable, engine-independent decision component.
//
// The original is a cScriptProcessBase coroutine: it drives its ped through states by registering engine
// callbacks (TimerImpl::Wait, Entity::WhenEntersVicinityOf, Entity::WhenDead/WhenDamaged) and actuating the
// ped with Ped::SetGoTo / SetIdle / SetKill / Entity::TurnTo. This component ports the portable part of that:
// the STATE GRAPH, the real timers/distances/conditions, and the ped COMMANDS each transition intends. It is
// re-expressed as a polled update(WorldInputs) that a future kena02.cpp (the caller) actuates: the caller
// feeds it the ped/player positions and the trigger/damage/death events the engine would have delivered as
// callbacks, and actuates the Action values it emits with the real ped routines. See groundthug.cpp for the
// per-routine evidence (addresses, constants) and the "observation vs assumption" notes.

#pragma once
#include <cstdint>
#include <functional>
#include <vector>

namespace kena02 {

// tv3d<cFixed<20,12>>: the original's world vector, three Q12 fixed-point components (4096 == 1.0 world unit).
struct Vec3 {
    int32_t x = 0, y = 0, z = 0;
};

// The persistent states a cGroundThug can be in (cScriptProcessBase::SetState targets). The "SetState*" and
// "GotTo*" original routines are transition helpers/arrival callbacks, folded into the transitions here.
enum class State {
    WaitForPlayer,     // cGroundThug::WaitForPlayer   - spawned, ped idle, awaiting a trigger
    GetToLookoutPoint, // cGroundThug::GetToLookoutPoint - walking to the lookout point, awaiting arrival
    LookoutForPlayer,  // cGroundThug::LookoutForPlayer  - arrived, holding for a random 30..60 ticks
    GetToCoverPoint,   // cGroundThug::GetToCoverPoint   - walking to the cover point, awaiting arrival
    StayInCover,       // cGroundThug::StayInCover       - arrived and idle, holding for a random 30..120 ticks
    GetOutOfCover,     // cGroundThug::GetOutOfCover     - closing on the lookout point to engage the player
    AttackPlayer,      // cGroundThug::AttackPlayer      - committed to killing the player
    Dead,              // cGroundThug::ThugDied          - dead/released, terminal
};

// The ped command a transition intends. The caller turns each into a real engine call (see header banner and
// the hooks section of groundthug.cpp). This is data only: the component never touches a ped.
enum class ActionKind {
    Idle,          // Ped::SetIdle(0,0)
    GoTo,          // Ped::SetGoTo(point, 0)
    TurnToPlayer,  // Entity::TurnTo(player)
    Attack,        // Ped::SetKill(player, ranged ? 0x10000000 : 0)
    Cleanup,       // delete the big/small blip marker and Entity::Release the ped
};

struct Action {
    ActionKind kind;
    Vec3 point;          // valid for GoTo (the SetGoTo target)
    bool ranged = false; // valid for Attack: true == armed ranged kill, false == melee kill
};

// What the caller feeds in each tick: the ped/player state and the events the engine delivered as callbacks.
struct WorldInputs {
    Vec3 pedPos;                   // Entity::GetPosition of the thug's ped
    Vec3 playerPos;                // the player's position (unused by the current graph; see hooks)
    int  dtTicks = 1;              // TimerImpl ticks elapsed since the last update
    bool playerInTriggerArea = false; // the player entered the melee trigger Area (Entity::WhenEnters)
    bool damaged = false;          // Entity::WhenDamaged fired this tick
    bool died = false;             // Entity::WhenDead fired this tick
};

// Verified constants (addresses are file offsets into libGame.so; see groundthug.cpp for the instructions).
constexpr int32_t kArriveDist   = 0x3000; // 3.0 world units: vicinity/arrival radius (0xac1284, 0xac1474, 0xabac88)
constexpr int kLookoutWaitMin   = 30;     // RandomInt(30,60) lookout hold          (GotToLookoutPos 0xac1324)
constexpr int kLookoutWaitMax   = 60;
constexpr int kCoverWaitMin     = 30;     // RandomInt(30,120) cover hold            (GotToCover 0xac1524)
constexpr int kCoverWaitMax     = 120;
constexpr int kGetOutPollTicks  = 10;     // re-poll cadence while closing           (GetOutOfCover 0xabad04)
// Ped-setup values MakeGroundThug applies when armed; reported as hooks, not actuated here:
constexpr int kArmedWeaponType  = 5;      // Ped::GiveWeapon(5, -1, 0)               (0xac093c)
constexpr int kArmedAccuracy    = 3641;   // Ped::SetAccuracy(0xe39)                 (0xac0950)
constexpr int kDamageMultiplier = 180;    // Ped::SetDamageTakenMultiplier(0xb4)     (0xac0878)

class GroundThug {
public:
    // Deterministic inclusive RandomInt(lo,hi) hook so tests can pin the random holds. Defaults to the midpoint.
    using RandomIntFn = std::function<int(int lo, int hi)>;

    // cGroundThug::MakeGroundThug(pos, heading, lookoutPoint, coverPoint, armed). Stores the points and the
    // armed flag and sets the initial state WaitForPlayer. (0x00ac079c)
    void make(const Vec3& pos, int heading, const Vec3& lookoutPoint, const Vec3& coverPoint, bool armed,
              RandomIntFn rng = {});

    // Mission-script entry points (the original's public SetState* helpers). The kena02 script kicks the thug
    // into the patrol loop with one of these; the loop then oscillates cover<->lookout on its own.
    std::vector<Action> beginLookoutPatrol(); // cGroundThug::SetStateGetToLookoutPoint (0x00ac1204)
    std::vector<Action> beginCoverPatrol();   // cGroundThug::SetStateGetToCoverPoint   (0x00ac13f4)

    // cGroundThug::PlayerCloseToGroundPeds (0x00abaaec): send the thug to close on the lookout point and
    // engage. SetDefaultCallbacks wires this to the trigger Area automatically for MELEE thugs only (armed==0);
    // the mission script calls it directly for armed thugs, so it is exposed here for either kind.
    std::vector<Action> engagePlayer();

    // One tick of the FSM. Returns the ped commands emitted this tick (usually zero or one).
    std::vector<Action> update(const WorldInputs& in);

    // cGroundThug::AttackRelease (0x00abd948): tear the thug down (stop attacking, drop marker, release ped).
    std::vector<Action> release();

    State state() const { return state_; }
    bool armed() const { return armed_; }
    bool wasDamaged() const { return wasDamaged_; }     // the +0x119 flag set by ThugDamaged
    int lookoutHold() const { return lookoutTimer_; }
    int coverHold() const { return coverTimer_; }
    const Vec3& lookoutPoint() const { return lookout_; }
    const Vec3& coverPoint() const { return cover_; }

private:
    bool arrivedAt(const Vec3& pedPos, const Vec3& target) const; // |ped-target| < kArriveDist
    bool handleDeathOrDamage(const WorldInputs& in, std::vector<Action>& out); // ThugDied / ThugDamaged

    State state_ = State::WaitForPlayer;
    Vec3 lookout_{};   // +0x170  (MakeGroundThug arg 3; SetGoTo target of the lookout states)
    Vec3 cover_{};     // +0x164  (MakeGroundThug arg 4; SetGoTo target of the cover states)
    Vec3 spawnPos_{};  // +0x158
    int heading_ = 0;  // +0x11c
    bool armed_ = false;    // +0x11a
    bool wasDamaged_ = false; // +0x119
    int lookoutTimer_ = 0;  // +0x120  RandomInt(30,60)
    int coverTimer_ = 0;    // +0x124  RandomInt(30,120)
    int pollTimer_ = 0;     // GetOutOfCover 10-tick re-poll
    RandomIntFn rng_;
};

} // namespace kena02
