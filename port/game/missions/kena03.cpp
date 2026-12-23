// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// kena03::cKEN_A03: Kenny's drugs. The acid out of the stash at the apartment, sold to one dealer; an email about
// another; coke bought from him, two police cars, and the coke home to the stash with the police after him.
//
// Not ported, for what the port lacks:
//  - Not ported: cDealerCam::SetActive (a script has no hold on the camera's field of view).
//  - Not ported: cKEN_A03::DealerFled (nothing in the mission runs the callback the dealer keeps for it).
//  - Not ported: WorldImpl::WhenResourcesLoaded (the port loads a vehicle type at once).
//  - Not ported: WorldImpl::FreezeStockMarket (the port's market prices do not move).
//  - Not ported: PDAImpl::SetFadeDisabledForCutscene, PDAImpl::SetGPSLockStatus (no such PDA states).
//  - Not ported: PDAImpl::UnlockTradeStatsApp, PDAImpl::ClearAllDealerTips (the port has neither the app nor the tips).
//  - Not ported: cContextHelp::SuppressContextHelp (it only holds back hints the port does not show).
//  - Not ported: WorldImpl::DealerFound (cAmbDealerHandler: its dealers, their blips and their achievements).
//  - Not ported: WorldImpl::MoveLastPlayerVehicleIfInArea, and cMidtro2::MoveLastPlayerVehicle, which is only that (the
//    port does not keep the last vehicle the player left).
//  - Not ported: Entity::Set (a ped's script collision flags).
//  - Not ported: PadImpl::WhenPressed (no script callbacks on the pad: the police wait their 60 frames out).
//  - Not ported: cScriptSequenceBase::SetCamWrappers (Game::startSequence has none), nor the text id
//    cScriptSequenceBase::PlaySequence is given.
#include "game.h"
#include "script/ped.h"
#include "script/vehicle.h"
#include "script/world.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr uint32_t kRun = 0x20000000;   // iAITask's flag for SetGoTo and SetFlee
constexpr int32_t kRouteHome[3] = {1521049, 99328, 0}, kSafehouse[3] = {1543536, 92078, 0};
constexpr int32_t kDealerPos[2][3] = {{864256, 1908736, 0}, {2537840, 1785896, 0}};
constexpr int32_t kCopStart[2][3] = {{2912829, 1616404, 0}, {2519326, 1564139, 0}};
constexpr int32_t kCopDrive[2][3] = {{2612142, 1766604, 0}, {2527559, 1682391, 0}};
constexpr int32_t kCopWalk[2][3] = {{2561679, 1747927, 0}, {2512732, 1726504, 0}};
constexpr int kSecCamera = 1;   // the script's prop

int16_t angle(int32_t a, int32_t b) {   // ATan2(cFixed, cFixed)
    return (int16_t)std::clamp((int)(atan2f((float)a, (float)b) * 10430.f), -0x8000, 0x7FFF);
}
int32_t distance(const int32_t a[3], const int32_t b[3]) {
    int64_t sum = 0;
    for (int k = 0; k < 3; ++k) {
        const int32_t d = (int32_t)((uint32_t)a[k] - (uint32_t)b[k]);
        sum += (int64_t)d * d;
    }
    return (int32_t)(uint32_t)std::sqrt((double)(uint64_t)sum);
}

// cMissionDealer: the man who buys, or who sells
struct Dealer {
    Game* g = nullptr;
    ScriptProcess process;
    script::Ped ped;               // +0xE8
    bool facesPlayer = true;       // +0xF9
    int index = 0;                 // +0xFC
    script::Marker near, far;      // +0x100, +0x118

    bool alive() const { return ped.IsValid() && ped.IsAlive(); }

