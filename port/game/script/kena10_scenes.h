// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// KEN_A10's helper scripts (namespace kena10): its three cutscenes, the four cars it sends down the road to Ling's
// (cMissionIncidentalEvent) and the help on the blue radar (cMissionFlashingBlueHelpText). The mission keeps them as
// members and calls each one's tick from its onFrame.
//
// Not ported: cScriptSequenceBase::PlaySequence's title (0x538, 0x539, 0x53A: the port's sequence screen has no title).
#pragma once
#include "doors.h"
#include "script/cutscenebookend.h"
#include "script/kena10_route.h"
#include "script/world.h"
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace kena10 {

// cScriptSequence: a scene's process, and its sequence's callbacks (cSeqEventHandler: Stop leaves them alone)
class Scene : public script::Process {
protected:
    using Keys = std::vector<std::pair<int, std::function<void()>>>;
    // LoadSequence, SetCallBack for each key and for its end and skip; then PlaySequence. A sequence whose file is not there
    // runs its keys a frame apart, then its end
    void load(const char* name, Keys keys, std::function<void()> end);
    void playLoaded(bool restoreComic = false);
    void play(const char* name, Keys keys, std::function<void()> end) { load(name, std::move(keys), std::move(end)); playLoaded(); }
    script::CutsceneBookend& bookend() const;   // gpCutsceneBookend, emptied, for the sequence that is loaded
    // cGlobalFader::Init with two of this scene's callbacks, the second screen as told
    void fade(std::function<void()> setup, std::function<void()> finished, bool secondFadeIn);
    void abandon();   // nothing of it is called any more; the bookend and the sequence it plays stop
    script::ScriptPlayer player() const { return {*g_}; }
    void turnPlayerTo(const int32_t at[3]) const;   // Entity::TurnTo
    std::shared_ptr<Sequence> sequence_;   // loaded, not played yet
private:
    void playMissing(size_t key);
    ScriptProcess events_;
    Keys keys_;
    std::function<void()> end_;
    bool playing_ = false;
};

class Intro : public Scene {   // cIntro
public:
    std::function<void()> createCar, done;   // +0x330, +0x340
    void begin(Game& g);
    void tick(Game& g) { g_ = &g; poll(); door_.tick(g); }
    void cancel(Game& g) { g_ = &g; abandon(); door_.stopCallbacks(); }
private:
    void playSequenceNow();
    void end();
    DoorHandler door_;   // +0x350
};

class Midtro : public Scene {   // cMidtro
public:
    void start(Game& g, const script::Vehicle& car, const script::VehicleType& copType, const script::VehicleType& playerType,
               std::function<void()> done);
    void tick(Game& g);
    void cancel(Game& g);
private:
    // a chase car, who drives it, and its way
    struct Runner { script::Vehicle car; script::Ped driver; Route route; };
    void beginCutscene();
    void shot0StartSetup();
    void preSceneSetup();
    void lingFacePlayerWhenInPosition();
    void shot0StartFinished();
    void lingEnterVehicle();
    void copsArrive();
    void createCopCar0();
    void stopPoliceCar0();
    void policeCarHasStopped();
    void policePedExit(int which);
    void policePedOut(int which);
    void policePedCrouch(int which);
    void faceThePlayer(int which);
    void shot2StartSetup();
    void shot2StartFinished();
    void setWantedStars(int level);
    void handbrakeTurn(Runner& r, int frames);
    void startOffTakeDownBit();
    void frameEventCounter();
    void takenDownCar(int which);
    void shot3StartSetup();
    void forceCopsToEndPositions();
    void shot3End();
    void sceneOutSetup();
    void releaseCop(int which);
    void make(Runner& r, const script::VehicleType& type, int driverType, int32_t x, int32_t y, int heading, int speed);
    void dismiss(Runner& r);
    script::VehicleType copType_, playerType_;   // +0xF80, +0xF88
    std::function<void()> done_;                 // +0xF70
    script::Vehicle car_;                        // +0x1BA0
    script::Ped ling_;                           // +0xFC8
    script::Vehicle copCar_;                     // +0xF98
    script::Ped cops_[2];                        // +0xFA8, +0xFB8
    Route copWalk_;                              // +0xFE8
    script::Area area_, roads_;                  // +0xFD8, +0x1590
    Runner chase_[3];                            // +0x960: the player's car and two police cars
    Runner takeDown_[3];                         // +0x15A0: the same again, where the police cars are taken down
    int counter_ = 0;                            // +0x1588
};

class Outro : public Scene {   // cOutro
public:
    script::Vehicle car;                 // +0x550
    std::function<void()> done;          // +0x538
    bool fadeNeeded = false;             // +0x581
    bool isFadeNeeded(Game& g) const;
    void begin(Game& g);
    void tick(Game& g) { g_ = &g; poll(); }
    void cancel(Game& g);
private:
    void setup();
    void setupFinished();
    void sendPlayer(int32_t x, int32_t y, std::function<void()> then);
    void gotoWaypoint1();
    void gotoWaypoint2();
    void faceCar();
    void carDrive();
    void atSafehouseFinished();
    void playPaynSpray();
    void setupPaynSpray();
    void finished();
    void endFinished();
    void setBehindPlayer() const;
    bool facesSouth() const { return car.GetHeading() >= 0x79 && car.GetHeading() <= 0xEF; }
    void giveBack();
    script::Ped driver_;                 // +0x560
    script::Area area_;                  // +0x570
    bool driven_ = false;                // +0x580
};

class IncidentalEvent : public script::Process {   // cMissionIncidentalEvent
public:
    void init(Game& g, const script::VehicleType& a, const script::VehicleType& b, const script::VehicleType& c,
              const script::VehicleType& d);
    void stopEvent();
    void tick() { poll(); }
    const script::Vehicle& car(int i) const { return cars_[i]; }   // (tests)
    int point() const { return point_; }
private:
    void startEvent();
    void followRoute();
    void updateRoute();
    void stopDriving();
    void startWandering();
    script::VehicleType types_[4];       // +0xE8
    script::Vehicle cars_[4];            // +0x108
    script::Ped drivers_[4];             // +0x148
    script::Area start_, next_;          // +0x198, +0x1A8
    int point_ = 0;                      // +0x1B8
};

class FlashingBlueHelp : public script::Process {   // cMissionFlashingBlueHelpText
public:
    bool shown = false;                  // +0xE8
    std::function<bool()> show;          // the help 0x536 of the mission's text, 0xF0 frames; false: not now
    void start(Game& g) { g_ = &g; setState([this] { display(); }); }
    void end() { stop(); }
private:
    void display();
};

}   // namespace kena10
