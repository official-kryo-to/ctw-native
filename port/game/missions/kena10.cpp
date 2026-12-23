// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// kena10::cKEN_A10: Kenny's car to Ling's place, the police that turn up there lost by taking them down, hiding or a
// respray, and back to the apartment. Its scenes and helpers are script/kena10_scenes.h.
//
// Not ported: cKEN_A10::CheckGPSTutorialDone with PDAImpl::GetGPSLockStatus, PDAImpl::SetGPSLockStatus,
// PDAImpl::SetActivePdaTutorial and the rest of the GPS lesson: the port's GPS is never locked, and an unlocked one takes
// cKEN_A10::StartGPSTutorial straight to cKEN_A10::DriveToLing.
// Not ported: cContextHelp::SuppressContextHelp and WorldImpl::WhenResourcesLoaded (a type's model is there once it is loaded).
// Not ported: PDAImpl::SetControl (the PDA's keys stay live in the port's cutscenes).
#include "game.h"
#include "script/kena10_scenes.h"

namespace {
using script::Process;

constexpr int32_t kLing[3] = {-0x31599, -0x1D65C2, 0};
constexpr int32_t kLot[3] = {-0x31947, -0x1D968F, 0};         // round Ling's: cleared as he comes
constexpr int32_t kApartment[3] = {0x13B6B8, 0x1907A, 0};

class KenA10 : public Mission, private Process {
public:
    ~KenA10() override {   // (ended from outside while Ling walks up: she stops, and the camera is the game's again)
        if (!g_) return;
        g_->cutsceneBookend.Stop();
        if (!g_->sequence) g_->seqCamera.active = false;
    }
    int id() const override { return 0x3BA; }
    bool testScene(const std::string& scene) override { return atLings_ = scene == "ling"; }
    void start(Game& game) override {   // cKEN_A10::Init
        g_ = &game;
        loadText(game.dataDir, "KEN_A10");
        carType_.Load(game, 0x65);
        copType_.Load(game, 0x12);
        static constexpr int kEvent[4] = {0x41, 0x42, 0x52, 0x54};
        for (int i = 0; i < 4; ++i) eventTypes_[i].Load(game, kEvent[i]);
        playerType_.Load(game, 0x5E);
        game.tripSkip.add(kLing, 180);
        // (vehicle 0x13, which the script loads too, is never made)
        script::World(game).SetAmbientCopPercentageMultiplier(0);
        if (player().GetWantedLevel() >= 1) player().SetWantedLevel(0, false, true, true);
        go(&KenA10::resourcesLoaded);
    }

private:
    using State = void (KenA10::*)();
    using Process::wait;
    void go(State s) { setState([this, s] { if (!over_) (this->*s)(); }); }
    CallBack to(State s) const { return process().call([this, s] { const_cast<KenA10*>(this)->go(s); }); }
    CallBack run(State s) const { return process().call([this, s] { (const_cast<KenA10*>(this)->*s)(); }); }
    script::ScriptPlayer player() const { return {*g_}; }
    script::HUDImpl hud() const { return script::HUD(*g_); }
    bool inVehicle() const { return g_->playerCar >= 0; }
    bool inCar() const { return car_.IsValid() && player().GetVehicle() == car_.uid(); }
    bool carOk() const { return car_.IsValid() && car_.IsAlive() && car_.IsSensibleForAIToUse(); }

    void onFrame(Game& game) override {
        g_ = &game;
        intro_.tick(game);
        midtro_.tick(game);
        outro_.tick(game);
        event_.tick();
        poll();
    }

    // Ped::WhenExitsVehicle and Ped::WhenEntersVehicle on the player: when he does, not while he is
    void whenVehicle(bool entered, State s, bool asState) {
        bool in = inVehicle();
        listen([this, in, entered]() mutable { const bool was = in; in = inVehicle(); return in != was && in == entered; },
               [this, s, asState] { if (asState) go(s); else (this->*s)(); });
    }
    void whenExits(State s) { whenVehicle(false, s, true); }
    void whenEnters(State s) { whenVehicle(true, s, false); }

    void setDefaultCallbacks() override {   // cKEN_A10::SetDefaultCallbacks
        if (over_) return;
        if (g_->player.dead) {   // (Entity::IsAlive)
            if (!g_->deathArrestExecuted()) failed();
            return;
        }
        listen([this] { return g_->player.dead; }, [this] { go(&KenA10::failed); });     // cKEN_A10::PlayerDeadOrBusted
        listen([this] { return g_->arrested(); }, [this] { go(&KenA10::failed); });
        if (tripSkip_) g_->tripSkip.setCallback(run(&KenA10::setStateToFadeOutForTripSkip));
        if (!car_.IsValid() || !car_.IsAlive()) return;
        car_.WhenDead(to(&KenA10::waitBeforeCarDestroyed));
        car_.WhenInWater(to(&KenA10::waitBeforeCarDestroyed));
    }

