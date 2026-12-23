// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// JAO_A01 (jaoa01::cJAO_A01), the first mission of the contact 0x3A5: a car is followed to where its driver leaves it,
// stolen, taken to the contact's garage before a deadline, sabotaged there (enginesabotage.h) and brought back, with the
// wheel jerking in his hands, to where it stood.
#include "game.h"
#include "script/cutscenebookend.h"
#include "script/ped.h"
#include "script/playerresprays.h"
#include "script/pursuit.h"
#include "script/scriptclock.h"
#include "script/vehicle.h"
#include "script/world.h"
#include <cmath>

namespace {
constexpr int32_t kGarage[3] = {348692, 594329, 0};        // in the mission garage
constexpr int32_t kGarageDoor[3] = {347873, 591380, 0};
constexpr int32_t kGarageFront[3] = {347668, 573890, 0};
constexpr int32_t kOutside[3] = {347873, 570900, 0};       // in front of it, when the time is up
constexpr int32_t kBack[3] = {302243, -3696476, 0};        // where the car is to be brought back to
constexpr int kPoints = 0x26;

void run(const CallBack& cb) {   // the target's OnEvent, at once (the callback may replace the one it is)
    if (!cb.valid()) return;
    const auto fn = cb.fn;
    fn();
}

int32_t distance(Game& g, const int32_t to[3]) {   // three dimensions, cut to a whole Q12
    int32_t from[3];
    script::EntityRef::player().position(g, from);
    int64_t sum = 0;
    for (int k = 0; k < 3; ++k) {
        const int64_t d = (int32_t)((uint32_t)from[k] - (uint32_t)to[k]);
        sum += d * d;
    }
    return (int32_t)(uint32_t)std::sqrt((double)(uint64_t)sum);
}

bool black(Game& g) { return script::GetCamera(g).IsScreenFaded(true, false); }

void setBehindPlayer(Game& g) {   // CameraImpl::SetBehindPlayer(0) (in a car, its own camera comes round behind it)
    g.seqCamera.active = false;
    g.camera.reset(g.player.pos, g.player.heading());
}

// jaoa01::cMissionTargetVehicle: the car, the man who drives it, and its blip
class TargetCar : public script::Process {
public:
    script::Vehicle car;              // +0xE8
    script::Ped ped;                  // +0x170
    CallBack reachedEnd, lost, spotted;   // +0x140, +0x150, +0x160
    CallBack tooDamaged;                  // +0x118

    void tick() { if (g_) poll(); }
    bool alive() const { return car.IsValid() && car.IsAlive(); }
    bool usable() const { return alive() && car.IsSensibleForAIToUse(); }

    void createCar(Game& g, const script::VehicleType& type) {   // cMissionTargetVehicle::CreateCar
        g_ = &g;
        car = script::CreateVehicle(g, type, 1, 0);
        car.SetColour(0x17);
        const int32_t at[3] = {2126970, -1711144, 0};
        car.SetPosition(at, true, false);
        car.SetHeading(0xAF);
        car.SetPlayerDamageStatus(1);
        index_ = 1;
        setState([] {});
    }
    void createPedInCar() {   // cMissionTargetVehicle::CreatePedInCar
        if (!alive()) return;
        ped = script::Ped::Of(*g_, script::CreatePedInVehicle(*g_, 1, car, 0));
        ped.SetMale(true);
        car.SetDoorsLocked(true);
    }
    void createYellowBlip() { createBlip(7, false, 0x54A); }   // cMissionTargetVehicle::CreateYellowBlip
    void createBlueBlip() { createBlip(9, true, 0x54C); }      // cMissionTargetVehicle::CreateBlueBlip
    void deleteBlip() {   // cMissionTargetVehicle::DeleteBlip
        if (!blip_.IsValid()) return;
        blip_.Delete();
        script::HUD(*g_).ClearScriptedGPSRoute(true);
    }
    void whenReachedEnd(const CallBack& cb) {   // cMissionTargetVehicle::WhenReachedEnd; it sets off in a second
        reachedEnd = cb;
        wait(0x1E, [this] {                     // SetStateToFollowRoute
            setRoutePositions();
            setState([this] { followRoute(); });
        });
    }
    void rest() { stop(); }                                               // cScriptProcessBase::Stop, from the mission
    void messWithControls() { setState([this] { controlsMessedWith(); }); }
    void cleanup(bool gone) {   // cMissionTargetVehicle::Cleanup: gone, he and the car are taken out of the world
        if (!g_) return;
        stop();
        deleteBlip();
        if (gone) { if (ped.IsValid()) ped.Delete(false); } else ped.Release();
        if (!car.IsValid()) return;
        if (gone) { car.Delete(false); return; }
        if (!hasPlayer()) car.SetWandering(0x21, 0x1000);
        car.SetHotWireMode(0);
        car.Release();
    }
    bool hasPlayer() const {   // Ped::GetVehicle on the player, and Entity::operator==
        return car.IsValid() && g_->playerCar >= 0 && g_->cars[(size_t)g_->playerCar].uid == car.uid();
    }

protected:
    void setDefaultCallbacks() override {   // cMissionTargetVehicle::SetDefaultCallbacks
        if (!alive()) return;
        car.WhenDead(process().call([this] { deleteBlip(); }));
        car.WhenInWater(process().call([this] { deleteBlip(); }));
        car.WhenSetOnFire(process().call([this] {   // cMissionTargetVehicle::CarOnFire
            deleteBlip();
            g_->hudText.deleteCurrentObjective();
        }));
    }

private:
    void createBlip(int palette, bool keepRoute, unsigned text) {
        if (blip_.IsValid() || !alive()) return;
        const script::HUDImpl hud = script::HUD(*g_);
        const script::EntityRef ref = script::EntityRef::vehicle(car.uid());
        blip_ = hud.AddBlip(ref, script::kRadarOnly, script::kLongRange);
        hud.ChangeBlipStyle(blip_, palette, 0, 0x1000, false);
        int32_t at[3];
        car.GetPosition(at);
        hud.PlotGPSRoute(at, keepRoute, text);
    }

