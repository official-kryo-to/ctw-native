// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// KEN_A12: three cars, two of them to be hot-wired, have to be in the garage before six hours of the city's clock are up.
// Any order; the third brings two policemen out of a door when its hot-wiring goes wrong or he leaves it.
#include "camerafollow.h"
#include "doors.h"
#include "game.h"
#include "mission.h"
#include "script/ped.h"
#include "script/scriptclock.h"
#include "script/vehicle.h"
#include "script/world.h"
#include "sequence.h"
#include "sound.h"
#include <algorithm>
#include <cmath>

namespace {

constexpr int32_t kGarageCentre[3] = {-1148026, -974274, 0};   // of the vicinity and the marker
constexpr int32_t kGpsDest[3] = {-1023221, -1025064, 0};
constexpr int32_t kMissionGarage[3] = {-1147453, -961372, 0};
constexpr int32_t kWalkOut[3] = {-1145118, -983244, 0};
constexpr int32_t kGarageInside[3] = {-1146839, -942039, 0};
constexpr int32_t kKennysDoor[3] = {1333780, -244121, 0};
constexpr int32_t kCopDoor[3] = {1198120, -2750464, 0};
constexpr int32_t kPedAt[3] = {912179, -4235509, 0};
constexpr int32_t kParkedAt[3] = {1165639, -2757713, 0};
constexpr int32_t kCarAt[3][3] = {{900014, -1415168, 0}, {881049, -4275855, 0}, {1181368, -2726461, 0}};
constexpr int kCarHeading[3] = {350, 85, 260};
constexpr int kCarType[3] = {0x1C, 0x1D, 0x1E}, kParkedType = 0x12;
constexpr int32_t kCopStart[2][3] = {{1204838, -2750545, 0}, {1216184, -2751651, 0}};
constexpr int32_t kCopTarget[2][3] = {{1174446, -2752389, 0}, {1180999, -2744279, 0}};
constexpr int32_t kNear = 0x14000;   // to the garage

int32_t distance(const int32_t a[3], const int32_t b[3]) {
    int64_t sum = 0;
    for (int k = 0; k < 3; ++k) { const int64_t d = (int32_t)((uint32_t)a[k] - (uint32_t)b[k]); sum += d * d; }
    return (int32_t)std::sqrt((double)(uint64_t)sum);
}

// cKenA12MissionCop: he comes running out, and once he is where he runs to he is one of the city's policemen
class MissionCop {
public:
    void Init(Game& g, int i) {
        int32_t player[3];
        script::EntityRef::player().position(g, player);
        if (distance(player, kCopStart[i]) >= 0xC8000) return;
        index_ = i;
        ped_ = script::CreatePed(g, 0xA);
        ped_.SetPosition(kCopStart[i], true);
        ped_.SetHeading(0x10E);
        ped_.SetDropWeapons(false);
        ped_.SetAccuracy(0x78);
        ped_.SetFireChance(0x32);
        ped_.SetBurstTime(5);
        collide(false);
        ped_.SetPlayerDamageStatus(1);
        process_.stop();
        process_.wait(0x2D, [this, &g] { run(g); });   // WaitBeforeRun
    }
private:
    void collide(bool on) { if (auto* p = ped_.AsPed()) p->body.collisionProof = !on; }   // Entity::Set
    void run(Game& g) {
        process_.stop();
        if (!ped_.IsValid() || !ped_.IsAlive()) return;
        ped_.SetGoTo(kCopTarget[index_], 0);
        script::WhenEntersVicinityOf(g, ped_, kCopTarget[index_], 0x3000, process_.call([this] { attack(); }));
        ped_.WhenDead(process_.call([this] { cleanup(); }));
    }
    // Not ported: Ped::ApplyRandomPopulationOrder, a new order picked on the spot (the port's population gives a ped it
    // has back its orders itself, Pedestrians::dereference)
    void attack() {
        if (!ped_.IsValid() || !ped_.IsAlive()) return;
        collide(true);
        ped_.Release();
    }
    void cleanup() {
        process_.stop();
        if (ped_.IsValid()) ped_.Release();
    }
    script::Ped ped_;        // +0xE8
    int index_ = 0;          // +0xF8
    ScriptProcess process_;
};

// cCopDoor: the door they come out of, open for two seconds
class CopDoor {
public:
    void Start(Game& g) {
        TheSound().playResident(0x27F, 0x3C);
        door_ = DoorProp::create(kCopDoor, 0x10E, 0x2800, 0x4000, 0, false);
        g.doors.push_back(door_);
        door_->open(false);
        process_.wait(0x3C, [this] { releaseDoor(); });
    }
    void remove(Game& g) {   // (shut it draws nothing: it goes with the mission)
        process_.stop();
        g.doors.erase(std::remove(g.doors.begin(), g.doors.end(), door_), g.doors.end());
        door_.reset();
    }
private:
    void releaseDoor() {
        process_.stop();
        if (!door_) return;
        TheSound().playResident(0x189, 0x3C);
        door_->close(false);
    }
    std::shared_ptr<DoorProp> door_;
    ScriptProcess process_;
};

class KenA12 : public Mission {
public:
    int id() const override { return 0x3BC; }