    // cContextHelp::DisplayMissionHelpKey(id, force, 0xF0, true)
    bool missionHelp(int id, bool force) {
        return g_->contextHelp.displayMissionHelpKey(*g_, id < 0x52F ? g_->mainText(id) : text(id), force, 0xF0, true);
    }
    // cKEN_A10::DisplaySteeringAssistHelp and cKEN_A10::DisplayPDABriefHelp: once, when no objective is up
    void helpWhenFree(int id, bool& shown) {
        if (shown) return;
        if (!hud().IsObjectiveBeingDisplayed() && missionHelp(id, false)) { shown = true; return; }
        wait(0xA, [this, id, &shown] { helpWhenFree(id, shown); });
    }

    // ---- the trip skip, once its offer is taken: to black, and in Kenny's car at Ling's

    void setStateToFadeOutForTripSkip() {   // cKEN_A10::SetStateToFadeOutForTripSkip
        tripSkip_ = false;
        go(&KenA10::fadeOutForTripSkip);
    }

    void fadeOutForTripSkip() {   // cKEN_A10::FadeOutForTripSkip
        script::StartCutscene(*g_, false, 0);
        removeBlip(carBlip_);
        removeBlip(lingBlip_);
        const auto camera = script::GetCamera(*g_);
        if (camera.IsScreenFaded(true, false)) doTripSkip();
        else camera.FadeToBlack(15, run(&KenA10::doTripSkip), true, true);
    }

    void doTripSkip() {   // cKEN_A10::DoTripSkip
        g_->tripSkip.restore(*g_);
        if (!inCar()) player().WarpIntoVehicle(car_.uid(), 0);
        if (inCar()) {   // (Ped::SetPosition and Ped::SetHeading: they are his vehicle's)
            car_.SetPosition(kLing);
            car_.SetHeading(180);
        }
        wait(0x1E, [this] { go(&KenA10::doMidtroCutscene); });
    }

    // ---- the blips and the routes to them

    void removeBlip(script::Marker& blip) {
        if (!blip.IsValid()) return;
        blip.Delete();
        hud().ClearScriptedGPSRoute(true);
    }
    void createCarBlip() {   // cKEN_A10::CreateCarBlip
        if (carBlip_.IsValid() || !car_.IsValid() || !car_.IsAlive()) return;
        carBlip_ = hud().AddBlip(script::EntityRef::vehicle(car_.uid()), script::kRadarOnly, script::kLongRange);
        hud().ChangeBlipStyle(carBlip_, 9, 0, 0x1000, false);
        int32_t at[3];
        car_.GetPosition(at);
        hud().PlotGPSRoute(at, true, 0x540);
    }
    void createPlaceBlip(script::Marker& blip, const int32_t at[3], const int32_t route[3], uint32_t name) {
        if (blip.IsValid()) return;
        blip = hud().AddBlip(at, script::kMarker3D, script::kLongRange);
        hud().ChangeBlipStyle(blip, 7, 0, 0x1000, false);
        hud().PlotGPSRoute(route, false, name);
    }
    void createLingBlip() {   // cKEN_A10::CreateLingBlip: the route ends on the road outside
        const int32_t road[3] = {-0x234A3, -0x1EC147, 0};
        createPlaceBlip(lingBlip_, kLing, road, 0x53E);
    }
    void createApartmentBlip() { createPlaceBlip(apartmentBlip_, kApartment, kApartment, 0x53F); }

    // ---- to the car

    void resourcesLoaded() {   // cKEN_A10::ResourcesLoaded
        if (atLings_) {   // PC extra (testScene): in the car on the road outside Ling's
            createKennysCar();
            const int32_t road[3] = {-0x234A3, -0x1EC147, 0};
            car_.SetPosition(road, true, false);
            car_.TurnTo(kLing);
            player().WarpIntoVehicle(car_.uid(), 0);
            g_->world.loadAllNow(road[0] / 4096.f, road[1] / 4096.f);
            g_->wanted.setMaxLevel(1);   // (as cKEN_A10::IntroCutsceneDone leaves it)
            player().SetWantedMultiplier(5);
            go(&KenA10::driveToLing);
            return;
        }
        intro_.createCar = process().callback([this] { createKennysCar(); });
        intro_.done = process().callback([this] { go(&KenA10::introCutsceneDone); });
        intro_.begin(*g_);
    }