    // cMissionTargetVehicle::SetRoutePositions: a player who waits east of the car sends it off the other way round
    void setRoutePositions() {
        static constexpr int32_t kRoute[kPoints][2] = {
            {2132418, -1754439}, {2209955, -1753006}, {2238218, -1785282}, {2245304, -1824931}, {2246205, -2000035},
            {2244239, -2117222}, {2227732, -2153963}, {2195824, -2161704}, {2007531, -2161418}, {1846067, -2160353},
            {1636597, -2162974}, {1434542, -2160435}, {1207951, -2160148}, {1031618, -2161172}, {801996, -2161008},
            {719585, -2265128}, {717414, -2369740}, {691978, -2399027}, {645365, -2405744}, {543334, -2409308},
            {393666, -2410086}, {190136, -2408816}, {1474, -2409431}, {-31211, -2426306}, {-47022, -2464194},
            {-50176, -2572451}, {-46653, -2685050}, {-32071, -2726993}, {10240, -2750709}, {30638, -2793922},
            {30228, -3003883}, {28712, -3287654}, {31621, -3602104}, {49192, -3636428}, {88350, -3656294},
            {236134, -3653632}, {279715, -3655680}, {302243, -3696476}};
        static constexpr int16_t kFacing[kPoints] = {
            110, 125, 180, 180, 180, 205, 270, 270, 270, 270, 270, 270, 270, 270, 235, 180, 205, -100, 270,
            270, 270, 270, 250, 205, 180, 180, 160, 135, 135, 180, 180, 180, 160, 110, 90, 90, 145, 180};
        static constexpr int32_t kOther[10][2] = {
            {2105712, -1752432}, {1966284, -1752432}, {1934458, -1772789}, {1917173, -1811210}, {1914388, -1945354},
            {1914429, -2111938}, {1900912, -2147532}, {1868800, -2158632}, {1795850, -2160762}, {1734942, -2159575}};
        static constexpr int16_t kOtherFacing[10] = {-90, -110, -160, 180, 180, -170, -105, -90, -90, -90};
        int32_t at[3];
        script::EntityRef::player().position(*g_, at);
        const bool other = at[0] >= 0x20747B;
        for (int i = 0; i < kPoints; ++i) {
            const bool o = other && i < 10;
            route_[i][0] = o ? kOther[i][0] : kRoute[i][0];
            route_[i][1] = o ? kOther[i][1] : kRoute[i][1];
            route_[i][2] = 0;
            facing_[i] = o ? kOtherFacing[i] : kFacing[i];
        }
    }

    void followRoute() {   // cMissionTargetVehicle::FollowRoute
        if (!alive()) return;
        const script::EntityRef ref = script::EntityRef::vehicle(car.uid());
        area_.SetToCircularArea(*g_, route_[index_], 0x5000);
        if (area_.Contains(*g_, ref)) { updateRoute(); return; }
        car.SetGoTo(route_[index_], true, false, 0x20000021, 0x28000, 0x1000);
        script::WhenEnters(*g_, ref, area_, process().call([this] { updateRoute(); }));
        listen([this] { return stuck(); }, [this] { setState([this] { carStuck(); }); });   // Entity::WhenStuck
        setCarSpeed();
    }
    void updateRoute() {   // cMissionTargetVehicle::UpdateRoute
        if (++index_ == kPoints) setState([this] { pedExitCar(); });
        else setState([this] { followRoute(); });
    }
    bool stuck() const {   // (the car's own count while it goes to a point, the traffic's otherwise)
        const auto it = g_->carGoTos.find(car.uid());
        return it != g_->carGoTos.end() ? it->second.carState().stuck.stuck : g_->traffic.stuck(car.uid());
    }

    // cMissionTargetVehicle::SetCarSpeed: lost beyond 225 units, spotted within 8; it waits for a player who falls
    // behind, on foot, and at some corners
    void setCarSpeed() {
        if (!alive()) return;
        int32_t at[3];
        car.GetPosition(at);
        const int32_t d = distance(*g_, at);
        if (d > 0x19000 + 0xC8000) { run(lost); return; }
        if (d < 0x8000) { run(spotted); return; }
        if ((uint32_t)d > 0x19000 + 0x7D000) {
            car.SetSpeed(0xF);
            script::HUD(*g_).DisplayObjective(0x541, 0x3C);
        } else if ((uint32_t)d < 0x19000) {
            script::HUD(*g_).DisplayObjective(0x542, 0x3C);
        } else {
            const bool slow = g_->playerCar < 0 || (index_ <= 0x24 && (0x16018600CCull >> index_ & 1)) || index_ == 0x25;
            car.SetSpeed(slow ? 0xF : 0x1E);
        }
        wait(5, [this] { setCarSpeed(); });
    }

    void carStuck() {   // cMissionTargetVehicle::CarStuck
        if (black(*g_)) respotCar();
        else script::GetCamera(*g_).FadeToBlack(0xF, process().call([this] { respotCar(); }), false, true);
    }
    void respotCar() {   // cMissionTargetVehicle::RespotCar: at the point it was going to
        if (alive()) {
            car.SetStop(false);
            car.SetPosition(route_[index_], false, false);
            car.SetHeading(facing_[index_]);
        }
        if (black(*g_)) script::GetCamera(*g_).FadeIn(0xF, process().call([this] { updateRoute(); }), false, true);
        else updateRoute();
    }