    ~KenA12() override {
        if (!g_) return;
        copDoor_.remove(*g_);
        if (finished()) return;   // else it is taken away in the middle (the dev menu)
        stop();
        intro_.stop();
        door_.release(*g_);
        mainCleanup();
        script::EndCutscene(*g_, 0, true);
    }

    // cKEN_A12::Init. (The port has a vehicle's type loaded as soon as it is asked for: no WhenResourcesLoaded.)
    void start(Game& game) override {
        g_ = &game;
        loadText(game.dataDir, "KEN_A12");
        prevCar_ = game.playerCar;
        const int32_t centre[3] = {-1147597, -943595, 0}, half[3] = {20213, -16589, 0};
        inGarage_.SetToRectangularArea(game, centre, half);   // +0x3A0
        for (int i = 0; i < 3; ++i) types_[i].Load(game, kCarType[i]);
        parkedType_.Load(game, kParkedType);
        introBegin();   // DoIntro
    }

protected:
    void onFrame(Game& game) override {
        door_.tick(game);
        intro_.tick();
        // the events a script is told of: Ped::WhenEntersVehicle, WhenExitsVehicle, Entity::WhenDead, ScriptPlayer::WhenBusted
        const int before = prevCar_;
        const bool wasBusted = busted_;
        prevCar_ = game.playerCar;
        busted_ = game.arrested();
        if (before < 0 && prevCar_ >= 0) run(onEntered_);
        else if (before >= 0 && prevCar_ < 0) run(onExited_);
        if (game.player.dead || (busted_ && !wasBusted)) run(onDead_);
    }

private:
    using State = void (KenA12::*)();
    static void run(const CallBack& cb) { const CallBack f = cb; if (f.valid()) f.fn(); }
    CallBack to(State fn) { return process_.call([this, fn] { (this->*fn)(); }); }
    void waitFor(int frames, State fn) { process_.wait(frames, [this, fn] { (this->*fn)(); }); }
    void stop() {   // cScriptProcessBase::Stop
        process_.stop();
        g_->onHotwire = nullptr;
    }
    void setState(State state) {
        stop();
        setDefaultCallbacks();
        (this->*state)();
    }
    script::EntityRef player() const { return script::EntityRef::player(); }
    script::HUDImpl hud() const { return script::HUD(*g_); }
    script::WorldImpl world() const { return script::World(*g_); }
    void collide(bool on) { g_->player.collisionProof = !on; }   // Entity::Set on the player
    void garage(bool locked) {   // locked and shut, or open for him
        world().SetMissionGarageLocked(kMissionGarage, locked);
        world().SetGarageOpenForCutscene(kMissionGarage, !locked);
    }
    void enableControls() {   // ScriptPlayer::EnableControls(true, true)
        g_->scriptCutscene = false;
        g_->cutscene = g_->sequence != nullptr;
    }
    void placePlayer(const int32_t at[3]) {   // Ped::SetPosition, Ped::WarpToPosition: out of a vehicle first
        g_->pullPlayerOutOfCar();
        prevCar_ = g_->playerCar;
        std::copy(at, at + 3, g_->player.pos);
        std::fill(g_->player.vel, g_->player.vel + 3, 0);
        g_->player.placeOnGround(&g_->collision);
    }
    bool garageHasPlayer() const { return inGarage_.IsValid() && inGarage_.Contains(*g_, player()); }