    void create(int i) {           // CreateDealer
        index = i;
        if (i) {
            int32_t at[3];
            g->focus(at);
            ped = script::Ped::Of(*g, g->peds.createMissionPed(*g, 1, at, 2));
            ped.SetColour(5, 2);
        } else {
            ped = script::CreatePed(*g, 7);
        }
        ped.SetMale(true);
        ped.SetPosition(kDealerPos[i], true);
        ped.SetHeading(0);
        facesPlayer = true;
        process.stop();            // SetState(CheckCops)
        if (alive()) ped.WhenDead(process.call([this] { cleanup(); }));   // SetDefaultCallbacks
        checkCops();
    }
    void checkCops() {             // CheckCops: every 10 frames he turns to the player
        if (!alive()) return;
        if (facesPlayer) ped.TurnTo(script::SimpleMover::OfPlayer(*g));
        process.wait(0xA, [this] {
            process.stop();
            if (alive()) ped.WhenDead(process.call([this] { cleanup(); }));
            checkCops();
        });
    }
    void deleteBlips() { near.Delete(); far.Delete(); }
    void addFarBlip() {
        if (far.IsValid()) return;
        far = script::HUD(*g).AddBlip(ped, script::kRadarOnly, script::kLongRange);
        script::HUD(*g).ChangeBlipStyle(far, 9, 2);
    }
    void showBlip() {              // SetDealerBlip(true)
        if (!alive()) return;
        const script::HUDImpl hud = script::HUD(*g);
        if (!near.IsValid()) near = hud.AddBlip(ped, script::kRadarOnly, script::kLongRange);
        hud.SetBlipSprite(near, index ? 0x1B : 0x17);
        hud.ChangeBlipStyle(near, 9, 1);
        if (index) {
            near.SetSprite(0x1D);
            near.SetSpritePalette(5);
            near.SetLongRange(false);
            return;
        }
        if (far.IsValid()) return;
        addFarBlip();
        int32_t at[3];
        ped.GetPosition(at);
        hud.PlotGPSRoute(at, false);
    }
    void blipToLongRange() {       // SetBlipToLongRange
        if (near.IsValid()) near.SetLongRange(true);
        addFarBlip();
    }
    void cleanup() {               // Cleanup: he runs if he is seen, and is gone if not
        process.stop();
        script::HUD(*g).ClearScriptedGPSRoute(true);
        deleteBlips();
        if (!ped.IsValid()) return;
        if (!ped.IsAlive()) { ped.Release(); return; }
        if (!ped.IsOnScreen() || g->player.dead) { ped.Delete(false); return; }
        ped.SetFlee(script::SimpleMover::OfPlayer(*g), kRun);
        ped.Release();
    }
    void walkAway() {              // WalkAway
        process.stop();
        script::HUD(*g).ClearScriptedGPSRoute(true);
        deleteBlips();
        if (!ped.IsValid()) return;
        if (ped.IsAlive()) {
            const int32_t to[3] = {900505, 1966899, 0};
            ped.SetWalking(true);
            ped.SetGoTo(to, 0);
        }
        ped.Release();
    }
};

// cMissionCop: a police car that races into the second deal, and the man who gets out of it
struct Cop {
    Game* g = nullptr;
    ScriptProcess process;
    script::Vehicle car;           // +0xE8
    script::Ped ped;               // +0xF8
    int index = 0;                 // +0x108
    script::Area area;             // +0x120

    bool pedAlive() const { return ped.IsValid() && ped.IsAlive(); }
    bool carAlive() const { return car.IsValid() && car.IsAlive(); }
    void state(void (Cop::*s)()) { process.stop(); (this->*s)(); }

    void start(int i, const script::VehicleType& type) {   // Start
        index = i;
        car = script::CreateVehicle(*g, type, 1, 0);
        car.SetPosition(kCopStart[i], false, false);
        if (::Vehicle* v = car.get())   // Entity::TurnTo
            v->setHeading((int16_t)-angle(v->pos[0] - kCopDrive[i][0], kCopDrive[i][1] - v->pos[1]));
        car.ActivateRoofLights(true);
        ped = script::Ped::Of(*g, script::CreatePedInVehicle(*g, 0xA, car, 0, 0));
        ped.GiveWeapon(5, -1, false);
        ped.SetDropWeapons(false);
        process.wait(i ? 0x1E : 1, [this] { state(&Cop::driveCar); });
    }
    void driveCar() {              // DriveCar: at 60 from the first frame
        if (!carAlive()) return;
        car.SetGoTo(kCopDrive[index], true, false, 0, 0x28000, 0x1000);
        int32_t v[3];
        car.GetForward(v);
        for (int32_t& c : v) c = (int32_t)(((int64_t)c * 0x3C000) >> 12);
        car.SetVelocity(v);
        car.SetSpeed(0x3C);
        area.SetToCircularArea(*g, kCopDrive[index], 0x10000);
        script::WhenEnters(*g, script::EntityRef::vehicle(car.uid()), area, process.call([this] { state(&Cop::brakeCar); }));
    }
    void brakeCar() {              // BrakeCar
        if (!carAlive()) return;
        car.ClearAllOrders();
        car.SetTempAction(index ? DirectVehicleControl::Handbrake : DirectVehicleControl::HandbrakeLeft, 0xF);
        process.wait(0xF, [this] { state(&Cop::stopCar); });
    }
    void stopCar() {               // StopCar
        if (!carAlive()) return;
        car.ClearAllOrders();
        car.SetStop(false);
        if (pedAlive()) {
            ped.SetExitVehicle(false, false, true);
            process.when([this] { return !ped.GetVehicle(); }, [this] { state(&Cop::gotoPosition); });   // Ped::WhenExitsVehicle
        }
        car.Release();
    }
    void gotoPosition() {          // CopGotoPosition
        if (!pedAlive()) return;
        ped.SetGoTo(kCopWalk[index], kRun);
        area.SetToCircularArea(*g, kCopWalk[index], 0x1000);
        script::WhenEnters(*g, ped, area, process.call([this] {   // CopPointAtPlayer
            process.stop();
            if (!pedAlive()) return;
            ped.TurnTo(script::SimpleMover::OfPlayer(*g));
            ped.SetPlayAnim(1, 0xEA, false);   // his gun up
        }));
    }
    void cutsceneFinished() {      // CutsceneFinished
        if (!pedAlive()) return;
        ped.WhenDead(process.call([this] { cleanup(); }));
        ped.WhenDamaged(process.call([this] { state(&Cop::attackPlayer); }));
        process.wait(0x3C, [this] { state(&Cop::attackPlayer); });
    }
    void attackPlayer() {          // AttackPlayer: then he is one of the town's police
        if (!pedAlive()) { cleanup(); return; }
        ped.SetStopAnim();
        ped.SetKill(script::SimpleMover::OfPlayer(*g), 0);
        ped.WhenDead(process.call([this] { cleanup(); }));
        process.wait(0x1E, [this] { cleanup(); });
    }
    void cleanup() {               // Cleanup
        process.stop();
        if (ped.IsValid()) ped.Release();
        if (car.IsValid()) car.Release();
    }
};