    void pedExitCar() {   // cMissionTargetVehicle::PedExitCar
        if (!alive()) return;
        car.SetStop(false);
        car.SetHotWireMode(3);
        car.SetDoorsLocked(false);
        ped.SetExitVehicle(true, false, true);
        listen([this] { return ped.IsValid() && !ped.GetVehicle(); },   // Ped::WhenExitsVehicle
               [this] { setState([this] { pedSetWandering(); }); });
    }
    void pedSetWandering() {   // cMissionTargetVehicle::PedSetWandering
        run(reachedEnd);
        if (alive()) car.SetPlayerDamageStatus(0);
        if (!ped.IsValid() || !ped.IsAlive()) return;
        index_ = 0;
        ped.SetRunning(true);
        ped.SetDamageTakenMultiplier(0xA);
        setState([this] { pedFollowRoute(); });
    }
    // From cMissionTargetVehicle::PedFollowRoute: he runs for a house and is gone
    void pedFollowRoute() {
        static constexpr int32_t kWay[3][3] = {{341237, -3675258, 0}, {439214, -3676160, 0}, {439664, -3699056, 0}};
        if (!ped.IsValid() || !ped.IsAlive()) return;
        area_.SetToCircularArea(*g_, kWay[index_], 0x2000);
        if (area_.Contains(*g_, ped)) { pedUpdateRoute(); return; }
        ped.SetGoTo(kWay[index_], 0);
        script::WhenEnters(*g_, ped, area_, process().call([this] { pedUpdateRoute(); }));
        const auto seen = [this] {   // cMissionTargetVehicle::PlayerSpotted
            run(spotted);
            setState([] {});
        };
        ped.WhenDamaged(process().call(seen));
        ped.WhenDead(process().call(seen));
        script::WhenEntersVicinityOf(*g_, ped, script::EntityRef::player(), 0x8000, process().call(seen));
    }
    // From cMissionTargetVehicle::PedUpdateRoute.
    // Not ported: Entity::Set(1) at the second point (the port's peds have no script collision flag, so he does not
    // pass through what stands between him and the last point)
    void pedUpdateRoute() {
        if (++index_ == 3) setState([this] { if (ped.IsValid()) ped.Delete(false); });   // DeletePed
        else setState([this] { pedFollowRoute(); });
    }

    // cMissionTargetVehicle::MessWithControls: three or four seconds, and the sabotaged car pulls to a side
    void controlsMessedWith() {
        if (!usable()) return;
        car.WhenDamaged(process().call([this] { checkDamage(); }));
        if (hasPlayer()) wait(script::RandomInt(0x5A, 0x78), [this] { doStuff(); });
        else wait(0x1E, [this] { messWithControls(); });   // cMissionTargetVehicle::StartMessingWithControls
    }
    void doStuff() {   // cMissionTargetVehicle::DoStuff
        if (!usable()) return;
        if (car.GetSpeed() > 4 << 12) {
            const int side = script::RandomInt(1, 4), frames = script::RandomInt(0xD, 0x10);
            // Vehicle::SetTempAction, on whoever drives it: the player too
            if (::Vehicle* c = car.get(); c && c->seatUser[0] != -1)
                g_->setTempAction(*c, side > 2 ? DirectVehicleControl::HandbrakeRight : DirectVehicleControl::HandbrakeLeft,
                                  (uint32_t)frames);
        }
        messWithControls();
    }
    void checkDamage() {   // cMissionTargetVehicle::CheckDamage
        if (!usable()) return;
        const int health = car.GetHealth();
        if (health < 0x8D) {
            stop();
            run(tooDamaged);
            return;
        }
        if (!warned_ && health <= 0xDB) {
            script::HUD(*g_).DisplayObjective(0x543, 0xD2, false);
            warned_ = true;
        }
        messWithControls();
    }

    bool warned_ = false;          // +0x110
    script::Marker blip_;          // +0xF8
    script::Area area_;            // +0x128
    int index_ = 0;                // +0x138
    int32_t route_[kPoints][3]{};  // +0x180
    int facing_[kPoints]{};        // +0x348
};

// jaoa01::cIntro: the contact's cutscene, during which the player comes out of his door
class Intro : public script::Process {
public:
    std::function<void()> done;   // +0x330
    void tick(Game& g) { poll(); door_.tick(g); }
    void begin(Game& g) {   // cIntro::Begin
        g_ = &g;
        setState([this] { start(); });
    }
private:
    void start() {
        script::StartCutscene(*g_, true, 0);
        g_->radio.playPauseStream(0x1A, false);   // SetSceneMusicAndStart
        const bool alive = !g_->player.dead;
        if (alive) {
            g_->scriptWalk.on = false;            // Ped::ClearAllOrders
            const int32_t at[3] = {314040, 607477, 0};
            std::copy(at, at + 3, g_->player.pos);
        }
        if (script::GetCamera(*g_).GetScreenBrightNess() > 0xF) {
            if (alive) g_->player.setHeading((int16_t)(0xB4 * 0xB6));
            playSequence();
            return;
        }
        if (alive) {
            g_->player.setHeading(0);
            setBehindPlayer(*g_);
        }
        script::GetCamera(*g_).FadeIn(0xF, process().call([this] { playSequence(); }), false, true);
    }
    void playSequence() {   // cIntro::ReadyToPlaySequence
        Sequence* s = g_->startSequence("CSS_JAO_A01_Intro.seq");
        if (!s) { wait(1, [this] { end(); }); return; }   // (no such file: straight on)
        s->setCallback(0, process().callback([this] { walkOut(); }));
        s->setCallback(Sequence::kEnded, process().callback([this] { end(); }));
        s->setCallback(Sequence::kSkipped, process().callback([this] { end(); }));
    }
    void walkOut() {   // cIntro::WalkOut
        const int32_t at[3] = {313958, 593920, 0};
        door_.start(*g_, at, 0xB4, DoorHandler::kLeave, nullptr, true);
    }
    void end() {   // cIntro::End
        stop();
        g_->radio.stopPauseStream();   // cSequence::Stop's, right after its callback
        script::EndCutscene(*g_, 0, false);
        if (done) done();
    }
    DoorHandler door_;   // +0x340
};

// jaoa01::cOutro: he runs off while a truck comes for the car, hooks it up behind the fade and drives away with it
class Outro : public script::Process {
public:
    std::function<void()> cleanUp, done;   // +0x390, +0x3A0