    // cKEN_A12::SetDefaultCallbacks
    void setDefaultCallbacks() {
        if (!g_->player.dead) onDead_ = to(&KenA12::playerDead);
        if (clockStarted_) clock_.SetCallBack(to(&KenA12::outOfTimeFailed));
        for (int i = 0; i < 3; ++i) {
            if (!cars_[i].IsValid() || !cars_[i].IsAlive() || parked_[i]) continue;
            cars_[i].WhenDead(to(&KenA12::carDead));
            cars_[i].WhenInWater(to(&KenA12::carDead));
        }
    }

    // ---- cIntro ----------------------------------------------------------------------------------------------------
    // cIntro::Begin: he comes out of Kenny's.
    // Not ported: cScriptSequenceBase::SetCamWrappers (the port's sequence camera has no wrapper to leave out)
    void introBegin() {
        script::StartCutscene(*g_, true, 0);
        Sequence* s = g_->startSequence("CSS_KEN_A12_Intro.seq");
        if (s) {
            s->setCallback(0, [this] { door_.start(*g_, kKennysDoor, 0, DoorHandler::kLeave, nullptr, true); });   // SequenceWalkOut
            s->setCallback(Sequence::kEnded, [this] { sequenceEnd(); });
            s->setCallback(Sequence::kSkipped, [this] { sequenceEnd(); });
            g_->setSceneMusicAndStart(s, 0x1D);
        } else intro_.wait(1, [this] { sequenceEnd(); });   // (the game's data is not there)
        const int32_t at[3] = {kKennysDoor[0], kKennysDoor[1] - 0x3000, 0};   // three units in front, at heading 0
        placePlayer(at);
        script::GetCamera(*g_).FadeIn(15, false, true);
    }
    void sequenceEnd() {   // cIntro::SequenceEnd
        intro_.stop();
        script::EndCutscene(*g_, 0, false);
        endIntro();
    }

    // ---- cGarageMonitor: near the garage the police and the gangs ignore him
    void playerFarFromGarage() {   // cGarageMonitor::PlayerFarFromGarage, to cGarageMonitor::MakeIgnorePlayer
        monitor_.stop();
        script::WhenEntersVicinityOf(*g_, player(), kGarageCentre, 0x23000, monitor_.call([this] {
            script::ScriptPlayer{*g_}.SetIgnoredBy(true, true);
            playerCloseToGarage();
        }));
    }
    void playerCloseToGarage() {   // cGarageMonitor::WhenPlayerCloseToGarage, to cGarageMonitor::MakeNotIgnorePlayer
        monitor_.stop();
        script::WhenLeavesVicinityOf(*g_, player(), kGarageCentre, 0x26000, monitor_.call([this] {
            script::ScriptPlayer{*g_}.SetIgnoredBy(false, false);
            playerFarFromGarage();
        }));
    }

    // cKEN_A12::EndIntro.
    // Not ported: HUDImpl::SetPrimaryObjective(0x530) (the mission's page in the PDA)
    void endIntro() {
        script::ScriptPlayer{*g_}.SetWantedMultiplier(0x41);
        playerFarFromGarage();
        makeMissionCars();
        blipCars();
        clock_.Init(*g_, 0x6000);
        clock_.AddMessage(0x53C, 0x5000);
        clock_.AddMessage(0x53D, 0x5800);
        const uint32_t end = (uint32_t)clock_.end(), part = end & 0xFFF;
        const uint32_t sixty = (part << 6) - (part << 2), minutes = sixty >> 12;
        const uint32_t tens = (uint32_t)(((uint64_t)sixty * 0x1999A) >> 32);
        const uint32_t units = (minutes - ((minutes * 0x1A) >> 8) * 10) & 0xFF;
        hud().DisplayObjectiveWithParam(0x531, {(int)(end >> 12), (int)tens, (int)units}, 0xD2, false);
        clock_.Start(to(&KenA12::outOfTimeFailed));
        current_ = -1;
        clockStarted_ = true;
        setState(&KenA12::stealCar);
    }

    // cKEN_A12::MakeMissionCars.
    // Not ported: Entity::SetTimeSlicing on the parked car (the port steps every vehicle every frame)
    void makeMissionCars() {
        for (int i = 0; i < 3; ++i) {
            cars_[i] = script::CreateVehicle(*g_, types_[i], 1, 0);
            cars_[i].SetPosition(kCarAt[i]);
            cars_[i].SetHeading(kCarHeading[i]);
            cars_[i].SetDamageTakenMultiplier(0x32);
            if (i == 0) cars_[i].SetHotWireMode(2);
            if (i == 2) cars_[i].SetHotWireMode(3);
            if (i != 1) continue;
            ped_ = script::CreatePed(*g_, 1);
            ped_.SetPosition(kPedAt, true);
            ped_.SetHeading(0xB4);
            ped_.SetMale(true);
            ped_.SetTargetable(false);
        }
        script::Area around;   // +0x3B0
        around.SetToCircularArea(*g_, kParkedAt, 0x5000);
        around.ClearEntities(true, true);
        parkedCar_ = script::CreateVehicle(*g_, parkedType_, 1, 0);
        parkedCar_.SetPosition(kParkedAt);
        parkedCar_.SetHeading(5);
    }