    void createKennysCar() {   // cKEN_A10::CreateKennysCar
        if (car_.IsValid()) return;
        car_ = script::CreateVehicle(*g_, carType_, 1);
        const int32_t at[3] = {0x147A3D, -0x2C999, 0};
        car_.SetPosition(at, true, false);
        car_.SetHeading(0x113);
        car_.SetDamageTakenMultiplier(0x4B);
        car_.SetAutoLevel(true);
    }

    void introCutsceneDone() {   // cKEN_A10::IntroCutsceneDone
        hud().SetPrimaryObjective(0x53B);
        g_->wanted.setMaxLevel(1);
        player().SetWantedMultiplier(5);
        go(&KenA10::enterCar);
    }

    void enterCar() {   // cKEN_A10::EnterCar
        if (!carOk()) return;
        hud().DisplayObjective(0x541);
        createCarBlip();
        whenEnters(&KenA10::checkIfProperCar1);
    }

    void checkIfProperCar1() {   // cKEN_A10::CheckIfProperCar1
        if (!carOk() || !inVehicle()) return;
        go(inCar() ? &KenA10::startGpsTutorial : &KenA10::enterCar);
    }

    void startGpsTutorial() {
        if (!carOk()) return;
        hud().DeleteQueue();
        removeBlip(carBlip_);
        go(&KenA10::driveToLing);
    }

    // ---- to Ling's

    void driveToLing() {   // cKEN_A10::DriveToLing
        if (!carOk()) return;
        stage_ = 1;
        hud().DisplayObjective(0x542);
        createLingBlip();
        goal_.SetToCircularArea(*g_, kLing, 0x5000);
        script::WhenEnters(*g_, script::EntityRef::player(), goal_, process().call([this] {
            player().MakeSafeForCutscene(true);
            g_->cutscene = g_->scriptCutscene = true;   // ScriptPlayer::EnableControls(false, true)
            player().SetIgnoredBy(true, true);
            go(&KenA10::startMidtroCutscene);
        }));
        near_.SetToCircularArea(*g_, kLot, 0x50000);
        script::WhenEnters(*g_, script::EntityRef::player(), near_, process().call([this] {   // cKEN_A10::ClearEntitiesAroundLing
            lot_.SetToCircularArea(*g_, kLot, 0x1E000);
            lot_.ClearEntities(true, true);
        }));
        whenExits(&KenA10::getBackIntoCar);
        if (!eventMade_) {
            eventMade_ = true;
            event_.init(*g_, eventTypes_[0], eventTypes_[1], eventTypes_[2], eventTypes_[3]);
        }
        if (!steeringHelp_) wait(0xD2, [this] { helpWhenFree(0x530, steeringHelp_); });
    }

    void startMidtroCutscene() {   // cKEN_A10::StartMidtroCutscene
        hud().DeleteQueue();
        event_.stopEvent();
        for (script::VehicleType& type : eventTypes_) type.Release();
        removeBlip(lingBlip_);
        go(&KenA10::doMidtroCutscene);
    }

    void doMidtroCutscene() {   // cKEN_A10::DoMidtroCutscene
        midtro_.start(*g_, car_, copType_, playerType_, process().callback([this] { go(&KenA10::midtroCutsceneDone); }));
    }

    void midtroCutsceneDone() {   // cKEN_A10::MidtroCutsceneDone
        g_->tripSkip.setCurrent(0);
        script::World(*g_).SetAmbientCopPercentageMultiplier(0x64);
        hud().DeleteQueue();
        hud().DeleteCurrentObjective();
        withLing_ = true;
        hud().SetPrimaryObjective(0x53C);
        go(&KenA10::loseCops);
    }

    // ---- the police

    void loseCops() {   // cKEN_A10::LoseCops
        if (!carOk()) return;
        stage_ = 2;
        hud().DisplayObjective(0x544);
        if (!wantedGiven_) {
            player().SetWantedLevel(2, false, true, true);
            g_->wanted.setMaxLevel(2);
            wantedGiven_ = true;
        }
        blueHelp_.shown = false;
        go(&KenA10::waitForWantedLevelChange);
    }

    void waitForWantedLevelChange() {   // cKEN_A10::WaitForWantedLevelChange
        if (!carOk()) return;
        whenExits(&KenA10::getBackIntoCar);
        listenForEscape();
    }