    // cOutro::Start: the vehicle type of the car (+0x350) and of the truck (+0x348)
    void start(Game& g, const script::VehicleType& target, const script::VehicleType& truck) {
        g_ = &g;
        targetType_ = target;
        truckType_ = truck;
        running_ = true;
        setState([this] { begin(); });
    }
    void tick() {
        if (!running_) return;
        // (he is told to walk while still in a car: iAITask::ClearedVehicle has him get out first)
        if (walks_ && g_->playerCar >= 0 && g_->task.op == Game::CarTask::None) g_->startExit();
        poll();
    }
    void drop() {   // the mission ends in the middle of it: nothing more comes of it
        if (!running_) return;
        running_ = walks_ = false;
        stop();
        events_.stop();
        g_->cutsceneBookend.Stop();
        g_->scriptWalk.on = false;
        letGo();                               // (its handles go with it)
    }

private:
    // cOutro::Begin
    // Not ported: SetCamWrappers and PlaySequence's text 0x533, both for the PDA's top screen
    void begin() {
        script::StartCutscene(*g_, true, 0);
        scene_ = g_->loadSequence("CSS_JAO_A01_Outro.seq");
        if (!scene_) { wait(1, [this] { setState([this] { end(); }); }); return; }   // (no such file: straight on)
        scene_->setCallback(0, events_.callback([this] { startTruck(); }));
        scene_->setCallback(1, events_.callback([this] { fadeForAttach(); }));
        const auto over = [this] { setState([this] { end(); }); };   // cOutro::SequenceEnd
        scene_->setCallback(Sequence::kEnded, events_.callback(over));
        scene_->setCallback(Sequence::kSkipped, events_.callback(over));
        scene_->setCallback(Sequence::kSkippedWithB, events_.callback([this] { skippedEnd(); }));
        readyToPlaySequence();
    }
    void readyToPlaySequence() {   // cOutro::ReadyToPlaySequence
        static constexpr int32_t kRoad[3] = {361758, -3654840, 0}, kRoadHalf[3] = {233799, 8540, 0};
        static constexpr int32_t kLot[3] = {345784, -3642921, 0}, kLotHalf[3] = {16589, 67440, 0};
        density(0);
        script::CutsceneBookend& bookend = g_->cutsceneBookend;
        bookend.Reset(*g_, scene_);
        bookend.AddArea(kRoad, kRoadHalf);
        bookend.AddArea(kLot, kLotHalf);
        bookend.Start(process().call([this] { playSequenceNow(); }), 0x12C, true, -1, false, false, true);
    }
    void playSequenceNow() {   // From cOutro::PlaySequenceNow
        g_->playSequence(scene_);
        if (!g_->cutsceneBookend.failed()) script::GetCamera(*g_).FadeIn(0xF, false, true);
        g_->scriptWalk.on = walks_ = true;
        g_->scriptWalk.walking = false;
        std::copy(kPlayer, kPlayer + 3, g_->scriptWalk.target);
    }
    bool truckAlive() const { return truck_.IsValid() && truck_.IsAlive(); }
    void driveTo(const int32_t to[3]) { truck_.SetGoTo(to, false, false, 0x21, 0x28000, 0x1000); }
    void driveTo(const int32_t to[3], void (Outro::*there)()) {
        driveTo(to);
        area_.SetToCircularArea(*g_, to, 0x2000);
        script::WhenEnters(*g_, script::EntityRef::vehicle(truck_.uid()), area_, process().call([this, there] { (this->*there)(); }));
    }
    void startTruck() {   // cOutro::StartTruck
        static constexpr int32_t kFrom[3] = {160890, -3655393, 0}, kTo[3] = {290447, -3655802, 0};
        truck_ = script::CreateVehicle(*g_, truckType_, 1, 0);
        truck_.SetPosition(kFrom, false, false);
        truck_.SetHeading(0x5A);
        driver_ = script::Ped::Of(*g_, script::CreatePedInVehicle(*g_, 1, truck_, 0));
        truck_.SetSpeed(0xF);
        driveTo(kTo, &Outro::continueTruck);
    }
    void continueTruck() {   // cOutro::ContinueTruck
        stop();
        if (truckAlive()) driveTo(kCar, &Outro::stopTruck);
    }
    void stopTruck() {   // cOutro::StopTruck
        stop();
        if (truckAlive()) truck_.SetStop(false);
    }
    void fadeForAttach() {   // cOutro::FadeForAttach
        if (black(*g_)) setupAttach();
        else script::GetCamera(*g_).FadeToBlack(0xF, process().call([this] { setupAttach(); }), true, true);
    }
    void setupAttach() {   // cOutro::SetupAttach
        stop();
        cleanUp();
        placePlayer();
        if (truckAlive()) {
            static constexpr int32_t kBehind[3] = {0, -12288, 0x1800};
            truck_.SetPosition(kCar, false, false);
            truck_.SetHeading(0x6E);
            towed_ = script::CreateVehicle(*g_, targetType_, 1, 0);
            towed_.SetHeading(truck_.GetHeading());
            towed_.Attach(truck_, kBehind);
        }
        wait(0xF, [this] { fadeBackIn(); });
    }
    void placePlayer() {   // Ped::SetPosition(.., true) and Ped::SetHeading on him, on foot
        if (g_->playerCar >= 0) return;
        std::copy(kPlayer, kPlayer + 3, g_->player.pos);
        std::fill(g_->player.vel, g_->player.vel + 3, 0);
        g_->player.placeOnGround(&g_->collision);
        g_->player.setHeading((int16_t)(0xB4 * 0xB6));
    }
    void fadeBackIn() {   // cOutro::FadeBackIn
        if (black(*g_)) script::GetCamera(*g_).FadeIn(0xF, process().call([this] { truckLeave(); }), true, true);
        else truckLeave();
    }
    void truckLeave() {   // cOutro::TruckLeave
        static constexpr int32_t kOut[3] = {405831, -3655311, 0};
        stop();
        if (truckAlive()) driveTo(kOut, &Outro::endTruckRoute);
    }
    void endTruckRoute() {   // cOutro::EndTruckRoute
        static constexpr int32_t kAway[3] = {573440, -3655680, 0};
        stop();
        if (truckAlive()) driveTo(kAway);
    }
    void end() {   // cOutro::End
        stop();
        cleanup();
        script::EndCutscene(*g_, 0, false);
        finish();
    }
    // Not ported: cScriptSequenceBase::SetWaitTimeAfterSequence, 0x46 here (the port's sequence stops without a wait)
    void skippedEnd() {   // From cOutro::SkippedEnd
        stop();
        g_->globalFader.init(*g_, process().callback([this] { skippedSetup(); }), process().callback([this] { skippedFinish(); }),
                             true, false, 0xF);
    }
    void skippedSetup() {   // cOutro::SkippedSetup
        g_->scriptWalk.on = walks_ = false;   // Ped::ClearAllOrders
        script::ScriptPlayer{*g_}.WarpToPosition(kPlayer);
        g_->player.setHeading((int16_t)(0xB4 * 0xB6));
        cleanup();
    }
    void skippedFinish() {   // cOutro::SkippedFinish
        stop();
        script::EndCutscene(*g_, 0, true);
        setBehindPlayer(*g_);
        finish();
    }
    void finish() {
        running_ = walks_ = false;
        done();
    }
    void cleanup() {   // cOutro::Cleanup
        cleanUp();
        letGo();
        density(0x64);
    }
    void letGo() {
        if (towed_.IsValid()) {
            if (towed_.IsAttached()) towed_.Detach();
            towed_.Delete(false);
        }
        if (driver_.IsValid()) driver_.Delete(false);
        if (truck_.IsValid()) truck_.Delete(false);
    }
    void density(int percent) {
        script::World(*g_).SetPedDensity(percent);
        script::World(*g_).SetCarDensity(percent);
    }