    void blipCars() {   // cKEN_A12::BlipCars
        hud().ClearAllGPSRoutes();
        for (int i = 0; i < 3; ++i) {
            if (!cars_[i].IsValid() || !cars_[i].IsSensibleForAIToUse() || carMarks_[i].IsValid()) continue;
            carMarks_[i] = hud().AddBlip(script::EntityRef::vehicle(cars_[i].uid()), script::kRadarOnly, script::kLongRange);
            int32_t at[3];
            cars_[i].GetPosition(at);
            hud().PlotGPSRoute(at, stolen_ != 2, 0x53A, 9, carMarks_[i]);
            hud().ChangeBlipStyle(carMarks_[i], 9, 0, 0x1000, false);
        }
    }
    void blipGarage() {   // cKEN_A12::BlipGarage
        if (garageMark_.IsValid()) return;
        garageMark_ = world().CreateMarkerForMissionGarage(kGarageCentre);
        hud().PlotGPSRoute(kGpsDest, false, 0x53B, 7, garageMark_);
    }
    void unblipGarage() {
        if (!garageMark_.IsValid()) return;
        garageMark_.Delete();
        hud().RemoveGPSDestination(kGpsDest);
    }

    // ---- to a car, and into it --------------------------------------------------------------------------------------
    void stealCar() { onEntered_ = to(&KenA12::checkPlayerCar); }   // cKEN_A12::StealCar

    void checkPlayerCar() {   // cKEN_A12::CheckPlayerCar: another vehicle leaves it waiting
        for (int i = 0; i < 3; ++i) {
            if (g_->playerCar < 0 || !cars_[i].IsValid() || g_->cars[g_->playerCar].uid != cars_[i].uid()) continue;
            stop();
            for (script::Marker& m : carMarks_) m.Delete();
            hud().RemoveAllGPSDestinations();
            current_ = i;
            setState(hotwired_[i] ? &KenA12::hotwiringPassed : &KenA12::hotwireCar);
            return;
        }
    }

    void hotwireCar() {   // cKEN_A12::HotwireCar
        const CallBack passed = to(&KenA12::hotwiringPassed), failed = to(&KenA12::hotwiringFailed);
        g_->onHotwire = [passed, failed](bool success) { run(success ? passed : failed); };
        onExited_ = to(&KenA12::playerLeftCar);
    }

    void makeCops() {
        for (int i = 0; i < 2; ++i) cops_[i].Init(*g_, i);
        copsMade_ = true;
    }
    void hotwiringPassed() { hotwiringDone(false); }   // cKEN_A12::HotwiringPassed
    void hotwiringFailed() { hotwiringDone(true); }    // cKEN_A12::HotwiringFailed: he may take it all the same
    void hotwiringDone(bool failed) {
        hud().DisplayObjective(0x533, 0xF0);
        hotwired_[current_] = true;
        blipGarage();
        if (failed && current_ == 2 && !copsMade_) {
            makeCops();
            copDoor_.Start(*g_);
        }
        int32_t at[3];
        player().position(*g_, at);
        if (distance(at, kGarageCentre) < kNear) {
            garage(false);
            setState(&KenA12::parkInGarage);
        } else setState(&KenA12::getCloseToGarage);
    }

    void playerLeftCar() {   // cKEN_A12::PlayerLeftCar
        stop();
        garage(true);
        unblipGarage();
        blipCars();
        if (carMarks_[current_].IsValid()) hud().DisplayObjective(0x532, 0xD2);
        if (current_ == 2 && !copsMade_) makeCops();
        setState(&KenA12::stealCar);
    }