class KenA03 : public Mission {
public:
    int id() const override { return 0x3B3; }
    void start(Game& game) override {
        g_ = &game;
        for (Dealer& d : dealers_) d.g = g_;
        for (Cop& c : cops_) c.g = g_;
        loadText(game.dataDir, "KEN_A03");
        init();
    }

private:
    using State = void (KenA03::*)();
    enum Reason { kNoReason, kDealerDead, kDealerAttacked, kNoMoney };
    Game* g_ = nullptr;
    Dealer dealers_[2];                     // +0xE8, +0x248
    int dealer_ = 0;                        // +0x13CC
    script::VehicleType types_[3];          // +0x1358
    script::Area houseArea_, dealArea_;     // +0x1370, +0x1390
    bool toldApartment_ = false;            // +0x13C8
    bool nearDeal_ = false;                 // +0x13C9
    bool toldEmail_ = false, emailHelp_ = false;   // +0x14C8, +0x14C9
    bool failing_ = false;
    Reason reason_ = kNoReason;             // +0x16D8

    Dealer& dealer() { return dealers_[dealer_]; }
    script::HUDImpl hud() const { return script::HUD(*g_); }
    static script::EntityRef player() { return script::EntityRef::player(); }
    bool inVehicle() const { return g_->playerCar >= 0; }   // Ped::GetVehicle().IsValid()
    void controls(bool on) { g_->cutscene = g_->scriptCutscene = !on; }   // ScriptPlayer::EnableControls
    uint32_t carried(uint32_t id) const {
        uint32_t n = 0;
        g_->trade.playerInventory(id, &n, nullptr);
        return n;
    }

    void onFrame(Game& game) override {
        door_.tick(game);
        help_.tick();
        scene_.tick();
        camera_.tick();
        for (Dealer& d : dealers_) d.process.tick();
        for (Cop& c : cops_) c.process.tick();
    }

    void setState(State state) {
        cancelAll();
        setDefaultCallbacks();
        if (!finished()) (this->*state)();
    }
    CallBack to(State state) { return call([this, state] { setState(state); }); }
    // SetDefaultCallbacks: his death or arrest is Failed. (failing_: Failed is a state too, and comes through here again)
    void setDefaultCallbacks() {
        if (!g_->player.dead) {
            when([this] { return g_->player.dead; }, [this] { setState(&KenA03::failed); });
            when([this] { return g_->arrested(); }, [this] { setState(&KenA03::failed); });
        } else if (!g_->deathArrestExecuted() && !failing_) {
            failing_ = true;
            setState(&KenA03::failed);
        }
    }

    // ---- cHelpTextManager: the six helps, each once, when no objective is up ----
    ScriptProcess help_;
    bool helpShown_[6] = {};   // +0xE8
    int help_kind_ = 0;        // +0xF0
    void helpIn(int kind, int frames) {
        help_kind_ = kind;
        if (!helpShown_[kind]) help_.wait(frames, [this] { help_.stop(); showHelpText(); });
    }
    void showHelpText() {
        static constexpr int kText[6] = {0x52F, 0x530, 0x531, 0x533, 0x534, 0x535};
        if (helpShown_[help_kind_]) { help_.stop(); return; }
        if (hud().IsObjectiveBeingDisplayed() ||
            !g_->contextHelp.displayMissionHelpKey(*g_, text(kText[help_kind_]), false, 0xF0, true)) {
            help_.wait(5, [this] { help_.stop(); showHelpText(); });
            return;
        }
        helpShown_[help_kind_] = true;
        if (help_kind_ == 3) helpIn(4, 0x12C);
    }