    void listenForEscape() {
        player().WhenWantedLevelFlashes(to(&KenA10::wantedStarsFlashing));
        player().WhenCollectsPoliceBribe(run(&KenA10::isWantedLevelClean));
        if (!blueHelp_.shown) player().WhenRadarGoesBlue(run(&KenA10::displayFlashingBlueHelpText));
    }

    void isWantedLevelClean() {   // cKEN_A10::IsWantedLevelClean
        if (carOk() && player().GetWantedLevel() == 0) go(&KenA10::goToApartment);
    }

    void displayFlashingBlueHelpText() {   // cKEN_A10::DisplayFlashingBlueHelpText
        if (blueHelp_.shown) return;
        blueHelp_.show = [this] { return missionHelp(0x536, false); };
        blueHelp_.start(*g_);
    }

    void wantedStarsFlashing() {   // cKEN_A10::WantedStarsFlashing
        blueHelp_.end();
        if (!carOk()) return;
        stage_ = 3;
        hud().DeleteQueue();
        missionHelp(0x157, true);
        if (inCar()) {
            whenExits(&KenA10::getBackIntoCar);
            player().WhenNoCrimePeriodSucceeded(to(&KenA10::shortWaitBeforeProgressing));
            player().WhenWantedLevelChanges(run(&KenA10::checkPlayerLostCopsAgain));
        } else {
            player().WhenNoCrimePeriodSucceeded(to(&KenA10::getBackIntoCar));
            whenEnters(&KenA10::checkIfProperCar2);
        }
    }

    void checkPlayerLostCopsAgain() {   // cKEN_A10::CheckPlayerLostCopsAgain
        if (carOk()) go(player().GetWantedLevel() == 0 ? &KenA10::goToApartment : &KenA10::loseCopsAgain);
    }

    void shortWaitBeforeProgressing() {   // cKEN_A10::ShortWaitBeforeProgressing
        stage_ = 3;
        if (!homeward_) hud().SetPrimaryObjective(0x53D);
        homeward_ = true;
        hud().DisplayObjective(0x52F, 0x96);
        whenExits(&KenA10::getBackIntoCar);
        player().WhenWantedLevelChanges(to(&KenA10::loseCopsAgain));
        wait(0x96, [this] { go(&KenA10::goToApartment); });
    }

    void loseCopsAgain() {   // cKEN_A10::LoseCopsAgain
        if (!carOk()) return;
        stage_ = 4;
        player().SetWantedMultiplier(0x64);
        removeBlip(apartmentBlip_);
        hud().DisplayObjective(0x546);
        whenExits(&KenA10::getBackIntoCar);
        player().WhenWantedLevelChanges(run(&KenA10::checkPlayerLostCopsAgain));
    }

    // ---- out of the car, and back in

    void getBackIntoCar() {   // cKEN_A10::GetBackIntoCar
        hud().DeleteQueue();
        if (!carOk()) return;
        hud().DisplayObjective(0x543);
        if (stage_ == 1) removeBlip(lingBlip_);
        if (stage_ == 2) {
            blueHelp_.end();
            listenForEscape();
        }
        if (stage_ == 3) removeBlip(apartmentBlip_);
        createCarBlip();
        whenEnters(&KenA10::checkIfProperCar2);
    }

    void checkIfProperCar2() {   // cKEN_A10::CheckIfProperCar2
        if (!carOk()) return;
        if (!inCar()) { go(&KenA10::getBackIntoCar); return; }
        removeBlip(carBlip_);
        const int wanted = player().GetWantedLevel();
        if (stage_ == 2 || stage_ == 4) { if (wanted == 0) stage_ = 3; }
        else if (stage_ == 3 && wanted > 0) stage_ = 4;
        if (stage_ == 1) go(&KenA10::driveToLing);
        else if (stage_ == 2) go(&KenA10::loseCops);
        else if (stage_ == 3) go(&KenA10::goToApartment);
        else if (stage_ == 4) go(&KenA10::loseCopsAgain);
    }

    // ---- home

    void goToApartment() {   // cKEN_A10::GoToApartment
        blueHelp_.end();
        if (!carOk()) return;
        stage_ = 3;
        goal_.SetToCircularArea(*g_, kApartment, 0x5000);
        if (goal_.Contains(*g_, script::EntityRef::player())) { go(&KenA10::startOutroCutscene); return; }
        script::WhenEnters(*g_, script::EntityRef::player(), goal_, to(&KenA10::startOutroCutscene));
        whenExits(&KenA10::getBackIntoCar);
        player().WhenWantedLevelChanges(to(&KenA10::loseCopsAgain));
        if (!homeward_) {
            homeward_ = true;
            hud().SetPrimaryObjective(0x53D);
            const int32_t centre[3] = {0x139228, 0x2CB48, 0}, half[3] = {0x3EA7A, 0x2D370, 0};
            roads_.SetToRectangularArea(*g_, centre, half);
            roads_.SetRoadNodesOff(true);
        }
        hud().DisplayObjective(0x545);
        if (!briefHelp_) wait(0xD2, [this] { helpWhenFree(0x534, briefHelp_); });
        player().SetWantedMultiplier(5);
        createApartmentBlip();
    }

