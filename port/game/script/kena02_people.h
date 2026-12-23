// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Who and what KEN_A02 (namespace kena02) is made of: the training dummy, the dojo's camera, the teacher, the lookout, the
// thugs on the ground and on the roof, the restaurant's owner and the two processes that show a hint after a while.
// port/game/kena02.cpp owns them and calls each one's tick once a frame.
//
// Not ported: cCoverManager and cCoverPed, which take over the armed ground thug and the roof thug once the fight has begun
// Not ported: Ped::SetPlayAnim and Ped::SetStopAnim (the roof thug's bat, the teacher's clapping: no scripted animations)
// Not ported: Ped::SetConstraintArea and Ped::ClearConstraintArea (the area the roof thug is kept in)
// Not ported: Ped::SetIsBleeding (the owner's trail of blood) and the ePedIdle of the teacher's Ped::SetIdle
#pragma once
#include "doors.h"
#include "dummy.h"
#include "forcecam.h"
#include "script/ped.h"
#include "script/prop.h"
#include "script/pursuit.h"
#include "script/world.h"
#include <cstdint>
#include <functional>

namespace kena02 {

int32_t distance(const int32_t a[3], const int32_t b[3]);   // in all three, truncated
bool missionHelp(Game& g, int id, unsigned frames);         // cContextHelp::DisplayMissionHelpKey(id, true, frames, true)
void clearHud(Game& g);                                     // DeleteQueue, DeleteCurrentObjective, DeleteCurrentHelp

class Actor : public script::Process {   // a cScriptProcess, and what these have to do with the player
public:
    void tick(Game& g) { g_ = &g; poll(); }
protected:
    static script::EntityRef player() { return script::EntityRef::player(); }
    script::SimpleMover playerMover() const { return script::SimpleMover::OfPlayer(*g_); }
    void playerPos(int32_t out[3]) const;
    int32_t playerDistance(const int32_t at[3]) const;
};

class HealthMonitor : public Actor {   // cHealthMonitor
public:
    void start(Game& g, const script::DynamicProp& prop) { g_ = &g; prop_ = &prop; setState([this] { restoreHealth(); }); }
    void end() { stop(); }
private:
    void restoreHealth();
    const script::DynamicProp* prop_ = nullptr;   // +0xE8
};

class Dummy : public Actor {   // cDummy
public:
    ~Dummy() override { prop_.Delete(); }   // (what the script still holds goes with it)
    void make(Game& g, const int32_t pos[3], int heading);
    void giveBlip();
    void deleteBlip() { marker_.Delete(); }
    void initialProofs() const { prop_.SetProofs(true, true, true, true, true, false, false, true, false); }
    void open() const;       // aimed at first of all, and hit by anything
    void close() const;      // neither
    void shotsOnly() const;  // and not by fists
    void breakable();        // the next shot breaks it
    void restoreHealth() const { prop_.SetHealth(127); }
    void cleanup();
    const script::DynamicProp& prop() const { return prop_; }
    bool hitByPlayer() const { return prop_.LastDamagedByPlayer() && prop_.GetDamagedInLastFrame(); }
private:
    void setDefaultCallbacks() override;
    void hit(void (TrainingDummy::*react)(int32_t, int32_t), int shrapnel);
    void updateWobbler();
    void makeShrapnel(int count);
    void returnToSpawn();
    TrainingDummy wobble_;           // +0xE8 .. +0xF8, +0x258, +0x25C
    bool restores_ = false;          // +0xFC
    HealthMonitor health_;           // +0x100
    script::DynamicProp prop_;       // +0x1F8
    int heading_ = 0;                // +0x20C
    script::Marker marker_;          // +0x210
    int32_t pos_[3] = {0, 0, 0};     // +0x228
};

// cForceCam: ForceCamVolume, and what it does to the camera
class ForceCam {
public:
    void set(Game& g, const int32_t dojo[3], const int32_t half[2], const int32_t zoom[3], int32_t radius);   // cKEN_A02::SetForceCam
    void setZoom(bool on) { volume_.setZoomEnabled(on); }
    void end(Game& g);   // Stop and CameraImpl::RestoreCamera
    void tick(Game& g);
    bool active() const { return on_ && volume_.active(); }
private:
    void release(Game& g);
    ForceCamVolume volume_;
    bool on_ = false;
    int32_t eye_[3] = {0, 0, 0};
    uint16_t yaw_ = 0, pitch_ = 0;
};

class Teacher : public Actor {   // cTeacher
public:
    ~Teacher() override { if (g_) door_.release(*g_); }
    std::function<void()> onFled, onAttackedAfter, onDead;   // +0xF0, +0x100, +0x110
    void make(Game& g);
    void tick(Game& g) { Actor::tick(g); door_.tick(g); }
    void monitorPosition();          // cTeacher::MonitorTeacherPos
    void rest() { setState([] {}); }   // cTeacher::NoState
    void blip();
    void deleteBlip() { marker_.Delete(); }
    void lead();                     // the training is over: to the dumpster
    void walkToDumpster();           // cKEN_A02::WalkTeacher
    void goToRestaurant();
    void remove() { marker_.Delete(); if (ped_.IsValid()) ped_.Delete(false); }
    bool attacked() const { return attacked_; }
    const script::Ped& ped() const { return ped_; }
private:
    void setDefaultCallbacks() override;
    void dead(); void damaged(); void attackedDuringTraining(); void attackedAfterTraining();
    void atDumpster(); void lookAtPlayer();
    void follow(const int32_t (*way)[3], int points, uint32_t flags, std::function<void()> end);
    bool afterTraining_ = false, attacked_ = false;   // +0xE8, +0xE9
    DoorHandler door_;                 // +0x120
    script::Ped ped_;                  // +0x258
    int index_ = 0;                    // +0x268
    script::Marker marker_;            // +0x270
    int32_t home_[3] = {0, 0, 0};      // +0x288
};

class Thug : public Actor {   // what cLookOutPed, cGroundThug and cRoofThug have in common
public:
    const script::Ped& ped() const { return ped_; }
    bool blipped() const { return marker_.IsValid(); }
    bool smallBlip() const { return small_; }
    void giveSmallBlip(); void giveBigBlip();
    void attackRelease();              // the mission is lost: he goes for the player, and nobody holds him any more
protected:
    void create(Game& g, const int32_t pos[3], int heading);
    void gone();                       // dead, or as good as
    script::Marker marker_;
    script::Ped ped_;
    bool small_ = false;
};

class LookOut : public Thug {   // cLookOutPed
public:
    void remake(Game& g);
private:
    void setDefaultCallbacks() override;
    void toCover(); void getToCoverPoint();
    script::Area trigger_;             // +0xE8
    bool atCorner_ = false, damaged_ = false, watching_ = false;   // +0xF8, +0xF9, +0xFA
};

class GroundThug : public Thug {   // cGroundThug
public:
    void make(Game& g, const int32_t pos[3], int heading, const int32_t lookout[3], const int32_t cover[3], bool armed);
    void toLookout();                  // cGroundThug::SetStateGetToLookoutPoint, as a state
private:
    void setDefaultCallbacks() override;
    void attackPlayer(); void getOutOfCover(); void toCover();
    script::Area near_;                // +0xF8
    bool armed_ = false;               // +0x11A
    int32_t cover_[3] = {0, 0, 0}, lookout_[3] = {0, 0, 0};   // +0x164, +0x170
};

class RoofThug : public Thug {   // cRoofThug
public:
    void make(Game& g, const int32_t pos[3], int heading, const int32_t attack[3], const int32_t cover[3], const script::Ped& owner);
    void hasBeenAttacked();
    void fallen() { gone(); }          // off the roof: he does not count any more
    void attackRelease() { ped_.SetTargetable(true); ped_.ClearConstraintArea(); roof_.Delete(); owner_.Release(); Thug::attackRelease(); }
    bool attacked() const { return attacked_; }
private:
    void setDefaultCallbacks() override;
    void beforeAttackingOwner(); void hitOwner(); void makeOwnerCry(); void strafe(bool attack);
    bool attacked_ = false;            // +0x109
    script::Area roof_;                // +0xF8
    script::Ped owner_;                // +0x148
    int32_t pos_[3] = {0, 0, 0}, cover_[3] = {0, 0, 0}, attack_[3] = {0, 0, 0};   // +0x158, +0x164, +0x170
};

class Owner : public Actor {   // cOwnerPed
public:
    void make(Game& g);
    void giveBigBlip(); void giveSmallBlip();
    void deleteBlip() { marker_.Delete(); }
    void getKickedIn();                // with the times it takes
    void saved() { saved_ = true; }    // +0xEA: the thug has the player to see to
    void leaveRoof() { onRoof_ = false; }
    void release() { marker_.Delete(); if (ped_.IsValid()) ped_.Release(); }
    void remove() { marker_.Delete(); if (ped_.IsValid()) ped_.Delete(false); }
    const script::Ped& ped() const { return ped_; }
private:
    void setDefaultCallbacks() override;
    void gettingKickedIn(); void lookAtPlayer();
    bool warned_ = false, saved_ = false, onRoof_ = false;   // +0xE8, +0xEA, +0xEB
    uint32_t warnFrame_ = 0, deadFrame_ = 0;                 // +0xF4, +0xF8
    script::Marker marker_;            // +0x100
    script::Ped ped_;                  // +0x118
};

class PromptTimer : public Actor {   // cPromptTimer: how to aim, then where to go, when he takes his time
public:
    void start(Game& g);
    void end() { stop(); }
};

class DumpHelp : public Actor {   // cDumpHelp: what else lies in dumpsters
public:
    void start(Game& g);
    void end() { stop(); }
};

}   // namespace kena02
