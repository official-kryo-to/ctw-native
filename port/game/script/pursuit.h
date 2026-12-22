// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The helper scripts many missions share for a chase: cars that hunt the player with a wanted level of their own whatever
// his is (cPretendCopCar, cPretendCopForce) and the watch on somebody he must not lose (cPursuitMonitor).
// A mission keeps them as members and calls each one's tick(game) from its onFrame, once a frame.
#pragma once
#include "mission.h"
#include "peds.h"
#include "vehicle.h"
#include <cstdint>
#include <functional>
#include <vector>

namespace script {

int RandomInt(int a, int b);   // RandomInt(int, int): from the lower up to, not including, the higher

// A cScriptProcess whose events come from entities' listeners (cEntity::WhenDead, WhenEntersVicinityOf, ...): a listener
// queues its callback every frame its condition holds, delivered at the next cEventManager::Process, until Stop.
class Process {
public:
    virtual ~Process() = default;
    Process() = default;
    Process(const Process&) = delete;
    Process& operator=(const Process&) = delete;
protected:
    void poll();                                                                  // the listeners' conditions, once a frame
    void listen(std::function<bool()> test, std::function<void()> fn, uint32_t priority = 0);
    void wait(int frames, std::function<void()> fn) { process_.wait(frames, std::move(fn)); }   // TimerImpl::Wait
    void stop() { process_.stop(); listeners_.clear(); }                          // cScriptProcessBase::Stop
    void setState(std::function<void()> state) { stop(); setDefaultCallbacks(); state(); }   // cScriptProcessBase::SetState
    virtual void setDefaultCallbacks() {}
    const ScriptProcess& process() const { return process_; }
    Game* g_ = nullptr;
private:
    struct Listener { std::function<bool()> test; CallBack callback; };
    std::vector<Listener> listeners_;
    ScriptProcess process_;
};

// cPursuitMonitor: tells its script when the target gets farther from the player than `distance`, when it comes back, and
// when it has been away for lostFrames (then it is over). Either one's death stops it.
class PursuitMonitor : public Process {
public:
    int lostFrames = 0;            // +0x128
    int distance = 0;              // +0x12C, in units
    std::function<void()> onLost, onOutOfRange, onInRange;   // +0xE8, +0xF8, +0x108; called at once
    void start(Game& g, uint32_t uid, bool isVehicle);   // the target (+0x118) and SetState(State_InRange)
    void finish();                 // SetState(State_Finished)
    void tick(Game& g);
    bool running() const { return target_ != 0; }
private:
    const int32_t* targetPos(bool& alive) const;
    void listenDeaths();
    bool within() const;
    void stateInRange();
    void stateOutOfRange();
    uint32_t target_ = 0;
    bool targetIsVehicle_ = false;
};

// cPretendCop: one of the people in such a car
class PretendCop : public Process {
public:
    ~PretendCop() override;
    int weapon = 8;                // +0x11C
    int fireChance;                // +0x120: RandomInt(50, 100)
    int burstTime = 1;             // +0x124
    PretendCop();
    void setBurstTime(int frames);     // the field and, when he is alive, Ped::SetBurstTime
    void setFireChance(int chance);
    void setWeapon(int type);
    uint32_t uid() const { return ped_; }
    Pedestrians::Ped* ped() const;       // null: no longer valid
    bool alive() const;
    bool inRange() const { return inRange_; }   // +0x110: enters at 65 units of the player, leaves at 80
private:
    friend class PretendCopCar;
    friend class PForceCarBase;
    bool useSpecificPed(Game& g, uint32_t uid);
    bool create(Game& g, int pedType, ::Vehicle& car, int seat);
    void arm(Pedestrians::Ped& p);
    void cleanup();
    void exitCar();                      // Event_ActuallyExitCar
    void attackOnFoot() {}
    void setDefaultCallbacks() override;
    void release();
    uint32_t ped_ = 0;                   // +0xE8
    bool inRange_ = false;
};

// cPForceCarBase: the car and its two people
class PForceCarBase : public Process {
public:
    ~PForceCarBase() override;
    PretendCop cops[2];                  // +0xE8, +0x210
    bool respawn[2] = {true, true};      // +0x374, +0x375: with both clear the next car is put off, asked every five frames
    void setWeapon(int type) { for (PretendCop& cop : cops) cop.setWeapon(type); }   // SetWeapon(eWeaponType)
    void setBurstTime(int frames) { for (PretendCop& cop : cops) cop.setBurstTime(frames); }   // (inlined at every caller)
    void setFireChance(int chance) { for (PretendCop& cop : cops) cop.setFireChance(chance); }
    uint32_t vehicleUid() const { return vehicle_; }   // +0x338 (0: none)
    ::Vehicle* vehicle() const;            // null: no longer valid
protected:
    void removeTeam();                   // Remove()
    void releaseVehicle();
    bool playerInIt() const;
    uint32_t vehicle_ = 0;
    int vehicleId_ = -1;                 // +0x360
    int pedType_ = 0;                    // +0x368
    int respawnDelay_ = 0xB4;            // +0x370
    bool secondAttached_ = false;        // +0x349
    bool playerUsed_ = false;            // the vehicle's +0x945 bit 3: the player has driven it
};

// cPretendCopCar: makes the car out of sight on a road near the player, has it chase him by a wanted level of its own,
// lets its people out when he is on foot or it is stuck, and makes the next one when it is lost, wrecked or taken down.
class PretendCopCar : public PForceCarBase {
public:
    // Starts in 1 to 19 frames (+ extraDelay: SetDelayedAutoCreate). vehicleId: a car or bike. level: the eWantedLevel it
    // chases with (2 or more: from the start). respawnDelay: frames after a wreck or takedown. A third argument of the
    // original, the flashlight, changes nothing here (see removeTeam in the .cpp). secondAttached: the second one would hang
    // on the outside; the port makes only the driver then.
    void setAutoCreate(Game& g, int vehicleId, int pedType, int level, int respawnDelay, bool secondAttached, int extraDelay = 0);
    std::function<void()> onTakeDown;    // +0x388, called at once
    void end();                          // Stop, SetPursuitStatus(0), Remove: what every owner's clean-up does
    void tick(Game& g);
private:
    void setDefaultCallbacks() override;
    bool create();                       // CreatePretendCopCar
    void clearPursuit();
    void autoCreate();                   // Event_AutoCreate
    void stateAutoCreate();
    void listenChase();
    void stateNull();
    void updateNull();
    void stateStuck();
    void updateStuckness();
    void pedsGetOut();
    void stateRespawn();
    void stateDead();
    void takenDown();                    // HandleDataEvent(cTakeDownDataEvent)
    void stateTakeDown();
    void updateTakeDown();
    bool anyoneInRange() const;
    int level_ = 2;                      // +0x384
    uint32_t stuckFrame_ = 0;            // +0x37C
    ScriptCallbackOwner dataEvents_;     // (the process list's: Stop leaves it)
    bool listening_ = false;
};

// cPretendCopForce: up to four of them
class PretendCopForce : public Process {
public:
    PretendCopCar cars[4];               // +0xE8, 0x398 each
    bool cleanAtPoint = false;           // +0xF49: end it all once the player is within radius of point
    int32_t point[3] = {0, 0, 0};        // +0xF50
    int32_t radius = 0x50000;            // +0xF4C
    void start(Game& g, int vehicleId, int pedType, int count, int level, int respawnDelay, bool secondAttached,
               int extraDelay = 0);      // Start / StartDelayed
    void setBurstTime(int a, int b = -1);    // each car RandomInt(a, b); b -1: a
    void setFireChance(int a, int b = -1);
    void cleanup();
    void tick(Game& g);
private:
    bool checkAutoClean() const;
    void update();
};

}
