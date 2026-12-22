// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// KEN_A10's intro and outro, its incidental event and the blue radar's help (kena10_scenes.h).
//
// Not ported: ScriptPlayer::SetIgnoredBy, WorldImpl::SetEmergencyServicesActive, Entity::SetTimeSlicing and
// CameraImpl::SetCutsceneRunning (the port has none of the states they set).
#include "script/kena10_scenes.h"
#include "game.h"
#include "sound.h"
#include <algorithm>
#include <cmath>

namespace kena10 {

// ---- Scene

void Scene::load(const char* name, Keys keys, std::function<void()> end) {
    events_.stop();
    keys_ = std::move(keys);
    end_ = std::move(end);
    sequence_ = g_->loadSequence(name);
    if (!sequence_) return;
    for (const auto& key : keys_) sequence_->setCallback(key.first, events_.callback(key.second));
    const auto over = events_.callback([this] { playing_ = false; const auto fn = end_; fn(); });
    sequence_->setCallback(Sequence::kEnded, over);
    sequence_->setCallback(Sequence::kSkipped, over);
}

void Scene::playLoaded(bool restoreComic) {
    playing_ = true;
    if (!sequence_) { playMissing(0); return; }
    g_->playSequence(std::move(sequence_))->restoreComic = restoreComic;
    sequence_.reset();
}

script::CutsceneBookend& Scene::bookend() const {
    g_->cutsceneBookend.Reset(*g_, sequence_);
    return g_->cutsceneBookend;
}

void Scene::playMissing(size_t key) {
    events_.wait(1, [this, key] {
        if (key == keys_.size()) { playing_ = false; const auto fn = end_; fn(); return; }
        const auto fn = keys_[key].second;
        playMissing(key + 1);
        fn();
    });
}

void Scene::fade(std::function<void()> setup, std::function<void()> finished, bool secondFadeIn) {
    g_->globalFader.init(*g_, process().callback(std::move(setup)), process().callback(std::move(finished)), secondFadeIn,
                         true, 0xF);
}

void Scene::abandon() {
    stop();
    events_.stop();
    g_->cutsceneBookend.Stop();
    if (playing_) g_->stopSequence();
    playing_ = false;
    sequence_.reset();
}

void Scene::turnPlayerTo(const int32_t at[3]) const {
    const float away = (float)(g_->player.pos[0] - at[0]), ahead = (float)(at[1] - g_->player.pos[1]);
    g_->player.setHeading((int16_t)-std::clamp((int)(atan2f(away, ahead) * 10430.f), -0x8000, 0x7FFF));
}

// ---- cIntro: out of Kenny's restaurant, while the car is brought

void Intro::begin(Game& g) {   // cIntro::Begin
    g_ = &g;
    setState([this] {
        script::StartCutscene(*g_, true);
        load("CSS_KEN_A10_Intro.seq", {{0, [this] {   // cIntro::WalkOut
            const int32_t door[3] = {0x145A14, -0x3B999, 0};
            door_.start(*g_, door, 0, DoorHandler::kLeave, nullptr, true);
        }}, {1, [this] { if (createCar) createCar(); }}}, [this] { setState([this] { end(); }); });
        g_->radio.playPauseStream(0x1D, false);   // SetSceneMusicAndStart
        if (!g_->player.dead) {
            g_->scriptWalk.on = false;            // Ped::ClearAllOrders
            const int32_t at[3] = {0x145FAE, -0x3D7D7, 0};
            player().WarpToPosition(at);
        }
        // nobody walks: the street is to be clear of cars, or is cleared behind a fade
        const int32_t centre[3] = {1437716, -185139, 0}, half[3] = {113152, 8806, 0};
        bookend().AddArea(centre, half);
        g_->cutsceneBookend.Start(process().call([this] { playSequenceNow(); }), 0x12C, true, -1, false, false, false);
    });
}

void Intro::playSequenceNow() {   // cIntro::PlaySequenceNow
    playLoaded();
    if (!g_->cutsceneBookend.failed()) script::GetCamera(*g_).FadeIn(0xF, false, true);   // (else it has faded in)
}

void Intro::end() {   // cIntro::End
    stop();
    g_->cutsceneBookend.Release();   // (its area is all it has)
    g_->radio.stopPauseStream();   // (the scene's music goes with its sequence)
    script::EndCutscene(*g_, 0, false);
    if (done) done();
}

// ---- cOutro: at the apartment, then at the Pay'n'Spray

bool Outro::isFadeNeeded(Game& g) const {   // cOutro::IsFadeNeeded
    const uint32_t uid = script::ScriptPlayer{g}.GetVehicle();
    if (!uid) return true;
    const int heading = script::SimpleMover::OfVehicle(g, uid).GetHeading();
    if ((heading > 0x3C && heading < 0x78) || (heading > 0xF0 && heading < 0x12C)) return true;
    return car.IsValid() && uid != car.uid();   // in another car than the mission's
}

void Outro::begin(Game& g) {   // cOutro::Begin
    g_ = &g;
    driven_ = false;
    setState([this] {
        if (fadeNeeded) {
            player().MakeSafeForCutscene(true);
            g_->cutscene = g_->scriptCutscene = true;   // ScriptPlayer::EnableControls(false, true)
            fade([this] { setup(); }, [this] { setupFinished(); }, false);
        } else {
            script::StartCutscene(*g_, true);
            setup();
            setupFinished();
        }
    });
}

void Outro::setup() {   // cOutro::OutroSetup
    if (fadeNeeded) {
        script::StartCutscene(*g_, true);
        const int32_t at[3] = {0x13B6B8, 0x1907A, 0};
        car.SetPosition(at);
        car.SetHeading(0);
        if (car.IsValid() && player().GetVehicle() != car.uid()) player().WarpIntoVehicle(car.uid(), 0);
        const int32_t centre[3] = {0x13F4F5, 0x267C2, 0}, half[3] = {0x8DEB, 0x57D5B, 0};
        area_.SetToRectangularArea(*g_, centre, half);
        area_.ClearEntities(true, true);
        area_.SetRoadNodesOff(true);
        area_.SetPedNodesOff(true);
    }
    car.SetSpeed(0x14);
    script::World(*g_).SetCarDensity(0);
    script::World(*g_).SetPedDensity(0);
}

void Outro::setupFinished() {   // cOutro::OutroSetupFinished
    play("CSS_KEN_A10_Outro.seq", {{0, [this] { carDrive(); }}}, [this] { atSafehouseFinished(); });
    if (g_->player.dead) return;
    if (car.IsValid() && facesSouth()) {
        if (g_->playerCar >= 0 && g_->task.op == Game::CarTask::None) g_->startExit();   // Ped::SetExitVehicle
        bool in = g_->playerCar >= 0;
        listen([this, in]() mutable { const bool was = in; in = g_->playerCar >= 0; return was && !in; }, [this] { faceCar(); });
        return;
    }
    sendPlayer(-0x3000, 0x5000, [this] { gotoWaypoint1(); });
}

// Ped::SetGoTo on the player, to a point from the car, and Entity::WhenEntersVicinityOf it
// Not ported: the goto's flags 0xC00000 (Game::scriptWalk has none)
void Outro::sendPlayer(int32_t x, int32_t y, std::function<void()> then) {
    const int32_t offset[3] = {x, y, 0};
    int32_t at[3];
    if (!script::SimpleMover::OfVehicle(*g_, car.uid()).GetOffsetInWorldCoords(offset, at)) return;
    if (g_->playerCar >= 0 && g_->task.op == Game::CarTask::None) g_->startExit();   // (the goto on foot: out of the car first)
    g_->scriptWalk.on = true;
    std::copy(at, at + 3, g_->scriptWalk.target);
    g_->scriptWalk.walking = false;
    script::WhenEntersVicinityOf(*g_, script::EntityRef::player(), at, 0x1000, process().call(std::move(then)));
}

// Not ported: Gui::cPda::RunningApp's +0x190 in cOutro::GotoWaypoint1 and cOutro::FaceCar (set on the sequence's screen,
// app 0x3A, when it is the one running: the port's comic screen has no such switch)
void Outro::gotoWaypoint1() {
    stop();
    if (!g_->player.dead) sendPlayer(0x3000, 0x5000, [this] { gotoWaypoint2(); });
}

void Outro::gotoWaypoint2() {   // cOutro::GotoWaypoint2
    stop();
    if (!g_->player.dead) sendPlayer(0x3000, 0, [this] { faceCar(); });
}

void Outro::faceCar() {
    stop();
    if (!car.IsValid()) return;
    if (!g_->player.dead) {
        g_->scriptWalk.on = false;   // Ped::ClearAllOrders
        int32_t at[3];
        car.GetPosition(at);
        turnPlayerTo(at);
    }
    if (car.IsAlive()) driver_ = script::Ped::Of(*g_, script::CreatePedInVehicle(*g_, 0xC, car, 0));
}

void Outro::carDrive() {   // cOutro::CarDrive
    if (driven_) return;
    driven_ = true;
    if (!car.IsValid() || !car.IsAlive()) return;
    const int32_t south[3] = {0x13370A, -0xE947, 0}, north[3] = {0x137B33, 0x40B33, 0};
    car.SetGoTo(facesSouth() ? south : north, true, false, 0x21, 0x28000, 0x1000);
}

void Outro::atSafehouseFinished() {   // cOutro::AtSafehouseFinished
    stop();
    g_->scriptWalk.on = false;
    carDrive();
    setState([this] { playPaynSpray(); });
}

void Outro::playPaynSpray() {   // cOutro::PlayPaynSpray, cOutro::PlayPaynspray, cOutro::PaynSprayText
    fade([this] { setupPaynSpray(); }, [this] {
        const auto text = [] { TheSound().playResident(0x22E, 0x7F); };
        play("CSS_KEN_A10_PaynSpray.seq", {{0, text}, {1, text}, {2, text}}, [this] { finished(); });
    }, false);
}

void Outro::giveBack() {
    script::World(*g_).SetCarDensity(0x64);
    script::World(*g_).SetPedDensity(0x64);
    if (area_.IsValid()) {
        area_.SetRoadNodesOff(false);
        area_.SetPedNodesOff(false);
    }
}

// cOutro::SetupPaynSpray
// Not ported: WorldImpl::SetUtilityGaragesLocked(false, true) (the port never locks the respray shops: they are open)
void Outro::setupPaynSpray() {
    giveBack();
    if (driver_.IsValid()) driver_.Delete();
    if (car.IsValid()) {
        if (player().GetVehicle() == car.uid()) g_->pullPlayerOutOfCar();   // (no car goes with the player in it)
        car.Delete(false);
    }
    g_->scriptWalk.on = false;
    const int32_t shop[3] = {0x43AC00, -0xAD333, 0};
    player().WarpToPosition(shop);
}

void Outro::finished() {   // cOutro::Finished
    stop();
    fade([this] {   // cOutro::OutroEndSetup
        script::HUD(*g_).DeleteQueue();
        const int32_t home[3] = {0x1402E1, 0x19199, 0};
        player().WarpToPosition(home);
        g_->player.setHeading((int16_t)(-90 * 0xB6));
    }, [this] { endFinished(); }, true);
}

void Outro::setBehindPlayer() const {   // CameraImpl::SetBehindPlayer(0)
    g_->seqCamera.active = false;
    g_->camera.reset(g_->player.pos, g_->player.heading());
}

void Outro::endFinished() {   // cOutro::OutroEndFinished
    setBehindPlayer();
    script::EndCutscene(*g_, 0, true);
    setBehindPlayer();
    wait(0x10, [this] { if (done) done(); });
}

void Outro::cancel(Game& g) {
    g_ = &g;
    abandon();
    if (area_.IsValid()) giveBack();
    area_.Delete();
    if (driver_.IsValid()) driver_.Release();
    if (car.IsValid()) car.Release();
}

// ---- cMissionIncidentalEvent: four cars in a row on the way to Ling's

namespace {
constexpr int32_t kEventAt[3] = {0xA82B8, -0x7D547, 0};
constexpr int32_t kWay[7][2] = {{688824, -513351}, {691118, -818954}, {691322, -1095475}, {688742, -1370275},
                                {691691, -1673134}, {691814, -2028503}, {685711, -2353438}};
constexpr int kBehind[4] = {0, -8, -7, -6};   // +0x188: how far behind the car in front, in units
}

void IncidentalEvent::init(Game& g, const script::VehicleType& a, const script::VehicleType& b,
                           const script::VehicleType& c, const script::VehicleType& d) {
    g_ = &g;
    types_[0] = a; types_[1] = b; types_[2] = c; types_[3] = d;
    start_.SetToCircularArea(g, kEventAt, 0x96000);
    script::WhenEnters(g, script::EntityRef::player(), start_, process().call([this] { setState([this] { startEvent(); }); }));
}

void IncidentalEvent::startEvent() {   // cMissionIncidentalEvent::StartIncidentalEvent
    point_ = 1;
    start_.SetToCircularArea(*g_, kEventAt, 0x1E000);
    start_.ClearEntities(true, true);
    for (int i = 0; i < 4; ++i) {
        script::Vehicle& car = cars_[i];
        car = script::CreateVehicle(*g_, types_[i], 1);
        car.SetHeading(0xB4);
        car.SetColour(3);
        car.SetSpeed(0xF);
        drivers_[i] = script::Ped::Of(*g_, script::CreatePedInVehicle(*g_, 0xB, car, 0));
        drivers_[i].ClearThreats();
        drivers_[i].CarriesMoney(0);
        car.SetDoorsLocked(true);
        car.SetPlayerDamageStatus(1);
    }
    static constexpr int32_t kY[4] = {-0x7D547, -0x74547, -0x6A547, -0x5F547};
    for (int i = 0; i < 4; ++i) {
        const int32_t at[3] = {kEventAt[0], kY[i], 0};
        cars_[i].SetPosition(at);
    }
    setState([this] { followRoute(); });
}

void IncidentalEvent::followRoute() {   // cMissionIncidentalEvent::FollowRoute
    for (int i = 0; i < 4; ++i) {
        const script::Vehicle& car = cars_[i];
        if (!car.IsValid() || !car.IsAlive()) continue;
        car.WhenDamaged(process().call([this] { setState([this] { startWandering(); }); }));
        if (i) {
            const int32_t offset[3] = {0, kBehind[i] * 0x1000, 0};
            car.SetGoTo(cars_[i - 1], offset, false, false, 0x21, 0x28000, 0x1000);
            continue;
        }
        const int32_t at[3] = {kWay[point_][0], kWay[point_][1], 0};
        car.SetGoTo(at, false, false, 0x21, 0x28000, 0x1000);
        next_.SetToCircularArea(*g_, at, 0x5000);
        script::WhenEnters(*g_, script::EntityRef::vehicle(car.uid()), next_, process().call([this] { updateRoute(); }));
    }
}

void IncidentalEvent::updateRoute() {   // cMissionIncidentalEvent::UpdateRoute
    if (++point_ == 7) setState([this] { stopDriving(); });
    else setState([this] { followRoute(); });
}

void IncidentalEvent::stopDriving() {   // cMissionIncidentalEvent::StopDriving
    for (const script::Vehicle& car : cars_) {
        if (!car.IsValid() || !car.IsAlive()) continue;
        car.SetStop(false);
        car.WhenDamaged(process().call([this] { setState([this] { startWandering(); }); }));
    }
}

void IncidentalEvent::startWandering() {   // cMissionIncidentalEvent::StartWandering
    for (const script::Vehicle& car : cars_) {
        if (!car.IsValid() || !car.IsAlive()) continue;
        car.SetSpeed(0x28);
        car.SetWandering(0x20006021, 0x1000);
    }
}

void IncidentalEvent::stopEvent() {   // cMissionIncidentalEvent::StopIncidentalEvent
    stop();
    for (int i = 0; i < 4; ++i) {
        if (drivers_[i].IsValid()) drivers_[i].Release();
        if (!cars_[i].IsValid()) continue;
        if (cars_[i].IsAlive()) cars_[i].SetWandering(0x21, 0x1000);
        cars_[i].Release();
    }
}

// ---- cMissionFlashingBlueHelpText

void FlashingBlueHelp::display() {   // cMissionFlashingBlueHelpText::DisplayHelpText
    if (!shown && !script::HUD(*g_).IsObjectiveBeingDisplayed() && show && show()) shown = true;
    if (shown) end();   // cMissionFlashingBlueHelpText::End
    else wait(5, [this] { setState([this] { display(); }); });
}

}   // namespace kena10