    static constexpr int32_t kPlayer[3] = {348651, -3589734, 0};   // where he runs to
    static constexpr int32_t kCar[3] = {322887, -3680952, 0};      // and the truck comes to
    script::VehicleType truckType_, targetType_;   // +0x348, +0x350
    script::Ped driver_;                           // +0x338
    script::Vehicle truck_, towed_;                // +0x358, +0x368
    script::Area area_;                            // +0x378
    std::shared_ptr<Sequence> scene_;              // +0x388
    ScriptProcess events_;                         // +0x48, the sequence's callbacks: Stop leaves them
    bool running_ = false, walks_ = false;
};

// jaoa01::cJAO_A01
class Script : public script::Process {
public:
    enum Reason { kNone, kCarDead, kCarLost, kSpotted, kOutOfTime, kTooDamaged };   // +0xEF4
    std::function<void(int text, int message)> fail;                   // WorldImpl::MissionFinished(false, ..)
    std::function<void()> pass;                                        // WorldImpl::MissionFinished(true, ..)
    bool atGarage = false;                                             // PC extra: testScene

    // From cJAO_A01::Init
    void init(Game& g) {
        g_ = &g;
        target_.Load(g, 0x1C);
        truck_.Load(g, 0x1A);   // (the outro's, kept loaded as the original does)
        parkedType_.Load(g, 0x53);
        script::World(g).SetGaragesFree(true, false);
        intro_.done = [this] { setState([this] { introCutsceneDone(); }); };
        outro_.cleanUp = [this] { car_.cleanup(true); };   // cJAO_A01::OutroCleanUp
        outro_.done = [this] { wait(0x3C, [this] { setState([this] { passed(); }); }); };   // cJAO_A01::EndOutro, cJAO_A01::SetStateToPassed
        if (atGarage) { wait(1, [this] { setState([this] { startAtGarage(); }); }); return; }
        wait(1, [this] { setState([this] { intro_.begin(*g_); }); });   // WhenResourcesLoaded -> ResourcesLoaded
    }
    void tick() {
        const uint32_t now = g_->playerCar >= 0 ? g_->cars[(size_t)g_->playerCar].uid : 0;
        entered_ = now && now != wasIn_;
        exited_ = wasIn_ && !now;
        wasIn_ = now;
        resprays_.tick(*g_);
        clock_.tick();
        poll();
        intro_.tick(*g_);
        outro_.tick();
        car_.tick();
    }

protected:
    void setDefaultCallbacks() override {   // cJAO_A01::SetDefaultCallbacks
        if (g_->player.dead) {
            // (only before the death watcher has started; the state Failed would come back here for ever)
            if (!g_->deathArrestExecuted() && !failing_) failed();
            return;
        }
        listen([this] { return g_->player.dead; }, [this] { failed(); }, 3);
        listen([this] { return g_->arrested(); }, [this] { failed(); });
        if (reason_ != kNone) return;
        resprays_.when(*g_, process().call([this] { carHasBeenResprayed(); }));
        if (clockRuns_) clock_.SetCallBack(process().call([this] { outOfTime(); }));
        if (!car_.car.IsValid()) return;
        car_.car.WhenDead(process().call([this] { failFor(kCarDead); }));
        car_.car.WhenInWater(process().call([this] { failFor(kCarDead); }));
    }

private:
    script::HUDImpl hud() const { return script::HUD(*g_); }
    script::EntityRef carRef() const { return script::EntityRef::vehicle(car_.car.uid()); }
    bool carUsable() const { return car_.usable(); }
    ::Vehicle* playersVehicle() const { return g_->playerCar >= 0 ? &g_->cars[(size_t)g_->playerCar] : nullptr; }
    CallBack whenSpotted() { return process().call([this] { failFor(kSpotted); }); }
    CallBack whenLost() { return process().call([this] { failFor(kCarLost); }); }

    // Not ported: HUDImpl::SetPrimaryObjective, 0x534 here and 0x535 with the deadline (the mission brief's line; the
    // port has no brief)
    void startAtGarage() {   // PC extra (testScene): in the stolen car, in front of Chan's garage
        car_.createCar(*g_, target_);
        car_.car.SetPosition(kGarageFront, true, false);
        script::ScriptPlayer{*g_}.WarpIntoVehicle(car_.car.uid(), 0);
        g_->world.loadAllNow(kGarageFront[0] / 4096.f, kGarageFront[1] / 4096.f);
        clockRuns_ = hotwired_ = true;
        clock_.Init(*g_, 0x2C00);
        clock_.Start(process().call([this] { outOfTime(); }));
        takeCarToChan();
    }
    void introCutsceneDone() {   // From cJAO_A01::IntroCutsceneDone
        const int32_t at[3] = {392929, 617635, 0};
        parkedArea_.SetToCircularArea(*g_, at, 0x5000);
        if (!anyVehicleIn(parkedArea_)) {
            parked_ = script::CreateVehicle(*g_, parkedType_, 1, 0);
            parked_.SetPosition(at, true, false);
            parked_.SetHeading(4);
        }
        car_.createCar(*g_, target_);
        car_.createPedInCar();
        wait(0x1E, [this] { setState([this] { goToRivalGarage(); }); });
    }
    // WorldImpl::GetAnyVehicleInArea(area, false, true): a living vehicle, a script's too (the port has none that are
    // invisible or fading out, which the original passes over)
    bool anyVehicleIn(const script::Area& area) const {
        for (const ::Vehicle& c : g_->cars) if (!c.dead() && area.Contains(c.pos)) return true;
        return false;
    }

