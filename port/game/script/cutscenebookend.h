// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cCutsceneBookend (gpCutsceneBookend, Game::cutsceneBookend): the short scene in the game before or after a sequence, in
// which people, or cars, go to their places while the camera flies to the sequence's first key. A mission says who goes
// where, starts it, and is called back once they are all there:
//
//     auto& b = g.cutsceneBookend;
//     b.Reset(g, seq);                                  // seq: g.loadSequence("CSS_...seq")
//     b.AddEntity(script::SimpleMover::OfPlayer(g), pos, lookAt);
//     b.SetDoor(b.AddEntity(ling, pos2, 0x1E), doorPos, 90, true);   // she comes out of a door first
//     b.AddArea(centre, half);                          // no traffic may stand here
//     b.Start(process.call([this] { g_->playSequence(seq_); }), 300, true, -1, false, false, true);
//     ...
//     b.Release();                                      // when the sequence is over
//
// When a car is in the way, someone is not there after `timeout` frames, or someone falls into the water, the screen fades
// and they are put in their places. The callback comes either way; failed() says which.
//
// Not ported: cPlayerCarPreserver (the car the player last drove, which the original moves out of the scene to a place each
// mission names; a task of its own): the car the player is in is looked at, and it stays where it is.
// Not ported: the player walking from a vehicle he sits in (the port walks him on foot only: Game::scriptWalk); the time-out
// takes him out of it.
#pragma once
#include "../doors.h"
#include "../events.h"
#include "../mission.h"
#include "area.h"
#include "ped.h"
#include "vehicle.h"
#include <cstdint>
#include <memory>

class Game;
class Sequence;

namespace script {

class CutsceneBookend {
public:
    static constexpr int kMost = 4;   // entities, and areas

    void Reset(Game& g, const std::shared_ptr<Sequence>& sequence);   // nobody, no area, this sequence
    void Release();                                                   // lets go of them all; what they were told goes on

    // Someone who is to end at `pos`, by way of the point a unit further on, facing `lookAt` or a heading in degrees. One
    // who is `still` is put there without the last steps if it comes to the fade, and his way is not looked at. The
    // index, -1 when there are four.
    int AddEntity(const SimpleMover& who, const int32_t pos[3], const int32_t lookAt[3], bool still = false);
    int AddEntity(const SimpleMover& who, const int32_t pos[3], int heading, bool still = false);
    int AddEntity(const Vehicle& who, const int32_t pos[3], const int32_t lookAt[3], bool still = false);
    void SetDoor(int entity, const int32_t pos[3], int heading, bool leave);   // leave: out of it and on; else in by it, and done
    void AddArea(const int32_t centre[3], const int32_t half[3]);              // a rectangle

    // first: before the sequence (else after it: its last camera is then the game's). delay: frames at the first camera
    // before they set off, below 1 none. running: they run. fly: the camera goes to the first key meanwhile, and the
    // callback waits for it. props: the original's areas take in the props too; not ported, see Area::IsAreaOccupied.
    void Start(const CallBack& done, int timeout, bool first, int delay, bool props, bool running, bool fly);

    void Stop();   // a mission that ends in the middle of it: Release, and nothing more comes of it
    void tick();   // its watches and its door, once a frame
    bool failed() const { return failed_; }

private:
    friend struct CutsceneBookendTestAccess;
    using State = void (CutsceneBookend::*)();
    enum EntityState { kNone = 0, kAtDoor = 1, kWalking = 2, kThere = 3 };
    struct Who : SimpleMover {
        void empty() { drop(); }   // (an empty handle assigned leaves the old one: Entity::operator=)
        Who& operator=(const SimpleMover& other) { SimpleMover::operator=(other); return *this; }
    };
    struct Mover {             // +0xE8, 0x60 each
        int state = kNone;     // +0
        Who who;               // +8: the player or a ped
        Ped ped;
        Vehicle car;
        int32_t target[3] = {0, 0, 0}, end[3] = {0, 0, 0};   // +0x18, +0x24
        int heading = 0;       // +0x3C
        bool still = false;    // +0x40
        int32_t door[3] = {0, 0, 0};   // +0x44
        int doorHeading = -1;  // +0x50
        bool leave = false;    // +0x54
        int speed = 0x1E;      // +0x58, miles an hour

        bool person() const { return who.IsValid(); }
        bool position(int32_t out[3]) const;
    };

    void setState(State s) { process_.stop(); (this->*s)(); }   // cScriptProcessBase::SetState
    void waitThen(int frames, State s) { process_.wait(frames, [this, s] { (this->*s)(); }); }
    int add(const SimpleMover& who, const Vehicle& car, const int32_t pos[3], int heading, bool still);
    void begin();
    void startWalking(int i);
    void prepareToSetOff(int i);
    void atTheDoor();
    bool checkArea(bool clear);
    void firstCameraWhenLoaded();
    void startCameraInPosition();
    void cameraInPosition() { cameraInPosition_ = true; }
    void checkEntities();
    void timeRunOut();
    void failCheck();
    void fadedDown();
    void setEntityPositions();
    void breathBeforeFinish();
    void finish();   // Continue

    // the orders, for the player as for a ped
    void goTo(Mover& m, const int32_t to[3]);
    void setWalk(Mover& m, bool running);
    void clearOrders(Mover& m);
    void setHeading(Mover& m, int degrees);
    void put(Mover& m, const int32_t at[3], bool warp);

    Game* game_ = nullptr;
    ScriptProcess process_;
    Mover movers_[kMost];
    int count_ = 0;                  // +0x268
    Area areas_[kMost];              // +0x270
    int areaCount_ = 0;              // +0x2B0
    CallBack done_;                  // +0x2B8
    int timeout_ = 0;                // +0x2C8
    std::weak_ptr<Sequence> sequence_;   // +0x2D0, +0x2D8
    bool first_ = false;             // +0x2E0
    bool cameraInPosition_ = false;  // +0x2F4
    bool failed_ = false;            // +0x2F5
    bool running_ = false;           // +0x2F6
    bool fly_ = false;               // +0x2FD
    DoorHandler door_;               // +0x300
    int atDoor_ = 0;                 // +0x438
    Vehicle vehicle_;                // +0x440: the player's
    bool timeRanOut_ = false;        // +0x450
    int camera_ = 0;                 // +0x458: 1 on its way, 2 on its way and the others are there
};

}  // namespace script
