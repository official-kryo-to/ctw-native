// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// kena10::cMidtro: Ling gets in and the police arrive (Takedown0), how two police cars are taken down (Takedown2), and back
// to Ling's with the player at the wheel (Takedown3).
//
// Not ported: Ped::AddThreat, Ped::SetStopAnim, Ped::SetPlayAnim and Ped::SetCrouching (the police turn to the player but
// neither crouch nor aim: the port has no threats of a ped type and no such order).
// Not ported: SoundImpl::ExpandSfxRadius, WorldImpl::EnableWantedStatTracking and WorldImpl::PurgeAllSkidmarks (nothing in
// the port reads or keeps what they set).
// Not ported: WorldImpl::SetEnableAmbientCriminal, WorldImpl::SetAmbientAccidentEnabled and
// WorldImpl::SetAmbientTrucksEnabled (the port has none of the three ambient systems they switch).
#include "script/kena10_scenes.h"
#include "game.h"
#include "sound.h"

namespace kena10 {

namespace {
constexpr int kCop = 0xA;
constexpr int32_t kLings[3] = {-0x31947, -0x1D968F, 0};      // the lot in front of Ling's
constexpr int32_t kCopCarStop[3] = {-0x2AE66, -0x1EB333, 0};
constexpr int32_t kCopStand[2][3] = {{-0x2D614, -0x1ED147, 0}, {-0x26FD7, -0x1ECEB8, 0}};
constexpr int32_t kCop1Walk[2][2] = {{-166502, -2003394}, {-159703, -2019000}};
constexpr int32_t kPlayerWay[9][2] = {{2333900, -4384604}, {1978531, -4384808}, {1931960, -4383621}, {1811005, -4381204},
                                      {1739776, -4392960}, {1498480, -4388618}, {1270087, -4389027}, {1045708, -4387348},
                                      {851640, -4390830}};
constexpr int32_t kCopAWay[9][2] = {{2369740, -4398039}, {2018181, -4396523}, {1960673, -4401274}, {1836646, -4393984},
                                    {1755422, -4394803}, {1522647, -4393984}, {1284259, -4394393}, {1064058, -4394475},
                                    {848814, -4406231}};
constexpr int32_t kCopBWay[7][2] = {{1270087, -4130611}, {1270456, -4360355}, {1240473, -4376780}, {1079296, -4376698},
                                    {821329, -4372930}, {801505, -4357980}, {799293, -4240220}};
constexpr int32_t kPlayerWay2[8][2] = {{772300, -3488317}, {771358, -3107880}, {768819, -3010805}, {784547, -2982993},
                                       {795361, -2907955}, {764682, -2769756}, {733675, -2685665}, {751984, -2543820}};
constexpr int32_t kCop1Way[4][2] = {{791183, -3538411}, {782417, -3193200}, {786227, -2993643}, {855162, -2937896}};
constexpr int32_t kCop2Way[7][2] = {{756408, -3563765}, {760176, -3251404}, {756080, -3051970}, {749076, -2969313},
                                    {748011, -2833899}, {726835, -2688901}, {661544, -2636226}};
}

void Midtro::tick(Game& g) {
    g_ = &g;
    poll();
    copWalk_.tick();
    for (Runner* set : {chase_, takeDown_}) for (int i = 0; i < 3; ++i) set[i].route.tick();
}

void Midtro::start(Game& g, const script::Vehicle& car, const script::VehicleType& copType,
                   const script::VehicleType& playerType, std::function<void()> done) {   // cMidtro::Start
    // (its fourth argument, a VehicleType of 0x13, is kept at +0xF90 and never used)
    g_ = &g;
    car_ = car;
    copType_ = copType;
    playerType_ = playerType;
    done_ = std::move(done);
    setState([this] { beginCutscene(); });
}

// ---- Takedown0: Ling, and the police car

void Midtro::beginCutscene() {   // cMidtro::BeginCutscene
    script::StartCutscene(*g_, true);
    load("CSS_KEN_A10_Takedown0.seq", {{1, [this] { lingEnterVehicle(); }}, {2, [this] { copsArrive(); }}}, [this] {   // cMidtro::DoShot2
        setState([this] { fade([this] { shot2StartSetup(); }, [this] { shot2StartFinished(); }, false); });
    });
    if (g_->playerCar >= 0) script::Vehicle(*g_, g_->cars[g_->playerCar]).SetStop(true);
    shot0StartSetup();
    setState([this] { preSceneSetup(); });
}

void Midtro::shot0StartSetup() {   // cMidtro::Shot0StartSetup
    if (!player().GetVehicle() && car_.IsValid()) player().WarpIntoVehicle(car_.uid(), 0);
    // (released there and gone from the script: its mission holds it still)
    if (car_.IsValid()) car_ = script::Vehicle();
    script::World(*g_).SetCarDensity(0);
    script::World(*g_).SetPedDensity(0);
    const int32_t centre[3] = {0x15E999, -0x2CEB84, 0}, half[3] = {0x10491F, -0x1E76B8, 0};
    roads_.SetToRectangularArea(*g_, centre, half);
    roads_.SetRoadNodesOff(true);
    area_.SetToCircularArea(*g_, kLings, 0x32000);
    area_.ClearEntities(true, true);
    if (g_->playerCar >= 0) script::Vehicle(*g_, g_->cars[g_->playerCar]).ClearAllOrders();
    const int32_t at[3] = {-0x32570, -0x1C9C28, 0};
    ling_ = script::Ped::Of(*g_, g_->peds.createMissionPed(*g_, 6, at, 8));
    ling_.SetPosition(at);
    ling_.SetHeading(0xB4);
    script::StartCutscene(*g_, true);
    player().SetWantedLevel(0, false, true, true);
}

// cMidtro::PreSceneSetup: Ling walks up to the car, three units to its right, while the camera flies to the first key
void Midtro::preSceneSetup() {
    int32_t ahead[3] = {0, 0, 0}, at[3] = {0, 0, 0};
    const script::SimpleMover car = script::SimpleMover::OfVehicle(*g_, player().GetVehicle());
    car.GetForward(ahead);
    car.GetPosition(at);
    at[0] += ahead[1] * 3;
    at[1] += ahead[0] * -3;
    at[2] += ahead[2] * 3;
    bookend().AddEntity(ling_, at, 0);
    g_->cutsceneBookend.Start(process().call([this] { lingFacePlayerWhenInPosition(); }), 0x12C, true, -1, false, false,
                              sequence_ != nullptr);   // (without its file there is no key to fly to)
}

void Midtro::lingFacePlayerWhenInPosition() {   // cMidtro::LingFacePlayerWhenInPosition
    ling_.ClearAllOrders();
    ling_.SetIdle(0, false);
    ling_.TurnTo(script::SimpleMover::OfPlayer(*g_));
    setState([this] { shot0StartFinished(); });
}

void Midtro::shot0StartFinished() {   // cMidtro::Shot0StartFinished
    playLoaded(true);
}

void Midtro::lingEnterVehicle() {   // cMidtro::LingEnterVehicle (if she is not in by Shot2StartSetup, that puts her in)
    if (ling_.IsValid() && ling_.IsAlive()) ling_.SetEnterVehicle(player().GetVehicle(), 1, true, false, false, true);
}

void Midtro::createCopCar0() {   // cMidtro::CreateCopCar0
    if (!copCar_.IsValid()) {
        copCar_ = script::CreateVehicle(*g_, copType_, 1);
        const int32_t at[3] = {-0x8A14, -0x1F123D, 0};
        copCar_.SetPosition(at);
        copCar_.SetHeading(-70);
        copCar_.ActivateRoofLights(true);
    }
    for (int seat = 0; seat < 2; ++seat) {
        script::Ped& cop = cops_[seat];
        if (cop.IsValid()) continue;
        cop = script::Ped::Of(*g_, script::CreatePedInVehicle(*g_, kCop, copCar_, seat));
        cop.GiveWeapon(5, -1, false);
        cop.ClearThreats();
    }
}

void Midtro::copsArrive() {   // cMidtro::CopsArrive
    createCopCar0();
    copCar_.SetSpeed(0x1E);
    int32_t v[3];
    copCar_.GetForward(v);
    for (int32_t& n : v) n = (int32_t)((uint64_t)((int64_t)n * 0x1E000) >> 12);
    copCar_.SetVelocity(v);
    copCar_.SetGoTo(kCopCarStop, false, false, 0x21, 0x28000, 0x1000);
    area_.SetToCircularArea(*g_, kCopCarStop, 0x5000);
    script::WhenEnters(*g_, script::EntityRef::vehicle(copCar_.uid()), area_,
                       process().call([this] { setState([this] { stopPoliceCar0(); }); }));
}

void Midtro::stopPoliceCar0() {   // cMidtro::StopPoliceCar0
    if (copCar_.IsValid() && copCar_.IsAlive()) copCar_.SetTempAction(DirectVehicleControl::HandbrakeRight, 0xC);
    wait(0xC, [this] { policeCarHasStopped(); });
}

void Midtro::policeCarHasStopped() {   // cMidtro::PoliceCarHasStopped
    if (!copCar_.IsValid() || !copCar_.IsAlive()) return;
    copCar_.SetStop(false);
    wait(0xF, [this] { policePedExit(1); });
    wait(0x2D, [this] { policePedExit(0); });
}

void Midtro::policePedExit(int which) {   // cMidtro::PoliceCarPed0ExitVehicle, cMidtro::PoliceCarPed1ExitVehicle
    const script::Ped& cop = cops_[which];
    if (!cop.IsValid() || !cop.IsAlive() || !cop.GetVehicle()) return;
    bool in = true;   // Ped::WhenExitsVehicle
    listen([this, which, in]() mutable { const bool was = in; in = cops_[which].GetVehicle() != 0; return was && !in; },
           [this, which] { policePedOut(which); });
    cop.SetExitVehicle(true, false, true);
}

void Midtro::policePedOut(int which) {   // cMidtro::PoliceCarPed0OutOfVehicle, cMidtro::PoliceCarPed1OutOfVehicle
    const script::Ped& cop = cops_[which];
    if (!cop.IsValid() || !cop.IsAlive()) return;
    if (which == 0) {
        cop.SetGoTo(kCopStand[0], 0);
        wait(0x14, [this] { policePedCrouch(0); });
        return;
    }
    copWalk_.set(*g_, cop, kCop1Walk, 2, true, process().callback([this] { policePedCrouch(1); }));
    copWalk_.start();
}

void Midtro::policePedCrouch(int which) {   // cMidtro::PoliceCarPed0Crouch, cMidtro::PoliceCarPed1Crouch
    const script::Ped& cop = cops_[which];
    if (!cop.IsValid() || !cop.IsAlive()) return;
    cop.ClearAllOrders();
    cop.SetIdle(0, false);
    cop.TurnTo(script::SimpleMover::OfPlayer(*g_));
    wait(which == 0 ? 0xA : 0x1E, [this, which] { faceThePlayer(which); });
}

void Midtro::faceThePlayer(int which) {   // PauseBeforeCrouchPed0 and 1, without the crouch (above)
    const script::Ped& cop = cops_[which];
    if (cop.IsValid() && cop.IsAlive()) cop.TurnTo(script::SimpleMover::OfPlayer(*g_));
}

// ---- Takedown2: the chase, and two police cars taken down

void Midtro::make(Runner& r, const script::VehicleType& type, int driverType, int32_t x, int32_t y, int heading, int speed) {
    r.car = script::CreateVehicle(*g_, type, 1);
    const int32_t at[3] = {x, y, 0};
    r.car.SetPosition(at);
    r.car.SetHeading(heading);
    r.driver = script::Ped::Of(*g_, script::CreatePedInVehicle(*g_, driverType, r.car, 0));
    r.car.SetSpeed(speed);
    if (driverType == kCop) {
        r.car.ActivateRoofLights(true);
        r.car.SetDamageTakenMultiplier(0xC8);
    }
}

void Midtro::shot2StartSetup() {   // cMidtro::Shot2StartSetup
    if (copCar_.IsValid() && copCar_.IsAlive()) copCar_.ActivateRoofLights(false);
    if (ling_.IsValid() && ling_.IsAlive() && !ling_.GetVehicle() && player().GetVehicle())
        ling_.WarpIntoVehicle(player().GetVehicle(), 1);
    const int32_t fast[3] = {0, 0x21000, 0};
    make(chase_[0], playerType_, 0xE, 0x239CCC, -0x42E75C, 0x10E, 0x2A);
    chase_[0].car.SetVelocity(fast);
    player().WarpIntoVehicle(chase_[0].car.uid(), 1);
    chase_[0].route.set(*g_, chase_[0].car, kPlayerWay, 9, process().callback([this] { handbrakeTurn(chase_[0], 0x14); }));
    make(chase_[1], copType_, kCop, 0x2428CC, -0x431BD7, 0x10E, 0x2A);
    chase_[1].car.SetVelocity(fast);
    chase_[1].route.set(*g_, chase_[1].car, kCopAWay, 9, process().callback([this] { handbrakeTurn(chase_[1], 0x19); }));
    make(chase_[2], copType_, kCop, 0x136147, -0x3F0733, 0xB4, 0x2D);
    chase_[2].route.set(*g_, chase_[2].car, kCopBWay, 7, nullptr);
    for (const Runner& r : chase_) r.car.SetProperties(0xD);
    chase_[0].route.start();
    chase_[1].route.start();
}

void Midtro::shot2StartFinished() {   // cMidtro::Shot2StartFinished
    play("CSS_KEN_A10_Takedown2.seq", {
        {0, [this] { setWantedStars(1); }},
        {1, [this] { setWantedStars(2); }},
        {2, [this] { startOffTakeDownBit(); }},
        {3, [this] {   // cMidtro::QuickFadeOut
            if (!script::GetCamera(*g_).IsScreenFaded(true, false)) script::GetCamera(*g_).FadeToBlack(0xF);
        }},
        {4, [this] {   // cMidtro::QuickFadeIn
            if (script::GetCamera(*g_).IsScreenFaded(true, false)) script::GetCamera(*g_).FadeIn(0xF);
        }},
        {5, [this] { chase_[2].route.start(); }},   // cMidtro::StartSecondCOpCarOff
    }, [this] {   // cMidtro::DoShot3
        setState([this] {
            fade([this] { shot3StartSetup(); }, [this] {   // cMidtro::Shot3StartFinished
                play("CSS_KEN_A10_Takedown3.seq", {}, [this] { shot3End(); });
            }, false);
        });
    });
}

void Midtro::setWantedStars(int level) {   // cMidtro::SetWantedLevelTo1, cMidtro::SetWantedLevelTo2
    TheSound().playResident(0x22E, 0x7F);
    player().SetWantedLevel(level, false, true, true);
}

// cMidtro::Star_PlayerHandBrakeTrun and cMidtro::Star_CopAHandBrakeTrun, then cMidtro::DriveOffAtEnd_Player and _CopA
void Midtro::handbrakeTurn(Runner& r, int frames) {
    if (!r.car.IsValid() || !r.car.IsAlive()) return;
    r.car.SetTempAction(DirectVehicleControl::HandbrakeTurnRight, 0x14);
    wait(frames, [this, &r] {
        const int32_t away[3] = {0xBAC7A, -0x3F01C2, 0};
        if (r.car.IsValid() && r.car.IsAlive()) r.car.SetGoTo(away, false, false, 0x21, 0x28000, 0x1000);
    });
}

void Midtro::startOffTakeDownBit() {   // cMidtro::StartOffTakeDownBit
    stop();
    const auto speed = [](const Runner& r, int32_t y) { const int32_t v[3] = {0, y, 0}; r.car.SetVelocity(v); };
    make(takeDown_[0], playerType_, 0xE, 0xBC8CC, -0x353A3D, 0, 0x28);
    speed(takeDown_[0], 0x28000);
    player().WarpIntoVehicle(takeDown_[0].car.uid(), 1);
    takeDown_[0].route.set(*g_, takeDown_[0].car, kPlayerWay2, 8, process().callback([this] {   // StopPlayerTakedownCar
        if (takeDown_[0].car.IsValid()) takeDown_[0].car.SetStop(true);
    }));
    make(takeDown_[1], copType_, kCop, 0xC128F, -0x35FDEB, 0, 0x2D);
    speed(takeDown_[1], 0x2D000);
    takeDown_[1].route.set(*g_, takeDown_[1].car, kCop1Way, 4, nullptr);
    make(takeDown_[2], copType_, kCop, 0xB8AB8, -0x3660F5, 0, 0x29);
    speed(takeDown_[2], 0x23000);
    takeDown_[2].route.set(*g_, takeDown_[2].car, kCop2Way, 7, nullptr);
    player().SetWantedLevel(2, false, true, true);
    for (const Runner& r : takeDown_) r.car.SetProperties(0xD);
    player().SetWantedLevel(2, false, true, true);
    // Not ported: cMidtro::ClearPickup, for the player's coming within 0x32000 of (0xA1828, -0x2839C2): it takes the pickups
    // out of that circle (Area::ClearEntities has no such switch in the port)
    for (Runner& r : takeDown_) r.route.start();
    for (const Runner& r : chase_) if (r.car.IsValid()) r.car.SetStop(false);
    counter_ = 0;
    frameEventCounter();
}

void Midtro::frameEventCounter() {   // cMidtro::FrameEventCounter
    const auto crash = [this](int which) {
        int32_t at[3];
        takeDown_[which].car.GetPosition(at);
        TheSound().scriptSfx(at, 0x270, 0x7F, 0x1770);
    };
    if (counter_ == 0x64) crash(1);
    if (counter_ == 0x74) takenDownCar(1);
    if (counter_ == 0xA8) crash(2);
    if (counter_ == 0xB4) takenDownCar(2);
    counter_ += 2;
    wait(2, [this] { frameEventCounter(); });
}

void Midtro::takenDownCar(int which) {   // cMidtro::TakenDownCar
    const script::Vehicle& car = takeDown_[which].car;
    if (!car.IsValid() || !car.IsAlive()) return;
    car.ClearAllOrders();
    car.SetStop(false);
    car.SetSpeed(0);
    car.ForceTakeDown();
    for (int seat = 0; seat < car.GetNumberOfSeats(); ++seat)   // Vehicle::AllOccupantsLeave(true, true)
        script::Ped::Of(*g_, car.GetPedInSeat(seat)).SetExitVehicle(true, true, true);
}

// ---- Takedown3: back at Ling's

void Midtro::dismiss(Runner& r) {
    r.route.end();
    if (r.driver.IsValid()) r.driver.Delete();
    if (r.car.IsValid()) r.car.Delete(false);
}

void Midtro::shot3StartSetup() {   // cMidtro::Shot3StartSetup
    if (ling_.IsValid() && ling_.IsAlive() && ling_.GetVehicle()) player().WarpIntoVehicle(ling_.GetVehicle(), 0);
    player().SetWantedLevel(0, false, true, true);
    for (int i = 0; i < 3; ++i) {
        dismiss(takeDown_[i]);
        dismiss(chase_[i]);
    }
    forceCopsToEndPositions();
}

void Midtro::forceCopsToEndPositions() {   // cMidtro::ForceCopsToEndPositions
    createCopCar0();
    copCar_.SetPosition(kCopCarStop);
    copCar_.SetHeading(-70);
    copCar_.ActivateRoofLights(true);
    for (int i = 0; i < 2; ++i) {
        cops_[i].WarpToPosition(kCopStand[i], true, true);
        cops_[i].TurnTo(script::SimpleMover::OfPlayer(*g_));
        faceThePlayer(i);
    }
}

void Midtro::shot3End() {   // cMidtro::SetStateToShot3End, then cMidtro::SceneOut_Finished
    stop();
    sceneOutSetup();
    setState([this] {
        stop();
        const auto done = done_;
        if (done) done();
    });
}

void Midtro::releaseCop(int which) {
    const script::Ped& cop = cops_[which];
    if (!cop.IsValid() || !cop.IsAlive()) return;
    cop.ClearAllOrders();
    cop.TurnTo(script::SimpleMover::OfPlayer(*g_));
    cop.SetAccuracy((int16_t)(script::RandomInt(0x14, 0x23) * 0xB6));
    cop.SetBurstTime(script::RandomInt(8, 0x16));
    cop.SetFireChance(script::RandomInt(0xF, 0x23));
    cops_[which].Release();
}

void Midtro::sceneOutSetup() {   // cMidtro::SceneOut_Setup
    g_->cutsceneBookend.Release();
    player().SetWantedLevel(2, false, true, true);
    script::HUD(*g_).DeleteQueue();
    player().SetWantedLevel(0, false, true, true);
    if (ling_.IsValid()) ling_.Delete();
    if (copCar_.IsValid() && copCar_.IsAlive()) copCar_.SetPlayerDamageStatus(1);
    copWalk_.end();
    releaseCop(0);
    releaseCop(1);
    if (copCar_.IsValid()) copCar_.Release();
    if (roads_.IsValid()) {
        roads_.SetRoadNodesOff(false);
        roads_.Delete();
    }
    script::World(*g_).SetCarDensity(0x64);
    script::World(*g_).SetPedDensity(0x64);
    script::EndCutscene(*g_, 0, false);
}

void Midtro::cancel(Game& g) {   // (the mission ends inside the scene: what it made goes)
    g_ = &g;
    abandon();
    if (!roads_.IsValid()) return;
    copWalk_.end();
    for (int i = 0; i < 3; ++i) {
        dismiss(takeDown_[i]);
        dismiss(chase_[i]);
    }
    if (ling_.IsValid()) ling_.Delete();
    for (script::Ped& cop : cops_) if (cop.IsValid()) cop.Release();
    if (copCar_.IsValid()) copCar_.Release();
    roads_.SetRoadNodesOff(false);
    roads_.Delete();
    script::World(*g_).SetCarDensity(0x64);
    script::World(*g_).SetPedDensity(0x64);
}

}   // namespace kena10