    // ---- cMissionIgnoreManager: on the way home the police and the gangs leave him alone near the apartment ----
    ScriptProcess ignore_;
    script::Area ignoreArea_;   // +0xE8
    void waitUntilNearSafehouse() {   // WaitUntilNearSafehouse
        ignore_.stop();
        script::ScriptPlayer{*g_}.SetIgnoredBy(false, false);
        ignoreArea_.SetToCircularArea(*g_, kSafehouse, 0x28000);
        script::WhenEnters(*g_, player(), ignoreArea_, ignore_.call([this] { ignoredNearSafehouse(); }));
    }
    void ignoredNearSafehouse() {   // NearSafehouse
        ignore_.stop();
        script::ScriptPlayer{*g_}.SetIgnoredBy(true, true);
        script::WhenLeaves(*g_, player(), ignoreArea_, ignore_.call([this] { waitUntilNearSafehouse(); }));
    }

    // ---- the scenes ----
    ScriptProcess scene_, camera_;
    std::shared_ptr<Sequence> intro_;  // cIntro's, loaded ahead for its music
    std::function<void()> sceneDone_;
    DoorHandler door_;                 // cIntro +0x350
    script::Ped cameraPed_;            // cMidtro1 +0x448
    Cop cops_[2];                      // cMidtro2 +0x358, +0x488

    void scene(void (KenA03::*begin)(), State next) {
        sceneDone_ = callback([this, next] { setState(next); });
        scene_.stop();
        (this->*begin)();
    }
    void endScene() {
        const std::function<void()> done = std::move(sceneDone_);
        sceneDone_ = nullptr;
        if (done) done();
    }
    void play(const char* name, int slot, void (KenA03::*at)(), void (KenA03::*end)()) {
        play(g_->loadSequence(name), slot, at, end);
    }
    void play(std::shared_ptr<Sequence> loaded, int slot, void (KenA03::*at)(), void (KenA03::*end)()) {
        const auto ended = scene_.callback([this, end] { scene_.wait(1, [this, end] { scene_.stop(); (this->*end)(); }); });
        if (!loaded) { ended(); return; }
        Sequence* s = g_->playSequence(std::move(loaded));
        s->setCallback(slot, scene_.callback([this, at] { (this->*at)(); }));
        s->setCallback(Sequence::kEnded, ended);
        s->setCallback(Sequence::kSkipped, ended);
    }
    void placePlayer(const int32_t at[3]) {   // Ped::SetPosition: the vehicle he is in moves as it stands
        if (inVehicle()) {
            script::Vehicle car(*g_, g_->cars[(size_t)g_->playerCar]);
            car.SetPosition(at);
            car.Release();
            return;
        }
        for (int k = 0; k < 3; ++k) { g_->player.pos[k] = at[k]; g_->player.vel[k] = 0; }
    }
    void facePlayer(int degrees) { g_->player.setHeading((int16_t)(degrees * 0xB6)); }
    void setBehindPlayer() {   // CameraImpl::SetBehindPlayer(0)
        g_->seqCamera.active = false;
        g_->camera.reset(g_->player.pos, g_->player.heading());
    }
    void density(int percent) {
        script::World(*g_).SetPedDensity(percent);
        script::World(*g_).SetCarDensity(percent);
    }

    void introBegin() {   // cIntro::Begin
        script::StartCutscene(*g_, true, 0);
        intro_ = g_->loadSequence("CSS_KEN_A03_Intro.seq");
        g_->setSceneMusicAndStart(intro_.get(), 0x1D);
        if (!g_->player.dead) {
            const int32_t at[3] = {1335214, -251863, 0};
            g_->scriptWalk.on = false;   // Ped::ClearAllOrders
            placePlayer(at);
        }
        if (script::GetCamera(*g_).GetScreenBrightNess() > 0xF) {
            if (!g_->player.dead) facePlayer(0);
            introPlay();
            return;
        }
        if (!g_->player.dead) {
            facePlayer(0xB4);
            setBehindPlayer();
        }
        script::GetCamera(*g_).FadeIn(0xF, scene_.call([this] { introPlay(); }), false, true);
    }
    void introPlay() { play(std::move(intro_), 0, &KenA03::introWalkOut, &KenA03::introEnd); }
    void introWalkOut() {   // cIntro::WalkOut: he comes out of Kenny's door
        const int32_t kennys[3] = {1333780, -244121, 0};
        door_.start(*g_, kennys, 0, DoorHandler::kLeave, nullptr, true);
    }
    void introEnd() {   // cIntro::End
        script::EndCutscene(*g_, 0, false);
        endScene();
    }