    void goToRivalGarage() {   // cJAO_A01::GoToRivalGarage
        hud().DisplayObjective(0x537);
        car_.createYellowBlip();
        int32_t at[3];
        car_.car.GetPosition(at);
        near_.SetToCircularArea(*g_, at, 0x4B000);
        script::WhenEnters(*g_, script::EntityRef::player(), near_,
                           process().call([this] { setState([this] { followCar(); }); }));
    }
    void followCar() {   // cJAO_A01::FollowCar
        script::World(*g_).SetCarDensity(0x32);
        parked_.Release();
        car_.deleteBlip();
        car_.createBlueBlip();
        car_.whenReachedEnd(process().call([this] { setState([this] { arrivedAtEnd(); }); }));
        car_.lost = whenLost();
        car_.spotted = whenSpotted();
        car_.car.WhenDamaged(whenSpotted());
        hud().DisplayObjective(0x538);
    }
    void arrivedAtEnd() {   // cJAO_A01::ArrivedAtEnd
        int32_t at[3];
        car_.car.GetPosition(at);
        if (distance(*g_, at) < 0x32000) { setStateToStealCar(); return; }
        car_.lost = whenLost();
        car_.spotted = whenSpotted();
        car_.car.WhenDamaged(whenSpotted());
        script::WhenEntersVicinityOf(*g_, script::EntityRef::player(), carRef(), 0x32000,
                                     process().call([this] { setStateToStealCar(); }));
    }
    void setStateToStealCar() {   // From cJAO_A01::SetStateToStealCar
        script::World(*g_).SetCarDensity(100);
        hud().DeleteQueue();
        g_->hudText.deleteCurrentObjective();
        hud().ClearScriptedGPSRoute(true);
        clockRuns_ = true;
        clock_.Init(*g_, 0x2C00);   // two hours and three quarters
        clock_.AddMessage(0x53B, 0x1C00);
        clock_.AddMessage(0x53C, 0x2400);
        clock_.Start(process().call([this] { outOfTime(); }));
        setState([this] { stealCar(); });
    }
    void stealCar() {   // cJAO_A01::StealCar
        if (g_->cutscene) g_->cutscene = g_->scriptCutscene = false;   // CameraImpl::SetCutsceneRunning(false)
        script::World(*g_).SetMissionGarageLocked(kGarage, true);
        car_.createBlueBlip();
        hud().DisplayObjective(0x539, 0x96);
        const uint32_t end = (uint32_t)clock_.end(), part = end & 0xFFF, minutes = (part << 6) - (part << 2);
        const uint32_t whole = minutes >> 12;
        const int tens = (int)((uint64_t)minutes * 0x1999A >> 32), ones = (int)((whole - (whole * 0x1A >> 8) * 10) & 0xFF);
        hud().DisplayObjectiveWithParam(0x53D, {(int)end >> 12, tens, ones}, 0xD2, false);
        listen([this] { return entered_; }, [this] {   // cJAO_A01::EnteredVehicle
            if (car_.hasPlayer()) setState([this] { takeCarToChan(); });
            else setState([this] { stealCar(); });
        });
        car_.spotted = whenSpotted();
    }
    void takeCarToChan() {   // cJAO_A01::TakeCarToChan
        car_.deleteBlip();
        if (!carUsable()) return;
        car_.spotted = whenSpotted();
        front_.SetToCircularArea(*g_, kGarageFront, 0x28000);
        if (front_.Contains(*g_, script::EntityRef::player())) { setState([this] { parkInTheGarage(); }); return; }
        script::WhenEnters(*g_, carRef(), front_, process().call([this] { setState([this] { parkInTheGarage(); }); }));
        whenExits();
        if (hotwired_) { hotwiringComplete(); return; }
        const CallBack cb = process().call([this] { hotwiringComplete(); });   // WhenSucceedsHotwire, WhenFailsHotwire
        g_->onHotwire = [cb](bool) { gEventManager().event(CallBackList(cb)); };
    }
    void hotwiringComplete() {   // cJAO_A01::HotwiringComplete
        hotwired_ = true;
        if (!frontBlip_.IsValid()) {   // cJAO_A01::CreateChanGarageBlip
            frontBlip_ = hud().AddBlip(kGarageFront, script::kMarker3D, script::kLongRange);
            hud().ChangeBlipStyle(frontBlip_, 7, 1, 0x1000, false);
            hud().PlotGPSRoute(kGarageFront, false, 0x54B);
        }
        hud().DisplayObjective(0x540);
    }
    void whenExits() { listen([this] { return exited_; }, [this] { playerExitedVehicle(); }); }   // Ped::WhenExitsVehicle
    void deleteFrontBlip() {
        if (!frontBlip_.IsValid()) return;
        frontBlip_.Delete();
        hud().ClearScriptedGPSRoute(true);
    }
    void playerExitedVehicle() {   // cJAO_A01::PlayerExitedVehicle
        deleteFrontBlip();
        garageMarker_.Delete();
        if (!carUsable()) { setState([] {}); return; }
        hud().DisplayObjective(0x53A);
        setState([this] { stealCar(); });
    }
    void parkInTheGarage() {   // cJAO_A01::ParkInTheGarage
        deleteFrontBlip();
        if (!carUsable()) return;
        script::World(*g_).SetMissionGarageLocked(kGarage, false);
        if (!garageMarker_.IsValid()) garageMarker_ = script::World(*g_).CreateMarkerForMissionGarage(kGarageDoor);
        hud().DisplayObjective(0x536);
        script::WhenLeavesVicinityOf(*g_, carRef(), kGarageFront, 0x2D000, process().call([this] {
            garageMarker_.Delete();   // cJAO_A01::LeftGarageArea
            if (car_.hasPlayer()) setState([this] { takeCarToChan(); });
            else setState([this] { stealCar(); });
        }));
        whenExits();
        wait(5, [this] { setupGarageCallback(); });
    }
    void setupGarageCallback() {   // cJAO_A01::SetupGarageCallback
        const bool set = script::World(*g_).SetMissionGarageCallBack(
            kGarage, process().call([this] { carParkedInGarage(); }), car_.car,
            process().call([this] { carStartedToEnterGarage(); }));
        if (!set) wait(1, [this] { setupGarageCallback(); });
    }
    // From cJAO_A01::CarStartedToEnterGarage.
    // Not ported: CameraImpl::Place (the camera held where it is, looking at him, while the screen goes dark: the port has
    // no camera a script can place)
    void carStartedToEnterGarage() {
        script::StartCutscene(*g_, true, 0);
        script::GetCamera(*g_).FadeToBlack(0xF, true, false);
        hud().DeleteQueue();
        hud().DeleteCurrentObjective();
        garageMarker_.Delete();
    }
    void carParkedInGarage() { setState([this] { playSabotageMiniGame(); }); }   // cJAO_A01::CarParkedInGarage
    void playSabotageMiniGame() {   // cJAO_A01::PlaySabotageMiniGame (its +0xEC8, back in cJAO_A01::CarReversedOut, is never read)
        script::ScriptPlayer{*g_}.SetWantedLevel(0, false, true, true);
        if (car_.alive()) car_.car.SetHealth(0xFF);
        script::ScriptPlayer{*g_}.SetEngineSabotageStart(process().call([this] {   // cJAO_A01::SetStateToMiniGameCompleted
            setState([this] { miniGameCompleted(); });
        }));
    }
    // cJAO_A01::MiniGameCompleted: the car is turned to the door and driven out, forwards or backwards. If it is not outside
    // in two seconds it is put there
    void miniGameCompleted() {
        static constexpr int32_t kInside[3] = {347873, 611860, 0};
        static constexpr int32_t kDrive[3] = {351190, 559574, 0}, kDriveHalf[3] = {28917, 21278, 0};
        if (g_->engineSabotage.active()) g_->closeMiniGamesAndLoadHud();
        script::World(*g_).SetGarageOpenForCutscene(kGarage, true);
        ::Vehicle* c = playersVehicle();
        if (!c) return;
        c->setPosition(kInside, false);
        script::Vehicle his(*g_, *c);
        const int heading = his.GetHeading();
        const bool forwards = heading > 0x5A && heading <= 0x10D;
        his.SetHeading(forwards ? 0xB4 : 0);
        g_->setTempAction(*c, forwards ? DirectVehicleControl::Forward : DirectVehicleControl::Reverse, 0xA);
        near_.SetToRectangularArea(*g_, kDrive, kDriveHalf);   // (+0xEE0)
        script::WhenEnters(*g_, script::EntityRef::vehicle(c->uid), near_, process().call([this] { carReversedOut(); }));
        his.Release();
        wait(0x3C, [this] { fadeOutToRespot(); });
    }
    void fadeOutToRespot() {   // cJAO_A01::FadeOutToRespot
        stop();
        if (::Vehicle* c = playersVehicle()) g_->setStop(*c, false);
        script::StartCutscene(*g_, false, 0);
        if (black(*g_)) respotOutsideGarage();
        else script::GetCamera(*g_).FadeToBlack(0xF, process().call([this] { respotOutsideGarage(); }), true, true);
    }
    void respotOutsideGarage() {   // cJAO_A01::RespotOutsideGarage
        respotted_ = true;
        if (!playersVehicle() && carUsable()) script::ScriptPlayer{*g_}.WarpIntoVehicle(car_.car.uid(), 0);
        if (::Vehicle* c = playersVehicle()) {   // Ped::SetPosition, Ped::SetHeading: his vehicle's
            c->moveTo(kOutside);
            c->setHeading(0);
        } else {
            std::copy(kOutside, kOutside + 3, g_->player.pos);
            g_->player.placeOnGround(&g_->collision);
            g_->player.setHeading(0);
        }
        script::World(*g_).SetGarageOpenForCutscene(kGarage, false);
        script::World(*g_).SetMissionGarageLocked(kGarage, true);
        wait(0xA, [this] { fadeInAfterRespot(); });
    }
    void fadeInAfterRespot() {   // cJAO_A01::FadeInAfterRespot
        script::EndCutscene(*g_, 0, true);
        setBehindPlayer(*g_);
        if (black(*g_)) script::GetCamera(*g_).FadeIn(0xF, process().call([this] { carReversedOut(); }), true, true);
        else carReversedOut();
    }
    void carReversedOut() {   // cJAO_A01::CarReversedOut
        if (!respotted_) {
            script::World(*g_).SetGarageOpenForCutscene(kGarage, false);
            script::World(*g_).SetMissionGarageLocked(kGarage, true);
            if (::Vehicle* c = playersVehicle()) g_->setStop(*c, false);
            script::EndCutscene(*g_, 1, true);
        }
        setState([this] { takeCarBack(); });
    }