    void startOutroCutscene() {   // cKEN_A10::StartOutroCutscene
        hud().DeleteQueue();
        if (car_.IsValid() && car_.IsAlive()) car_.SetStop(true);
        removeBlip(apartmentBlip_);
        go(&KenA10::doOutroCutscene);
    }

    void doOutroCutscene() {   // cKEN_A10::DoOutroCutscene
        outro_.car = car_;
        outro_.done = process().callback([this] { go(&KenA10::outroCutsceneDone); });
        outro_.fadeNeeded = outro_.isFadeNeeded(*g_);
        outro_.begin(*g_);
        if (car_.IsValid()) car_.Release();
    }

    void outroCutsceneDone() { wait(0x3C, [this] { go(&KenA10::passed); }); }   // cKEN_A10::OutroCutsceneDone

    // ---- the end

    void waitBeforeCarDestroyed() {   // cKEN_A10::WaitBeforeCarDestroyed
        removeAllObjectiveStuff();
        wait(0x1E, [this] { carDestroyed(); });
    }

    void carDestroyed() {   // cKEN_A10::CarDestroyed
        if (g_->deathArrestExecuted() || reason_) return;
        reason_ = withLing_ ? 2 : 1;
        go(&KenA10::failed);
    }

    void removeAllObjectiveStuff() {   // cKEN_A10::RemoveAllObjectiveStuff
        hud().DeleteQueue();
        hud().ClearScriptedGPSRoute(true);
        blueHelp_.end();
        event_.stopEvent();
        for (script::Marker* blip : {&carBlip_, &lingBlip_, &apartmentBlip_}) removeBlip(*blip);
    }

    void cleanup() {   // cKEN_A10::Cleanup
        over_ = true;
        stop();
        removeAllObjectiveStuff();
        if (car_.IsValid()) car_.Release();
        if (roads_.IsValid()) {
            roads_.SetRoadNodesOff(false);
            roads_.Delete();
        }
    }

    void passed() {   // cKEN_A10::Passed
        cleanup();
        g_->setHelpDisplayed(0xC);
        g_->setHelpDisplayed(0xD);
        if (!g_->deathArrestExecuted()) missionPassed(*g_);
    }

    void failed() {   // cKEN_A10::Failed
        cleanup();
        intro_.cancel(*g_);   // (a scene it ends in goes with the script)
        midtro_.cancel(*g_);
        outro_.cancel(*g_);
        if (g_->scriptCutscene) script::EndCutscene(*g_, 0, true);
        if (reason_) missionFailed(*g_, text(reason_ == 1 ? 0x547 : 0x548), ActStructure::kMessage3);
        else missionFailed(*g_);
    }

    script::VehicleType carType_, copType_, eventTypes_[4], playerType_;   // +0xE8 .. +0x118
    script::Vehicle car_;                                    // +0x128
    script::Marker carBlip_, lingBlip_, apartmentBlip_;      // +0x138, +0x150, +0x168
    script::Area goal_, near_, lot_, roads_;                 // +0x180, +0x2A18, +0x2A28, +0x2A40
    bool withLing_ = false;                                  // +0x190
    kena10::Intro intro_;                                    // +0x198
    kena10::Midtro midtro_;                                  // +0x620
    kena10::Outro outro_;                                    // +0x21D0
    kena10::FlashingBlueHelp blueHelp_;                      // +0x2760
    kena10::IncidentalEvent event_;                          // +0x2850
    bool eventMade_ = false, steeringHelp_ = false, wantedGiven_ = false, briefHelp_ = false;   // +0x2A10, 11, 12, 14
    bool tripSkip_ = true;                                   // +0x2A38: its offer may still be taken
    bool homeward_ = false;                                  // +0x2A39
    int reason_ = 0;                                         // +0x2A50: 1 the car is lost, 2 with Ling
    int stage_ = 0;                                          // +0x2A54
    bool over_ = false;
    bool atLings_ = false;                                   // PC extra: testScene
};
}   // namespace

std::unique_ptr<Mission> Mission_Create_kena10() { return std::make_unique<KenA10>(); }