    void midtro1Begin() {   // cMidtro1::Begin, WaitUntilHUDLoadingDone
        script::StartCutscene(*g_, false, 0);
        scene_.wait(0xA, [this] {
            g_->globalFader.init(*g_, scene_.callback([this] { midtro1Setup(); }), scene_.callback([this] {
                play("CSS_KEN_A03_Midtro1a.seq", 0, &KenA03::midtro1Camera, &KenA03::midtro1End);
            }), true, false, 0xF);
        });
    }
    void midtro1Setup() {   // cMidtro1::DoStartFades, but for the player's vehicle
        const int32_t at[3] = {864419, 1921761, 0};
        script::StartCutscene(*g_, true, 0);
        placePlayer(at);
        facePlayer(0xB4);
        density(0);
    }
    void midtro1Camera() {   // cMidtro1::DoMiddleFades, SetupSecurityCamera
        const int32_t at[3] = {863313, 1813135, 0}, to[3] = {687431, 1814077, 0};
        cameraPed_ = script::CreatePed(*g_, 7);
        cameraPed_.SetPosition(at, true);
        cameraPed_.SetHeading(-90);
        // cSecCamera::CreateCamera. Not ported: DynamicProp::SetMass, DynamicProp::SetHealth (a script's prop has neither)
        // Not ported: Entity::SetPlayerDamageStatus on the camera (nothing hurts a script's prop)
        g_->removeScriptProp(kSecCamera);
        g_->scriptProps.push_back({kSecCamera, 0x37, {760627, 1769390, 0x8000}, 0, 0});
        camera_.stop();
        cameraAnimate();
        if (cameraPed_.IsValid() && cameraPed_.IsAlive()) {
            cameraPed_.SetGoTo(to, 0);
            cameraPed_.SetWalking(true);
        }
    }
    void cameraAnimate() {   // cSecCamera::Animate: it follows him, a frame at a time
        Game::ScriptProp* prop = g_->scriptProp(kSecCamera);
        int32_t at[3];
        if (!prop || !cameraPed_.GetPosition(at)) return;
        const uint32_t a = (uint16_t)angle(prop->pos[0] - at[0], at[1] - prop->pos[1]);
        int degrees = (int)((a >> 1) * 0x2D03 >> 0x14);
        if (a > 0x80AD) degrees -= 0x168;
        prop->heading = (uint16_t)((0xB4 - degrees) * 0xB6);
        camera_.wait(1, [this] { cameraAnimate(); });
    }
    void midtro1End() {   // cMidtro1::End, MidtroEndSetup, MidtroEndFinished
        hud().DeleteQueue();
        density(0x64);
        camera_.stop();
        g_->removeScriptProp(kSecCamera);
        if (cameraPed_.IsValid()) cameraPed_.Delete(false);
        script::EndCutscene(*g_, 0, false);
        endScene();
    }

    void midtro2Begin() {   // cMidtro2::Begin
        script::StartCutscene(*g_, false, 0);
        scene_.wait(0xA, [this] { midtro2DoFades(); });
    }
    void midtro2DoFades() {   // cMidtro2::DoFades, but for the player's vehicle
        const int32_t him[3] = {2525880, 1779220, 0}, seller[3] = {2528256, 1798021, 0};
        placePlayer(him);
        facePlayer(0x96);
        if (dealer().alive()) {
            dealer().ped.SetPosition(seller, true);
            dealer().ped.SetHeading(0xAA);
        }
        setBehindPlayer();
        g_->globalFader.init(*g_, scene_.callback([this] {   // IntroSetup
            density(0);
            for (int i = 0; i < 2; ++i) cops_[i].start(i, types_[1]);
            script::StartCutscene(*g_, true, 0);
        }), scene_.callback([this] {                         // IntroFinished
            play("CSS_KEN_A03_Midtro2.seq", 1, &KenA03::makeDealerRun, &KenA03::midtro2End);
        }), true, false, 0xF);
    }
    void makeDealerRun() {   // cMidtro2::MakeDealerRun
        const int32_t to[3] = {2558648, 1869578, 0};
        if (dealer().alive()) dealer().ped.SetGoTo(to, kRun);
    }
    void midtro2End() {   // cMidtro2::FinishedDone (its ped is the dealer's second handle), Finish
        for (Cop& c : cops_) c.state(&Cop::cutsceneFinished);
        setBehindPlayer();
        script::EndCutscene(*g_, 0, false);
        setBehindPlayer();
        density(0x64);
        endScene();
    }

    // ---- the mission ----
    void init() {   // Init
        script::ScriptPlayer{*g_}.SetWantedMultiplier(0xA);
        g_->wanted.setMaxLevel(1);
        script::World(*g_).SetAmbientCopPercentageMultiplier(0);
        TradeManager& t = g_->trade;
        for (uint32_t drug : {0x448, 0x44A, 0x44E}) t.removePlayerInventory(drug, 4);
        for (uint32_t drug : {0x448, 0x44A, 0x44C, 0x44E}) t.removeStashInventory(drug, 0x1E);
        t.addStashInventory(0x44E, 5, 0x14);
        t.setStdPrice(0x44E, 0x19);
        setState(&KenA03::waitDoIntro);
    }
    void waitDoIntro() { wait(0xF, [this] { doIntro(); }); }   // WaitDoIntro
    void doIntro() {   // DoIntro
        cancelAll();
        scene(&KenA03::introBegin, &KenA03::loadResources);
    }
    void loadResources() {   // LoadResources
        types_[0].Load(*g_, 0);
        types_[1].Load(*g_, 0x12);
        types_[2].Load(*g_, 0x43);
        g_->trade.setActivePdaTutorial(0);
        gEventManager().event(CallBackList(to(&KenA03::goToApartment)));
    }