    // the car is brought back, before the deadline still
    void takeCarBack() {   // cJAO_A01::TakeCarBack
        if (!carUsable()) return;
        if (!backBlip_.IsValid()) {   // cJAO_A01::CreateReturnCarBlip
            backBlip_ = hud().AddBlip(kBack, script::kMarker3D, script::kLongRange);
            hud().ChangeBlipStyle(backBlip_, 7, 0, 0x1000, false);
            hud().PlotGPSRoute(kBack, false, 0x54A);
        }
        hud().DisplayObjective(0x53F, 0xD2);
        listen([this] { return exited_; }, [this] { setState([this] { getBackIntoCar(); }); });   // cJAO_A01::PlayerExitedVehicleAgain
        near_.SetToCircularArea(*g_, kBack, 0x5000);
        script::WhenEnters(*g_, carRef(), near_, process().call([this] {   // cJAO_A01::SetStateToDoOutro
            clockRuns_ = false;
            setState([this] { doOutro(); });
        }));
        car_.messWithControls();
        car_.tooDamaged = process().call([this] { failFor(kTooDamaged); });
    }
    void deleteBackBlip() {
        if (!backBlip_.IsValid()) return;
        backBlip_.Delete();
        hud().ClearScriptedGPSRoute(true);
    }
    void getBackIntoCar() {   // cJAO_A01::GetBackIntoCar
        deleteBackBlip();
        car_.rest();
        if (!carUsable()) { setState([] {}); return; }
        car_.createBlueBlip();
        hud().DisplayObjective(0x53E, 0xD2);
        listen([this] { return entered_; }, [this] {   // cJAO_A01::EnteredBackIntoCar
            if (!car_.hasPlayer()) { setState([this] { getBackIntoCar(); }); return; }
            car_.deleteBlip();
            if (carUsable() && car_.car.GetHealth() > 0x8C) setState([this] { takeCarBack(); });
            else failFor(kTooDamaged);
        });
    }
    void doOutro() {   // cJAO_A01::DoOutro
        car_.rest();
        deleteBackBlip();
        clock_.Cleanup();
        if (::Vehicle* c = playersVehicle()) g_->setStop(*c, false);
        outro_.start(*g_, target_, truck_);
    }
    void passed() {   // cJAO_A01::Passed
        cleanup();
        if (!g_->deathArrestExecuted()) pass();
    }

