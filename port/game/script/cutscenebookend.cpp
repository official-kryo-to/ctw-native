// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "script/cutscenebookend.h"
#include "fixedmath.h"
#include "game.h"
#include "script/world.h"
#include "sequence.h"
#include <algorithm>
#include <cmath>

namespace script {

namespace {
int32_t sub(int32_t a, int32_t b) { return (int32_t)((uint32_t)a - (uint32_t)b); }
int32_t add32(int32_t a, int32_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }
int32_t times(int32_t a, int32_t b) { return (int32_t)((uint32_t)a * (uint32_t)b); }

int32_t apart(const int32_t a[3], const int32_t b[3]) {   // the root of the squared distance, truncated
    int64_t d2 = 0;
    for (int k = 0; k < 3; ++k) { const int64_t d = sub(a[k], b[k]); d2 += d * d; }
    return (int32_t)(uint32_t)std::min(std::sqrt((double)(uint64_t)d2), 4294967295.0);
}

int angleFromTo(const int32_t from[3], const int32_t to[3]) {   // Math::Get2DAngleFromTo, degrees
    const int a = std::clamp((int)(atan2f((float)sub(from[0], to[0]), (float)sub(to[1], from[1])) * 10430.f), -0x8000, 0x7FFF);
    const int32_t v = (int32_t)(int16_t)-a * 0x2D03;
    return (v >> 21) + (int)((uint32_t)v >> 31);
}

int metresPerSecond(int mph) {   // MPHToMPS
    const int64_t a = ((int64_t)times(mph, 0x1000) * 0x19BE00000ll) >> 32;
    return (int32_t)((uint64_t)((int64_t)(int32_t)a * 0x471) >> 12) >> 12;
}

bool boatOrHelicopter(const Vehicle& v) { return v.GetType() == 2 || v.GetType() == 3; }   // eVehicleType 2 and 3
}

bool CutsceneBookend::Mover::position(int32_t out[3]) const {
    if (who.IsValid()) return who.GetPosition(out);
    std::fill(out, out + 3, 0);
    if (!car.IsValid()) return false;
    car.GetPosition(out);
    return true;
}

// ---- the orders ----

void CutsceneBookend::goTo(Mover& m, const int32_t to[3]) {   // Ped::SetGoTo(to, 0)
    if (!m.who.IsPlayer()) { m.ped.SetGoTo(to, 0); return; }
    game_->scriptWalk.on = true;
    std::copy(to, to + 3, game_->scriptWalk.target);
}

void CutsceneBookend::setWalk(Mover& m, bool running) {   // Ped::SetRunning(running), Ped::SetWalking(!running)
    if (m.who.IsPlayer()) { game_->scriptWalk.walking = !running; return; }
    m.ped.SetRunning(running);
    m.ped.SetWalking(!running);
}

void CutsceneBookend::clearOrders(Mover& m) {   // Ped::ClearAllOrders
    if (m.who.IsPlayer()) game_->scriptWalk.on = false;
    else m.ped.ClearAllOrders();
}

void CutsceneBookend::setHeading(Mover& m, int degrees) {   // SimpleMover::SetHeading
    if (m.car.IsValid()) m.car.SetHeading(degrees);
    else if (!m.who.IsPlayer()) m.ped.SetHeading(degrees);
    else if (game_->playerCar < 0) game_->player.setHeading((int16_t)times(degrees, 0xB6));
}

// Entity::SetPosition, or with warp Ped::WarpToPosition (out of any vehicle first)
void CutsceneBookend::put(Mover& m, const int32_t at[3], bool warp) {
    if (m.car.IsValid()) { m.car.SetPosition(at, false, false); return; }
    if (!m.who.IsPlayer()) {
        if (warp) m.ped.WarpToPosition(at, true, false);
        else m.ped.SetPosition(at, false);
        return;
    }
    if (warp) game_->pullPlayerOutOfCar();
    if (game_->playerCar >= 0) return;
    std::copy(at, at + 3, game_->player.pos);
    std::fill(game_->player.vel, game_->player.vel + 3, 0);
}

// ---- what the mission says ----

void CutsceneBookend::Reset(Game& g, const std::shared_ptr<Sequence>& sequence) {
    game_ = &g;
    Release();
    sequence_ = sequence;
}

void CutsceneBookend::Release() {
    for (int i = 0; i < count_; ++i) {   // Entity::Release
        movers_[i].who = SimpleMover();
        movers_[i].ped.Release();
        movers_[i].car.Release();
    }
    count_ = 0;
    for (Area& a : areas_) a.Delete();
    areaCount_ = 0;
}

void CutsceneBookend::Stop() {
    if (!game_) return;
    process_.stop();
    door_.release(*game_);
    for (int i = 0; i < count_; ++i) if (movers_[i].who.IsPlayer()) clearOrders(movers_[i]);
    Release();
    vehicle_.Release();
    done_ = CallBack{};
}

int CutsceneBookend::add(const SimpleMover& who, const Vehicle& car, const int32_t pos[3], int heading, bool still) {
    if (count_ >= kMost || !game_) return -1;
    Mover& m = movers_[count_];
    m = Mover();
    if (who.IsPed()) m.ped = Ped::Of(*game_, who.uid());
    m.who = who;
    m.car = car;
    int32_t at[3], way[3];
    m.position(at);
    for (int k = 0; k < 3; ++k) way[k] = sub(pos[k], at[k]);
    Normalise3(way);
    for (int k = 0; k < 3; ++k) { m.target[k] = add32(way[k], pos[k]); m.end[k] = pos[k]; }
    m.heading = heading;
    m.still = still;
    return count_++;
}

// cCutsceneBookend::AddEntity
int CutsceneBookend::AddEntity(const SimpleMover& who, const int32_t pos[3], const int32_t lookAt[3], bool still) {
    return add(who, Vehicle(), pos, angleFromTo(pos, lookAt), still);
}
int CutsceneBookend::AddEntity(const Vehicle& who, const int32_t pos[3], const int32_t lookAt[3], bool still) {
    return add(SimpleMover(), who, pos, angleFromTo(pos, lookAt), still);
}
int CutsceneBookend::AddEntity(const SimpleMover& who, const int32_t pos[3], int heading, bool still) {
    return add(who, Vehicle(), pos, heading, still);
}

void CutsceneBookend::SetDoor(int entity, const int32_t pos[3], int heading, bool leave) {
    if (entity < 0 || entity >= count_) return;
    std::copy(pos, pos + 3, movers_[entity].door);
    movers_[entity].doorHeading = heading;
    movers_[entity].leave = leave;
}

void CutsceneBookend::AddArea(const int32_t centre[3], const int32_t half[3]) {
    if (areaCount_ < kMost && game_) areas_[areaCount_++].SetToRectangularArea(*game_, centre, half);
}

// ---- the scene ----

// cCutsceneBookend::Start
// Not ported: ScriptPlayer::SetAllowPlayerCam and ScriptPlayer::AllowOrdersToChangeCamera, off here and on again at the end
// (cPlayer +0x1195 and +0x1192: the port's cameras have no such switch, see camera-follow-port.md).
// Not ported: cScriptSequenceBase::SetWaitTimeAfterSequence (cSequence +0x38: the port's sequence stops without a wait).
void CutsceneBookend::Start(const CallBack& done, int timeout, bool first, int delay, bool, bool running, bool fly) {
    if (!game_) return;
    done_ = done;
    timeout_ = timeout;
    first_ = first;
    failed_ = false;
    fly_ = fly;
    running_ = running;
    timeRanOut_ = false;
    camera_ = 0;
    vehicle_.Release();
    if (game_->playerCar >= 0) vehicle_ = Vehicle(*game_, game_->cars[game_->playerCar]);
    const std::shared_ptr<Sequence> seq = sequence_.lock();
    if (!first && seq) seq->restoreComic = true;   // cScriptSequenceBase::SetRestorePDA(.., 0x3A)
    if (delay >= 1) {
        if (seq) game_->setFirstCamera(*seq, 0);
        process_.wait(delay, [this] { setState(&CutsceneBookend::begin); });   // cCutsceneBookend::CallBegin
    } else setState(&CutsceneBookend::begin);
}

// cCutsceneBookend::Begin
void CutsceneBookend::begin() {
    for (int i = 0; i < count_; ++i) if (movers_[i].doorHeading == -1) startWalking(i);
    if (!checkArea(false)) { setState(&CutsceneBookend::failCheck); return; }
    for (int i = 0; i < count_; ++i) if (movers_[i].doorHeading != -1) prepareToSetOff(i);
    if ((uint32_t)GetCamera(*game_).GetScreenBrightNess() <= 0xF) GetCamera(*game_).FadeIn(0xF, false, true);
    if (first_) {
        if (fly_) {
            camera_ = 1;
            firstCameraWhenLoaded();
        }
        waitThen(timeout_, &CutsceneBookend::timeRunOut);
    } else {
        cameraInPosition_ = false;
        const std::shared_ptr<Sequence> seq = sequence_.lock();
        if (seq) seq->addInGameCamTransition();
        waitThen(timeout_, &CutsceneBookend::timeRunOut);
        waitThen(seq ? seq->framesRemaining() : 0, &CutsceneBookend::cameraInPosition);
    }
    waitThen(1, &CutsceneBookend::checkEntities);
}

// cCutsceneBookend::StartEntityWalking. In the water he is lost (cCutsceneBookend::SomebodyHasJumpedIntoWater: FailCheck);
// Entity::WhenInWater comes with the step into it, so one who swims already is left to swim.
void CutsceneBookend::startWalking(int i) {
    Mover& m = movers_[i];
    m.state = kWalking;
    if (!m.person()) {
        m.car.SetGoTo(m.target, true, false, 0x20000021, 0x28000, 0x1000);
        m.car.SetSpeed(metresPerSecond(m.speed));
        return;
    }
    goTo(m, m.target);
    setWalk(m, running_);
    const auto wet = [this, i] {
        const Mover& w = movers_[i];
        return w.who.IsPlayer() ? game_->player.inWater : w.ped.IsInWater();
    };
    process_.when([wet, was = wet()]() mutable { const bool now = wet(), in = now && !was; was = now; return in; },
                  [this] { setState(&CutsceneBookend::failCheck); });
}

// cCutsceneBookend::PrepareToSetOff
void CutsceneBookend::prepareToSetOff(int i) {
    Mover& m = movers_[i];
    atDoor_ = i;
    m.state = kAtDoor;
    const DoorHandler::Action action = m.leave ? DoorHandler::kLeave : DoorHandler::kEnter;
    std::function<void()> done = process_.callback([this] { atTheDoor(); });
    door_.release(*game_);
    if (m.who.IsPlayer()) door_.start(*game_, m.door, m.doorHeading, action, std::move(done), m.leave);
    else door_.start(*game_, m.ped, m.door, m.doorHeading, action, std::move(done), m.leave);
}

// cCutsceneBookend::LetsGoSeeWhoIsAtTheDoorThen
void CutsceneBookend::atTheDoor() {
    Mover& m = movers_[atDoor_];
    if (!m.leave) { m.state = kThere; return; }
    if (m.person()) clearOrders(m);
    startWalking(atDoor_);
}

// From cCutsceneBookend::CheckArea: whether the areas, the ways and the places are free of cars, or, with clear, they are
// cleared. A way is looked at every four units, but not within seven of where the mission starts.
// Not ported: cCutsceneBookend::MoveLastPlayersVehicle after each clearing (WorldImpl::MoveLastPlayerVehicleIfInArea and
// cPlayerCarPreserver::ReSpotVehicle, see the header).
bool CutsceneBookend::checkArea(bool clear) {
    const bool drives = vehicle_.IsValid() && !boatOrHelicopter(vehicle_);
    for (int i = 0; i < areaCount_; ++i) {
        if (clear) { areas_[i].ClearEntities(true, false); continue; }
        if (areas_[i].IsAreaOccupied()) return false;
        if (drives && areas_[i].Contains(*game_, EntityRef::vehicle(vehicle_.uid()), 0x1000)) return false;
    }
    int32_t trigger[3];
    game_->actStructure.missionTrigger(game_->mission ? game_->mission->id() : 0, trigger);
    for (int i = 0; i < count_; ++i) {
        const Mover& m = movers_[i];
        if (m.still) continue;
        int32_t at[3], way[3];
        m.position(at);
        const int units = apart(m.target, at) >> 12;
        for (int k = 0; k < 3; ++k) way[k] = sub(m.target[k], at[k]);
        Normalise3(way);   // (nothing for one who is there)
        Area area;
        for (int along = 0; along < units;) {
            int32_t p[3];
            for (int k = 0; k < 3; ++k) p[k] = add32(at[k], times(way[k], along));
            if (apart(p, trigger) < 0x7000) { ++along; continue; }
            area.SetToSphere(*game_, p, 0x3000);
            if (clear) area.ClearEntities(true, false);
            else if (area.IsAreaOccupied()) return false;
            along += 4;
        }
        area.SetToSphere(*game_, m.target, clear ? 0x8000 : 0x3000);
        if (clear) area.ClearEntities(true, false);
        else if (area.IsAreaOccupied()) return false;
    }
    return true;
}

// cCutsceneBookend::SetFirstCameraWhenLoaded
void CutsceneBookend::firstCameraWhenLoaded() {
    const std::shared_ptr<Sequence> seq = sequence_.lock();
    if (seq && seq->hasCameras()) {   // cScriptSequenceBase::HasValidCameraData
        game_->setFirstCamera(*seq, 0x2D);
        waitThen(0x2D, &CutsceneBookend::startCameraInPosition);
    } else waitThen(1, &CutsceneBookend::firstCameraWhenLoaded);
}

// cCutsceneBookend::StartCameraInPosition
void CutsceneBookend::startCameraInPosition() {
    if (camera_ == 2) setState(&CutsceneBookend::finish);
    camera_ = 0;
}

// cCutsceneBookend::CheckEntities
void CutsceneBookend::checkEntities() {
    bool there = true;
    for (int i = 0; i < count_; ++i) {
        Mover& m = movers_[i];
        if (m.state == kWalking) {
            int32_t at[3];
            m.position(at);
            const int32_t left = apart(at, m.target);
            if (left <= 0x1000) {
                if (m.person()) {
                    clearOrders(m);
                    setHeading(m, m.heading);
                } else m.car.SetStop(false);
                m.state = kThere;
            } else if ((uint32_t)left <= 0x4000 && m.person()) setWalk(m, false);   // the last steps at a walk
        }
        there = there && m.state == kThere;
    }
    if (!there || !(first_ || cameraInPosition_)) waitThen(1, &CutsceneBookend::checkEntities);
    else if (camera_ == 1) camera_ = 2;   // (startCameraInPosition goes on)
    else setState(&CutsceneBookend::finish);
}

// cCutsceneBookend::TimeRunOut
void CutsceneBookend::timeRunOut() {
    for (int i = 0; i < count_; ++i) {
        if (movers_[i].state == kThere) continue;
        timeRanOut_ = true;
        setState(&CutsceneBookend::failCheck);
    }
}

// cCutsceneBookend::FailCheck: down with the screen, everyone to his place, two seconds, up again
void CutsceneBookend::failCheck() {
    const std::shared_ptr<Sequence> seq = sequence_.lock();
    if (!first_ && !timeRanOut_ && seq) seq->snapToEndCamera(0x14);
    failed_ = true;
    // cCutsceneBookend::WaitBeforeDoneFade
    game_->globalFader.init(*game_, process_.callback([this] { fadedDown(); }),
                            process_.callback([this] { setState(&CutsceneBookend::breathBeforeFinish); }), true, false, 0xF);
}

// cCutsceneBookend::FadedDown
void CutsceneBookend::fadedDown() {
    const std::shared_ptr<Sequence> seq = sequence_.lock();
    if (first_ && seq) game_->setFirstCamera(*seq, 0);
    setEntityPositions();
    checkArea(true);
}

// cCutsceneBookend::SetEntityPositions: one who is not `still` comes the last six units on foot
void CutsceneBookend::setEntityPositions() {
    for (int i = 0; i < count_; ++i) {
        Mover& m = movers_[i];
        setHeading(m, m.heading);
        if (m.state == kThere) { put(m, m.end, false); continue; }
        put(m, m.end, m.person());
        setHeading(m, m.heading);
        if (!m.person() || m.still) continue;
        int32_t ahead[3], from[3];
        m.who.GetForward(ahead);
        for (int k = 0; k < 3; ++k) from[k] = add32(m.end[k], times(ahead[k], -6));
        put(m, from, true);
        goTo(m, m.end);
        setWalk(m, false);
    }
}

// cCutsceneBookend::BreathBeforeFinish, then cCutsceneBookend::DoneFade
void CutsceneBookend::breathBeforeFinish() {
    process_.wait(0x3C, [this] { setState(&CutsceneBookend::finish); });
}

// cCutsceneBookend::Continue
// Not ported: the minigames that PDAImpl::CloseMiniGamesAndLoadHud closes; the sequence's page does go for the HUD.
void CutsceneBookend::finish() {
    if (!first_) game_->unloadSequence();
    vehicle_.Release();
    const CallBack done = done_;   // (it may start the next one)
    if (done.valid()) done.fn();
}

void CutsceneBookend::tick() {
    if (!game_) return;
    process_.tick();
    door_.tick(*game_);
}

}  // namespace script