    void goToApartment() {   // GoToApartment
        dealers_[0].cleanup();
        hud().PlotGPSRoute(kRouteHome, false, 0x54E);
        script::World(*g_).SetNearestSafehouseBlipped(true, false);
        if (toldApartment_) {
            hud().DisplayObjective(0x549);
        } else {
            hud().SetPrimaryObjective(0x539);
            hud().DisplayObjective(0x53C);
            toldApartment_ = true;
            std::fill(helpShown_, helpShown_ + 6, false);
        }
        houseArea_.SetToCircularArea(*g_, kSafehouse, 0x28000);
        script::WhenEnters(*g_, player(), houseArea_, to(&KenA03::nearSafehouse));
        helpIn(0, 0xD2);
    }
    void nearSafehouse() {   // NearSafehouse
        hud().ClearScriptedGPSRoute(true);
        houseArea_.SetToCircularArea(*g_, kSafehouse, 0x32000);
        script::WhenLeaves(*g_, player(), houseArea_, to(&KenA03::goToApartment));
        int32_t at[3];
        g_->focus(at);
        hud().DisplayObjective(distance(at, kSafehouse) <= 0x14000 ? 0x53E : 0x53D);
        help_.stop();
        helpIn(1, 0xD2);
        g_->safehouses.setLeaveCallback(call([this] { playerExitingSafehouse(); }));
    }
    void playerExitingSafehouse() {   // PlayerExitingSafehouse
        controls(false);
        help_.stop();
        g_->hudText.deleteCurrentObjective();
        g_->contextHelp.clearHelp(*g_);
        hud().ClearScriptedGPSRoute(true);
        dealer().deleteBlips();
        wait(0x3C, [this] { checkPlayerHasTheDrugs(); });
    }
    void checkPlayerHasTheDrugs() {   // CheckPlayerHasTheDrugs
        controls(true);
        if (carried(0x44E) < 5) { setState(&KenA03::nearSafehouse); return; }
        g_->trade.setActivePdaTutorial(3);
        dealer_ = 0;
        setState(&KenA03::setupDrugDeal);
    }

    void setupDrugDeal() {   // SetupDrugDeal
        int32_t at[3];
        g_->focus(at);
        nearDeal_ = distance(kDealerPos[dealer_], at) < 0x14000;
        if (!dealer().alive()) dealer().create(dealer_);
        helpIn(dealer_ ? 3 : 2, 0xD2);
        setState(&KenA03::goToDeal);
    }
    void dealArea(int32_t radius) { dealArea_.SetToCircularArea(*g_, kDealerPos[dealer_], radius); }
    void watchDealer() {
        dealer().ped.WhenDead(to(&KenA03::waitBeforeDealerDead));
        dealer().ped.WhenDamaged(to(&KenA03::waitBeforeDealerAttacked));
    }
    void goToDeal() {   // GoToDeal: the area about the dealer, then the man himself
        hud().ClearHelp();
        if (!nearDeal_) {
            nearDeal_ = true;
            dealArea(0x14000);
            script::WhenEnters(*g_, player(), dealArea_, to(&KenA03::goToDeal));
            hud().DisplayObjective(dealer_ ? 0x540 : 0x53F);
        } else {
            hud().ClearScriptedGPSRoute(true);
            help_.stop();
            dealArea(0x6000);
            if (dealArea_.Contains(*g_, player())) {
                setState(inVehicle() ? &KenA03::leaveCar : &KenA03::arrivedAtDeal);   // (and on with the rest)
            } else {
                script::WhenEnters(*g_, player(), dealArea_, call([this] { checkIfInCar(); }));
                hud().DisplayObjective(0x546);
            }
        }
        if (dealer().alive()) {
            dealer().showBlip();
            if (dealer_ == 1) dealers_[1].blipToLongRange();
            watchDealer();
        }
        if (!dealer_) g_->safehouses.setLeaveCallback(call([this] { playerExitingSafehouse(); }));
    }
    void checkIfInCar() { setState(inVehicle() ? &KenA03::leaveCar : &KenA03::arrivedAtDeal); }   // CheckIfInCar
    void leaveCar() {   // LeaveCar
        hud().ClearHelp();
        hud().DisplayObjective(0x54C);
        watchDealer();
        dealArea(0x8000);
        script::WhenLeaves(*g_, player(), dealArea_, to(&KenA03::goToDeal));
        when([this] { return !inVehicle(); }, [this] { setState(&KenA03::arrivedAtDeal); });   // Ped::WhenExitsVehicle
    }
    void arrivedAtDeal() {   // ArrivedAtDeal: the help box to touch starts the trade
        hud().DeleteQueue();
        g_->hudText.deleteCurrentObjective();
        g_->hudText.displayHelp(g_->mainText(0x164), 0xF0, true, true, callback([this] { setState(&KenA03::startTrade); }));
        wait(0xD2, [this] { hud().DisplayObjective(dealer_ ? 0x547 : 0x544); });   // DisplayTradeGodText
        watchDealer();
        dealArea(0x8000);
        script::WhenLeaves(*g_, player(), dealArea_, to(&KenA03::goToDeal));
        when([this] { return inVehicle(); }, [this] { setState(&KenA03::leaveCar); });   // Ped::WhenEntersVehicle
    }