    // ---- to the garage, and into it ---------------------------------------------------------------------------------
    void getCloseToGarage() {   // cKEN_A12::GetCloseToGarage
        onExited_ = to(&KenA12::playerLeftCar);
        script::WhenEntersVicinityOf(*g_, player(), kGarageCentre, kNear, to(&KenA12::setStateParkInGarage));
    }
    void setStateParkInGarage() {   // cKEN_A12::SetStateParkInGarage
        hud().DisplayObjective(0x534, 0xF0);
        garage(false);
        setState(&KenA12::parkInGarage);
    }
    void parkInGarage() {   // cKEN_A12::ParkInGarage
        onExited_ = to(&KenA12::playerLeftCar);
        script::WhenLeavesVicinityOf(*g_, player(), kGarageCentre, kNear, to(&KenA12::playerLeftVicinityOfGarage));
        if (!world().SetMissionGarageCallBack(kMissionGarage, to(&KenA12::carInGarage), cars_[current_],
                                              to(&KenA12::closeDoorRemoveBlips)))
            waitFor(10, &KenA12::retryGarage);
    }
    void retryGarage() {   // cKEN_A12::RetryGarage
        stop();
        if (g_->playerCar >= 0 && g_->cars[g_->playerCar].speed() < 0x5000) garage(false);
        setState(&KenA12::parkInGarage);
    }
    void playerLeftVicinityOfGarage() {   // cKEN_A12::PlayerLeftVicinityOfGarage
        stop();
        garage(true);
        hud().DeleteCurrentObjective();
        setState(&KenA12::getCloseToGarage);
    }
    void closeDoorRemoveBlips() {   // cKEN_A12::CloseDoorRemoveBlips
        hud().DeleteCurrentObjective();
        CameraFollowState::set(false);   // WorldImpl::CameraFollowPlayer
        unblipGarage();
    }
    void carInGarage() {   // cKEN_A12::CarInGarage
        stop();
        world().SetGarageOpenForCutscene(kMissionGarage, true);
        setState(&KenA12::walkPlayerOut);
    }
    // cKEN_A12::WalkPlayerOut.
    // Not ported: Entity::Set(1) on the car (the port's vehicles always collide; he is put down in front of it)
    void walkPlayerOut() {
        if (cars_[current_].IsValid()) {
            int32_t at[3];
            cars_[current_].GetPosition(at);
            hud().RemoveGPSDestination(at);
            parked_[current_] = true;
        }
        collide(false);
        placePlayer(kGarageInside);
        g_->scriptWalk.on = true;   // Ped::SetGoTo
        g_->scriptWalk.walking = false;
        std::copy(kWalkOut, kWalkOut + 3, g_->scriptWalk.target);
        script::WhenEntersVicinityOf(*g_, player(), kWalkOut, 0x3000, to(&KenA12::playerLeftGarage));
    }
    void playerLeftGarage() {   // cKEN_A12::PlayerLeftGarage: what stands in the garage is delivered
        garage(true);
        CameraFollowState::set(true);
        script::ScriptPlayer{*g_}.SetDisableExitCar(false);
        collide(true);
        for (int i = 0; i < 3; ++i) {
            if (!cars_[i].IsValid() || !inGarage_.Contains(*g_, script::EntityRef::vehicle(cars_[i].uid()))) continue;
            carMarks_[i].Delete();
            cars_[i].Delete(false);
            ++stolen_;
        }
        setState(&KenA12::countStolenCars);
    }
    void countStolenCars() {   // cKEN_A12::CountStolenCars
        script::EndCutscene(*g_, 0x1E, true);
        if (stolen_ == 3) {
            hud().DeleteQueue();
            clock_.Cleanup();
            setState(&KenA12::waitBeforeOutro);
            return;
        }
        if (stolen_ == 1) hud().DisplayObjective(0x535, 0xF0);
        if (stolen_ == 2) hud().DisplayObjective(0x536, 0xF0);
        blipCars();
        setState(&KenA12::stealCar);
    }

    // ---- the end ----------------------------------------------------------------------------------------------------
    void waitBeforeOutro() { waitFor(0x3C, &KenA12::waitBeforePass); }   // cKEN_A12::WaitBeforeOutro
    void waitBeforePass() {   // cKEN_A12::WaitBeforePass
        garage(true);
        enableControls();
        setState(&KenA12::passed);
    }
    void passed() { stop(); missionPassed(*g_); }   // cKEN_A12::Passed

    void playerDead() { failFor(0); }        // cKEN_A12::PlayerDead
    void carDead() { failFor(1); }           // cKEN_A12::CarDead
    void outOfTimeFailed() { if (stolen_ != 3) failFor(2); }   // cKEN_A12::OutOfTimeFailed
    void failFor(int reason) { reason_ = reason; setState(&KenA12::failed); }