    void carHasBeenResprayed() {   // cJAO_A01::CarHasBeenResprayed: the hours it takes are more than he has
        stop();
        clock_.Cleanup();
        wait(0x87, [this] { outOfTime(); });
    }
    void outOfTime() {   // cJAO_A01::OutOfTime
        if (g_->deathArrestExecuted() || reason_ != kNone) return;
        stop();
        if (!g_->engineSabotage.active()) { failFor(kOutOfTime); return; }
        reason_ = kOutOfTime;
        g_->closeMiniGamesAndLoadHud();
        script::StartCutscene(*g_, false, 0);
        if (black(*g_)) outOfTimeRespotOutsideGarage();
        else script::GetCamera(*g_).FadeToBlack(0xF, process().call([this] { outOfTimeRespotOutsideGarage(); }), true, true);
    }
    void outOfTimeRespotOutsideGarage() {   // cJAO_A01::OutOfTimeRespotOutsideGarage
        script::ScriptPlayer{*g_}.WarpToPosition(kOutside);
        g_->player.setHeading(0);
        wait(0xA, [this] { outOfTimeFadeInAfterRespot(); });
    }
    void outOfTimeFadeInAfterRespot() {   // cJAO_A01::OutOfTimeFadeInAfterRespot
        script::EndCutscene(*g_, 0, true);
        setBehindPlayer(*g_);
        if (!black(*g_)) { failed(); return; }
        script::GetCamera(*g_).FadeIn(0xF, process().call([this] { failed(); }), true, true);
    }
    // cJAO_A01::CarDead, cJAO_A01::CarLost, cJAO_A01::CarSpotted, cJAO_A01::CarTooDamaged
    void failFor(Reason why) {
        if (g_->deathArrestExecuted() || reason_ != kNone) return;
        reason_ = why;
        failed();
    }
    void failed() {   // SetState(cJAO_A01::Failed)
        if (failing_) return;
        failing_ = true;
        setState([this] {
            static constexpr int kText[] = {0, 0x545, 0x546, 0x548, 0x549, 0x547};
            g_->emails.remove(4, 0x534, 0x533);
            cleanup();
            fail(kText[reason_], reason_ == kNone ? ActStructure::kPlain : ActStructure::kMessage3);
        });
    }
    void cleanup() {   // From cJAO_A01::Cleanup
        stop();
        outro_.drop();
        g_->onHotwire = nullptr;   // (the hotwire listeners go with Stop)
        hud().DeleteQueue();
        g_->hudText.deleteCurrentObjective();
        hud().ClearScriptedGPSRoute(true);
        if (g_->cutscene) {        // SetCutsceneRunning(false), SetWidescreenEffect(false, false)
            g_->cutscene = g_->scriptCutscene = false;
            g_->widescreen.set(false);
        }
        clock_.Cleanup();
        car_.cleanup(false);
        deleteFrontBlip();
        deleteBackBlip();
        garageMarker_.Delete();
        parked_.Release();
        script::World(*g_).SetGaragesFree(false, false);
    }

    script::VehicleType target_, truck_, parkedType_;   // +0xE8, +0xF0, +0xF8
    script::Marker frontBlip_, backBlip_, garageMarker_;   // +0x100, +0x118, +0x130
    script::Area near_, front_, parkedArea_;            // +0x150, +0x160, +0xD78
    script::Vehicle parked_;                            // +0xD88
    script::PlayerResprays resprays_;
    script::ScriptClock clock_;                         // +0xD98
    Intro intro_;                                       // +0x550
    TargetCar car_;                                     // +0x170
    Outro outro_;
    bool clockRuns_ = false, hotwired_ = false;         // +0x148, +0x149
    int reason_ = kNone;                                // +0xEF4
    bool failing_ = false;
    bool respotted_ = false;                            // +0xEF0: he was put outside the garage
    uint32_t wasIn_ = 0;                                // the car he was in, for Ped::WhenEntersVehicle and the other
    bool entered_ = false, exited_ = false;
};

class JaoA01 : public Mission {
public:
    int id() const override { return 0x3BF; }
    bool testScene(const std::string& scene) override { return script_.atGarage = scene == "garage"; }
    void start(Game& game) override {
        loadText(game.dataDir, "JAO_A01");
        script_.fail = [this, &game](int text, int message) {
            missionFailed(game, text ? this->text(text) : std::u16string(), message);
        };
        script_.pass = [this, &game] { missionPassed(game); };
        script_.init(game);
    }
protected:
    void onFrame(Game&) override { script_.tick(); }
private:
    Script script_;
};
}

std::unique_ptr<Mission> Mission_Create_jaoa01() { return std::make_unique<JaoA01>(); }