    void startTrade() {   // StartTrade
        hud().ClearHelp();
        help_.stop();
        const int money = script::ScriptPlayer{*g_}.GetMoney();
        if (dealer_ == 1 && money <= 4) { setState(&KenA03::waitBeforeNoMoneyFail); return; }
        script::ScriptPlayer{*g_}.SetIgnoredBy(true, true);
        if (dealer_ && dealer().index == 1) {
            g_->trade.clearTrades();
            g_->trade.addTrade(0x452, money > 0x18 ? 5 : 1, 5);
        }
        g_->trade.setActivePdaTutorial(dealer_ ? 0xA : 9);
        const auto done = callback([this] { checkWhetherTradingDone(); });
        if (dealer_) g_->trade.startTrading(*g_, done, 0x3F9, 1, 0, 0);
        else g_->trade.startTrading(*g_, done, 0x409, 2, 0, 0);
    }
    void checkWhetherTradingDone() {   // CheckWhetherTradingDone: all of his acid sold, or all of the coke bought
        g_->trade.setActivePdaTutorial(3);
        hud().ClearHelp();
        uint32_t left = 0;
        if (dealer_) g_->trade.getTrade(0x452, &left, nullptr);
        else left = carried(0x44E);
        if (!left) { setState(dealer_ ? &KenA03::doMidtro2 : &KenA03::doMidtro1); return; }
        const script::CameraImpl camera = script::GetCamera(*g_);
        if (camera.IsScreenFaded(true, false)) camera.FadeIn(0xF, to(&KenA03::arrivedAtDeal), true, true);
        else setState(&KenA03::arrivedAtDeal);
    }

    void clearForScene() {
        g_->hudText.deleteCurrentObjective();
        hud().DeleteQueue();
        hud().ClearScriptedGPSRoute(true);
        dealer().deleteBlips();
    }
    void doMidtro1() {   // DoMidtro1
        const script::CameraImpl camera = script::GetCamera(*g_);
        if (!camera.IsScreenFaded(true, false)) camera.FadeToBlack(0, true, true);
        clearForScene();
        script::ScriptPlayer{*g_}.SetIgnoredBy(false, false);
        scene(&KenA03::midtro1Begin, &KenA03::midtroFinished);
    }
    void midtroFinished() {   // MidtroFinished
        g_->wanted.setMaxLevel(6);
        dealers_[0].walkAway();
        dealer_ = 1;
        wait(0x96, [this] { setState(&KenA03::showEmail); });
    }
    void showEmail() {   // ShowEmail
        hud().SetPrimaryObjective(0x53B);
        dealer().create(dealer_);
        if (dealer().alive()) dealer().ped.SetProofs(true, true, true, true, true, true, true, true, false);
        g_->emails.send(0x3F9, 0x5CD, 0x56B, 0, true, true, false);
        setState(&KenA03::waitForEmailToBeRead);
    }
    void waitForEmailToBeRead() {   // WaitForEmailToBeRead
        if (g_->emails.hasBeenRead(0x5CD)) {
            g_->hudText.deleteCurrentObjective();
            hud().DeleteQueue();
            hud().ClearHelp();
            wait(0x1E, [this] { emailNowRead(); });
            return;
        }
        if (!toldEmail_) {
            toldEmail_ = true;
            hud().DisplayObjective(0x551);
        }
        if (!emailHelp_ && !hud().IsObjectiveBeingDisplayed() &&
            g_->contextHelp.displayMissionHelpKey(*g_, text(0x550), false, 0x258, true)) {
            emailHelp_ = true;
            wait(0x2EE, [this] { emailHelp_ = false; });   // ResetHelpTextBool
        }
        wait(0xA, [this] { waitForEmailToBeRead(); });
    }
    void emailNowRead() {   // EmailNowRead
        if (dealer().alive()) dealer().ped.SetProofs(false, false, false, false, false, false, false, false, false);
        setState(&KenA03::setupDrugDeal);
    }