    void failed() {   // cKEN_A12::Failed
        if (g_->deathArrestExecuted()) {
            stop();
            mainCleanup();
            script::EndCutscene(*g_, 0, true);   // (the garage may have had the controls; nothing else gives them back here)
            missionFailed(*g_);
        } else setState(garageHasPlayer() ? &KenA12::fadeBeforeFail : &KenA12::proceedToFail);
    }
    void fadeBeforeFail() {   // cKEN_A12::FadeBeforeFail
        stop();
        const CallBack done = to(&KenA12::fadedOutFail);
        const script::CameraImpl camera = script::GetCamera(*g_);
        if (camera.IsScreenFaded(true, false)) run(done);
        else camera.FadeToBlack(15, done, true, true);
    }
    void fadedOutFail() {   // cKEN_A12::FadedOutFail
        if (garageHasPlayer()) {
            g_->scriptWalk.on = false;   // Ped::SetIdle
            placePlayer(kWalkOut);
        }
        setState(&KenA12::waitBeforeFadeIn);
    }
    void waitBeforeFadeIn() {   // cKEN_A12::WaitBeforeFadeIn
        mainCleanup();
        script::EndCutscene(*g_, 0, true);
        g_->seqCamera.active = false;   // CameraImpl::SetBehindPlayer(0)
        g_->camera.reset(g_->player.pos, g_->player.heading());
        waitFor(0x3C, &KenA12::waitingBeforeFadingIn);
    }
    void waitingBeforeFadingIn() {   // cKEN_A12::WaitingBeforeFadingIn
        const CallBack done = to(&KenA12::fadeInFail);
        const script::CameraImpl camera = script::GetCamera(*g_);
        if (camera.IsScreenFaded(true, false)) camera.FadeIn(15, done, true, true);
        else run(done);
    }
    void fadeInFail() { setState(&KenA12::proceedToFail); }   // cKEN_A12::FadeInFail
    void proceedToFail() {   // cKEN_A12::ProceedToFail
        stop();
        mainCleanup();
        enableControls();
        if (reason_ == 2) missionFailed(*g_, text(0x537), 3);
        else if (reason_ == 1) missionFailed(*g_, text(0x538), 3);
        else missionFailed(*g_);
    }

    // cKEN_A12::MainCleanup. The cars stay in the city.
    void mainCleanup() {
        script::ScriptPlayer{*g_}.SetIgnoredBy(false, false);
        script::ScriptPlayer{*g_}.SetWantedMultiplier(100);
        hud().ClearScriptedGPSRoute(true);
        hud().RemoveAllGPSDestinations();
        unblipGarage();
        for (script::Marker& m : carMarks_) m.Delete();
        hud().RemoveAllGPSDestinations();
        clock_.Cleanup();
        if (parkedCar_.IsValid()) parkedCar_.Release();
        for (script::Vehicle& car : cars_) if (car.IsValid()) car.Release();
    }

    Game* g_ = nullptr;
    ScriptProcess process_, intro_, monitor_;
    CallBack onEntered_, onExited_, onDead_;
    int prevCar_ = -1;
    bool busted_ = false;
    script::VehicleType types_[3], parkedType_;            // +0xE8
    script::Vehicle cars_[3];                              // +0x110
    script::Marker carMarks_[3];                           // +0x140
    bool parked_[3] = {false, false, false};               // +0x188
    bool hotwired_[3] = {false, true, false};              // +0x18B: the second is not locked up
    MissionCop cops_[2];                                   // +0x190
    script::Area inGarage_;                                // +0x3A0
    bool copsMade_ = false, clockStarted_ = false;         // +0x3D0, +0x3D1
    DoorHandler door_;                                     // cIntro +0x340
    script::ScriptClock clock_;                            // +0x940
    CopDoor copDoor_;                                      // +0xA88
    int stolen_ = 0;                                       // +0xB80
    int current_ = -1;                                     // +0xB88
    script::Marker garageMark_;                            // +0xB90
    script::Ped ped_;                                      // +0xBA8
    script::Vehicle parkedCar_;                            // +0xBD8
    int reason_ = 0;                                       // +0xBE8
};

}

std::unique_ptr<Mission> Mission_Create_kena12() { return std::make_unique<KenA12>(); }
