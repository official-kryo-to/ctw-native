// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// KEN_A02's cutscenes (kena02_scenes.h).
//
// Not ported: Entity::Set(2) on Ling as she is shot, and the player's Ped::SetDive, SetKill and SetAccuracy in that scene
// (nobody but the player's own controls makes the port's player roll or shoot)
#include "script/kena02_scenes.h"
#include "game.h"
#include "sequence.h"
#include <algorithm>

namespace kena02 {

namespace {
constexpr int kPistol = 5;
constexpr int32_t kStreets[3] = {0x1C2000, -0x50000, 0}, kStreetsHalf[3] = {0x96000, 0x50000, 0};
constexpr int32_t kWaiterAt[3] = {0x1CE5C2, -0x3CC51, 0}, kThugOut[3] = {0x1DC400, -0x53C00, 0}, kThugAt[3] = {0x1D6000, -0x53C00, 0};
constexpr int32_t kByLing[3] = {0x1DC5EB, -0x38DC2, 0}, kLingFalls[3] = {0x1DE199, -0x39385, 0};
}

// ---- Scene

void Scene::walkPlayer(const int32_t to[3], bool walking) const {
    if (g_->player.dead) return;
    g_->scriptWalk.on = true;
    std::copy(to, to + 3, g_->scriptWalk.target);
    g_->scriptWalk.walking = walking;
}

void Scene::stopPlayer() const { g_->scriptWalk.on = false; }
void Scene::turnPlayer(int heading) const { g_->player.setHeading((int16_t)(heading * 0xB6)); }

void Scene::playerAnim(int legs, int upper) const {
    if (g_->player.dead) return;
    g_->player.playOneShot(upper, legs, false);
    g_->scriptAnim = true;
}

void Scene::playerStopAnim() const { g_->scriptAnim = false; }

void Scene::placePlayer(const int32_t at[3], int heading) const {
    stopPlayer();
    player().WarpToPosition(at);
    turnPlayer(heading);
}

void Scene::finish(bool restoreCamera) {
    stop();
    script::EndCutscene(*g_, 0, restoreCamera);
    if (done) done();
}

// ---- cKenA02Intro

void Intro::begin(Game& g) {   // cKenA02Intro::Begin
    g_ = &g;
    setState([this] {
        script::StartCutscene(*g_, true);
        load("CSS_KEN_A02_Intro.seq", {{0, [this] {   // cKenA02Intro::WalkPlayerOut
            static constexpr int32_t kDoor[3] = {0x146028, -0x3BB33, 0};
            door_.start(*g_, kDoor, 0, DoorHandler::kLeave, nullptr, true);
        }}}, [this] { finish(); });
        static constexpr int32_t kAt[3] = {0x145EB8, -0x3D0CC, 0};
        if (!g_->player.dead) placePlayer(kAt, 180);
        g_->setSceneMusicAndStart(sequence_.get(), 0x1D);
        playLoaded();
        script::GetCamera(*g_).FadeIn(15, false, true);
    });
}

// ---- cWeaponIntro

void WeaponIntro::begin(Game& g, const script::Ped& ling) {   // cWeaponIntro::Begin, cWeaponIntro::IntroSetup
    g_ = &g;
    ling_ = ling;
    setState([this] {
        static constexpr int32_t kLing[3] = {0x14AE14, -0x66547, 0}, kWalk[3] = {0x15B6E1, -0x6675C, 0};
        static constexpr int32_t kPlayerTo[3] = {1421639, -395960, 0}, kLingTo[3] = {1416110, -407224, 0};
        static constexpr int32_t kArea[3] = {0x15D31E, -0x66384, 0}, kHalf[3] = {0x908F, -0x52E1, 0};
        static constexpr int32_t kDoor[3] = {1392558, -425779, 0};
        script::StartCutscene(*g_, true);
        load("CSS_KEN_A02_WeaponIntro.seq", {
            {0, [this] { ling_.ClearAllOrders(); ling_.TurnTo(playerMover()); }},   // cWeaponIntro::TurnLing
            {1, [this] { ling_.ClearAllOrders(); ling_.SetGoTo(kWalk, 0); }},       // cWeaponIntro::WalkLing
            {2, [this] { ling_.TurnTo(playerMover()); }},                           // cWeaponIntro::TurnLingEnding
            {3, [this] { turnPlayer(270); }}}, [this] {                             // cWeaponIntro::TurnPlayer
                stop();   // cWeaponIntro::IntroEndFinished, cWeaponIntro::Finish
                g_->cutsceneBookend.Release();
                script::EndCutscene(*g_, 0, false);
                ling_.SetWalking(false);
                ling_.Release();
                if (setCamera) setCamera();
                if (done) done();
            });
        ling_.SetPosition(kLing, true);
        ling_.SetHeading(80);
        script::CutsceneBookend& b = bookend();
        b.AddEntity(playerMover(), kPlayerTo, 230);
        b.AddArea(kArea, kHalf);
        b.SetDoor(b.AddEntity(ling_, kLingTo, 30), kDoor, 90, true);
        // (cWeaponIntro::CarryOnStart is its callback; the state changes before it could come, and takes it away)
        b.Start(CallBack{}, 300, true, -1, false, false, true);
        playLoaded();   // cWeaponIntro::IntroFinished
    });
}

// ---- cFlirt

void Flirt::begin(Game& g) {   // cFlirt::Begin
    g_ = &g;
    setState([this] {
        player().MakeSafeForCutscene(true);
        g_->cutscene = g_->scriptCutscene = true;   // ScriptPlayer::EnableControls(false, true)
        player().SetIgnoredBy(true, true);
        load("CSS_KEN_A02_Flirt.seq", {{0, faceLing}, {1, makePistol}}, [this] { finish(true); });
        if (setup) setup();
        script::StartCutscene(*g_, true);
        playLoaded();
    });
}

// ---- cWeaponOutro

void WeaponOutro::begin(Game& g, const script::Ped& ling) {   // cWeaponOutro::Begin
    g_ = &g;
    ling_ = ling;
    setState([this] {
        static constexpr int32_t kRun[3] = {0x160B33, -0x5F30A, 0}, kWalk[3] = {0x15F000, -0x59400, 0};
        static constexpr int32_t kDoor[3] = {0x15E733, -0x5507A, 0};
        script::StartCutscene(*g_, true);
        load("CSS_KEN_A02_WeaponOutro.seq", {{0, [this] {   // cWeaponOutro::StartHuangWalking
            huang_.TurnTo(kRun);
            walkPlayer(kRun, false);
            script::WhenEntersVicinityOf(*g_, script::EntityRef::player(), kRun, 0x2000, process().call([this] {
                stopPlayer();   // cWeaponOutro::PlayerTurnTo
                turnPlayer(10);
            }));
        }}, {1, [this] {   // cWeaponOutro::StartLingWalking
            ling_.SetWalking(true);
            ling_.SetGoTo(kWalk, 0);
            script::WhenEntersVicinityOf(*g_, ling_, kWalk, 0x2000, process().call([this] {
                ling_.ClearAllOrders();   // cWeaponOutro::LingTurnTo
                ling_.SetHeading(130);
            }));
        }}, {2, [this] { door_.start(*g_, huang_, kDoor, 180, DoorHandler::kEnter, nullptr, false); }}}, [this] {   // cWeaponOutro::KennyLeave
            stop();
            door_.release(*g_);   // cWeaponOutro::IntroEndSetup
            g_->cutsceneBookend.Release();
            ling_.Release();
            huang_.Delete(false);
            g_->hudText.deleteCurrentHelp();
            finish();
        });
        script::GetCamera(*g_).FadeIn(15, false, true);
        introSetup();
    });
}

void WeaponOutro::introSetup() {   // cWeaponOutro::IntroSetup
    static constexpr int32_t kAt[3] = {0x15EE66, -0x545EB, 0}, kTo[3] = {1448345, -372736, 0}, kDoor[3] = {1435443, -348282, 0};
    if (setup) setup();
    huang_ = script::Ped::Of(*g_, g_->peds.createMissionPed(*g_, 6, kAt, 6));
    huang_.SetPosition(kAt, true);
    huang_.SetHeading(190);
    if (Pedestrians::Ped* p = huang_.AsPed()) p->body.collisionProof = true;   // Entity::Set(1)
    huang_.SetMale(true);
    script::CutsceneBookend& b = bookend();
    b.SetDoor(b.AddEntity(huang_, kTo, 220), kDoor, 180, true);
    b.Start(process().call([this] { setState([this] { playLoaded(); }); }), 300, true, -1, false, false, false);
    g_->setSceneMusicAndStart(sequence_.get(), 0x1D);
}

// ---- cDumpsterScene

void DumpsterScene::begin(Game& g) {   // cDumpsterScene::Start
    g_ = &g;
    script::StartCutscene(*g_, true);
    play("CSS_KEN_A02_Dumpster.seq", {{0, walkIn}}, [this] { finish(); });
}

// ---- cLingShot

void LingShot::begin(Game& g, const script::Ped& ling) {   // cLingShot::Begin, cLingShot::CheckArea
    g_ = &g;
    ling_ = ling;
    setState([this] {
        static constexpr int32_t kInside[3] = {0x1D02E1, -0x3A5EB, 0}, kPlayer1[3] = {0x1D9C00, -0x3A000, 0};
        static constexpr int32_t kPlayer2[3] = {0x1DAA3D, -0x4128F, 0}, kLing2[3] = {0x1DD9EB, -0x4207A, 0};
        static constexpr int32_t kThug2[3] = {0x1DB7AE, -0x484F5, 0};
        script::StartCutscene(*g_, true);
        load("CSS_KEN_A02_LingShot.seq", {
            {0, [this] {   // cLingShot::WaiterComeOut
                waiter_.SetGoTo(kInside, 0);
                waiter_.SetWalking(true);
                ling_.TurnTo(kWaiterAt);
            }},
            {1, [this] { turnPlayerTo(kWaiterAt); }},
            {23, [this] { if (removeOtherLing) removeOtherLing(); }},
            {2, [this] { walkPlayer(kPlayer1, true); }},
            {3, [this] { ling_.SetGoTo(kLingFalls, 0); ling_.SetWalking(true); }},
            {4, [this] { walkPlayer(kPlayer2, true); }},
            {5, [this] { ling_.SetGoTo(kLing2, 0); }},
            {6, [this] { thug_.SetGoTo(kThugOut, 0); thug_.SetWalking(true); }},
            {7, [this] { thug_.SetGoTo(kThug2, 0); }},
            {8, [this] { thug_.SetPlayAnim(1, 0xEA, true); }},
            {9, [this] { int32_t at[3]; if (thug_.GetPosition(at)) turnPlayerTo(at); playerAnim(1, 0xEA); }},
            {10, [this] { lingShot(); }},
            {11, [this] { playerStopAnim(); stopPlayer(); turnPlayer(0); }},
            {12, [this] { stopPlayer(); turnPlayer(180); }},
            {13, [this] {   // cLingShot::ThugBackOff
                thug_.ClearAllOrders();
                thug_.SetAccuracy(3641);
                thug_.SetKillStrafe(playerMover(), kThugOut, 0x40000);
            }},
            {14, [this] { thug_.ClearAllOrders(); thug_.SetGoTo(kThugAt, 0); thug_.SetWalking(false); }},
            {16, [this] { stopPlayer(); walkPlayer(kByLing, false); }},
            {17, [this] { stopPlayer(); turnPlayer(90); playerAnim(0x9D, 0x9C); }},
            {18, [this] { stopPlayer(); playerStopAnim(); turnPlayer(180); }}}, [this] { introEndSetup(); finish(); });
        static constexpr int32_t kArea[3] = {0x1D707A, -0x447C2, 0}, kHalf[3] = {-0x8000, 0xC066, 0};
        bookend().AddArea(kArea, kHalf);
        g_->cutsceneBookend.Start(process().call([this] { introSetup(); }), 300, true, -1, false, false, (bool)sequence_);   // (true: no file, no camera)
    });
}

void LingShot::introSetup() {   // cLingShot::CarryOnStart
    area_.SetToRectangularArea(*g_, kStreets, kStreetsHalf);
    area_.SetPedNodesOff(true); area_.SetRoadNodesOff(true);
    ling_.SetHealth(5);
    ling_.CarriesMoney(0);
    const Weapon* pistol = g_->playerWeapons.inSlot(2);
    ammo_ = pistol ? pistol->ammoCount() : 0;
    static constexpr int32_t kPlayer0[3] = {0x1D3CCC, -0x39CA3, 0};
    walkPlayer(kPlayer0, false);
    g_->giveWeapon(kPistol, -1, false);
    const auto make = [this](script::Ped& ped, int type, const int32_t at[3], int heading) {
        ped = script::CreatePed(*g_, type);
        ped.SetMale(true);
        ped.SetPosition(at, true);
        ped.SetHeading(heading);
    };
    make(waiter_, 6, kWaiterAt, 45);
    waiter_.SetColour(65, 65);
    make(thug_, 8, kThugAt, 90);
    thug_.GiveWeapon(kPistol, 4, false);
    thug_.SetDamageTakenMultiplier(0);
    thug_.SetFireChance(100);
    setState([this] {   // cLingShot::IntroFinished
        // (its skip callback is the sequence's own handler's, which a new state leaves alone)
        if (sequence_) sequence_->setCallback(Sequence::kSkipped, process().callback([this] { skipped(); }));
        playLoaded();
    });
}

void LingShot::lingShot() {
    static constexpr int32_t kAway[3] = {0x1AE000, -0x39800, 0};
    ling_.SetProofs(false, false, false, false, false, true, false, false, false);
    thug_.SetStopAnim();
    thug_.ClearAllOrders();
    thug_.SetAccuracy(182);
    thug_.SetKill(ling_, 0x10C00000);
    waiter_.SetGoTo(kAway, 0x20000000);
    waiter_.SetWalking(false);
}

// Not ported: cScriptSequenceBase::SetWaitTimeAfterSequence (the port's sequence ends at once)
void LingShot::skipped() {   // cLingShot::FadeOutForEnd
    stop();
    g_->globalFader.init(*g_, process().callback([this] {   // cLingShot::SkippedSetup
        playerStopAnim();
        placePlayer(kByLing, 180);
        ling_.SetHealth(0);   // Ped::SetDead
        ling_.SetPosition(kLingFalls, true); ling_.SetHeading(0);
        introEndSetup();
    }), process().callback([this] { finish(); }), true, false, 15);
}

void LingShot::introEndSetup() {   // cLingShot::IntroEndSetup
    g_->playerWeapons.removeSlot(2);
    if (ammo_ >= 1) g_->giveWeapon(kPistol, ammo_, false);
    ling_.Release();
    waiter_.Delete(false); thug_.Delete(false); area_.Delete();
}

void LingShot::cancel(Game& g) {
    Scene::cancel(g);
    playerStopAnim();
    waiter_.Delete(false); thug_.Delete(false); area_.Delete();
}

// ---- cOutro

void Outro::begin(Game& g, const script::VehicleType& ambulance) {   // cOutro::Start, cOutro::Begin, cOutro::IntroSetup
    g_ = &g;
    type_ = ambulance;
    setState([this] {
        static constexpr int32_t kEdge[3] = {0x1D6F33, -0x3E1EB, 0xC800}, kPath1[3] = {0x1DD000, -0x31733, 0};
        static constexpr int32_t kPath2[3] = {0x1E5000, -0x31733, 0}, kManager[3] = {0x1D69C2, -0x42AE1, 0xC800};
        static constexpr int32_t kDrive[3] = {0x21C000, -0x34800, 0};
        script::StartCutscene(*g_, true);
        load("CSS_KEN_A02_Outro.seq", {
            {0, [this] { managerRunOff(); }},
            {1, [this] { walkPlayer(kEdge, true); }},        // cOutro::HuangWalkToEdge
            {2, [this] { paramedic_.SetGoTo(kPath1, 0); }},  // cOutro::ParamedicPath1
            {3, [this] { paramedic_.SetGoTo(kPath2, 0); }},  // cOutro::ParamedicPath2
            {4, [this] { paramedic_.SetEnterVehicle(vehicle_.uid(), 0, true, false, true, true); }},   // cOutro::EnterAmbulance
            {5, [this] {                                     // cOutro::DriveOff
                vehicle_.SetSpeed(15);
                vehicle_.SetGoTo(kDrive, false, false, 0x20000000, 0x28000, 0x1000);
            }}}, [this] {                                    // cOutro::End
                clear();
                finish();
            });
        manager_ = script::CreatePed(*g_, 6);
        manager_.SetMale(true);
        manager_.SetColour(66, 66);
        manager_.SetPosition(kManager, true);
        manager_.SetHeading(270);
        turnPlayerTo(kManager);
        if (setup) setup();
        playLoaded();
    });
}

void Outro::managerRunOff() {   // cOutro::ManagerRunOff
    static constexpr int32_t kParamedic[3] = {0x1DDA66, -0x35599, 0}, kVehicle[3] = {0x1E387A, -0x348A3, 0};
    static constexpr int32_t kAway[3] = {0x1B8D99, -0x50E3D, 0x7800};
    area_.SetToRectangularArea(*g_, kStreets, kStreetsHalf);
    area_.SetPedNodesOff(true); area_.SetRoadNodesOff(true);
    area_.ClearEntities(true, true);
    vehicle_ = script::CreateVehicle(*g_, type_, 1);
    paramedic_ = script::Ped::Of(*g_, g_->peds.createMissionPed(*g_, 1, kParamedic, 4));
    paramedic_.SetPosition(kParamedic, true);
    paramedic_.SetHeading(160);
    vehicle_.SetPosition(kVehicle);
    vehicle_.SetHeading(90);
    vehicle_.ActivateRoofLights(true);
    manager_.SetGoTo(kAway, 0x20000000);
    if (deleteLing) deleteLing();
}

void Outro::clear() {
    manager_.Delete(false);
    paramedic_.Delete(false);
    vehicle_.Delete(false);
    area_.Delete();
}

}   // namespace kena02