    void doMidtro2() {   // DoMidtro2: any vehicle where the two of them will stand goes
        const int32_t him[3] = {2525880, 1779220, 0};
        clearForScene();
        script::ScriptPlayer{*g_}.SetIgnoredBy(false, false);
        for (const int32_t* at : {kDealerPos[1], him}) {
            script::Area area;
            area.SetToCircularArea(*g_, at, 0x5000);
            area.ClearEntities(true, false);
        }
        placePlayer(him);
        if (dealer().alive()) dealer().ped.SetPosition(kDealerPos[1], true);
        dealer().facesPlayer = false;
        scene(&KenA03::midtro2Begin, &KenA03::endMidtro2);
    }
    void endMidtro2() {   // EndMidtro2
        dealer().cleanup();
        hud().SetPrimaryObjective(0x53A);
        if (script::ScriptPlayer{*g_}.GetWantedLevel() <= 1) g_->wanted.scriptSetLevel(2, true, true, true);
        setState(&KenA03::gotoSafehouse);
    }

    void gotoSafehouse() {   // GotoSafehouse
        g_->trade.setActivePdaTutorial(1);
        hud().PlotGPSRoute(kRouteHome, false, 0x54E);
        script::World(*g_).SetNearestSafehouseBlipped(true, false);
        helpIn(5, 0xD2);
        waitUntilNearSafehouse();
        wait(0x1E, [this] { hud().DisplayObjective(0x542); });   // WaitBeforeGivingObjective
        houseArea_.SetToCircularArea(*g_, kSafehouse, 0x28000);
        script::WhenEnters(*g_, player(), houseArea_, to(&KenA03::nearSafehouseAtEnd));
    }
    void nearSafehouseAtEnd() {   // NearSafehouseAtEnd
        help_.stop();
        hud().ClearScriptedGPSRoute(true);
        setState(&KenA03::enterSafehouse);
    }
    void enterSafehouse() {   // EnterSafehouse
        hud().DisplayObjective(0x548);
        g_->safehouses.setLeaveCallback(call([this] { playerExitingSafehouseAtEnd(); }));
    }
    void playerExitingSafehouseAtEnd() {   // PlayerExitingSafehouseAtEnd
        controls(false);
        g_->wanted.scriptSetLevel(0, false, true, true);
        g_->hudText.deleteCurrentObjective();
        g_->contextHelp.clearHelp(*g_);
        wait(0x3C, [this] {   // CheckPlayerHasStashedTheDrugs
            controls(true);
            hud().ClearHelp();
            g_->hudText.deleteCurrentObjective();
            setState(carried(0x452) ? &KenA03::enterSafehouse : &KenA03::passed);
        });
    }

    // ---- the ends ----
    void clearHud() {
        hud().ClearHelp();
        hud().DeleteQueue();
        g_->hudText.deleteCurrentObjective();
        help_.stop();
        hud().ClearScriptedGPSRoute(true);
        for (Dealer& d : dealers_) d.cleanup();
    }
    void failWith(Reason reason) {
        if (g_->deathArrestExecuted() || reason_) return;
        reason_ = reason;
        setState(&KenA03::failed);
    }
    void waitBeforeDealerDead() {   // WaitBeforeDealerDead, DealerDead
        clearHud();
        wait(0x1E, [this] { failWith(kDealerDead); });
    }
    void waitBeforeDealerAttacked() {   // WaitBeforeDealerAttacked, DealerAttacked
        const Reason reason = dealer().alive() ? kDealerAttacked : kDealerDead;
        wait(0x1E, [this, reason] { failWith(reason); });
        clearHud();
    }
    void waitBeforeNoMoneyFail() {   // WaitBeforeNoMoneyFail, NoMoneyFail
        clearHud();
        wait(0x1E, [this] { failWith(kNoMoney); });
    }
    void cleanup() {   // Cleanup
        g_->emails.remove(0x3F9, 0x5CD, 0x56B);
        g_->trade.setActivePdaTutorial(3);
        clearHud();
        g_->trade.clearTrades();
        for (uint32_t drug : {0x448, 0x44E, 0x452}) g_->trade.removePlayerInventory(drug, 0x32);
        ignore_.stop();
        script::ScriptPlayer{*g_}.SetIgnoredBy(false, false);
        for (Cop& c : cops_) c.cleanup();   // cMidtro2::PoliceCleanup
        script::World(*g_).SetAmbientCopPercentageMultiplier(0x64);
    }
    void failed() {   // Failed
        cancelAll();
        cleanup();
        switch (reason_) {
        case kNoReason: missionFailed(*g_); break;
        case kDealerDead: missionFailed(*g_, text(0x54D), 3); break;
        case kDealerAttacked: missionFailed(*g_, text(0x54F), 3); break;
        case kNoMoney:
            g_->hudText.displayWinLose(g_->mainText(0x5C), std::u16string(1, (char16_t)0xFF03) + g_->mainText(0x3F2), 3, 0x5A,
                                       true, true, false);
            missionFailed(*g_, {}, 4);
            break;
        }
    }
    void passed() {   // Passed
        cleanup();
        if (!g_->deathArrestExecuted()) missionPassed(*g_);
    }
};
}   // namespace

std::unique_ptr<Mission> Mission_Create_kena03() { return std::make_unique<KenA03>(); }
