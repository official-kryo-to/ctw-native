// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// kena11::cAccidentScene and cAccidentCop (kena11_accident.h).
// (Entity::SetTimeSlicing, which most of them get, spreads an entity's work over the frames: the port steps all of it.)
#include "script/kena11_accident.h"
#include "game.h"

namespace kena11 {

namespace {
constexpr int32_t kScene[3] = {fx(300.96), fx(293.04), 0};
constexpr int kPropId = 0xA11;   // (the port's own name for the prop)

void wantPlayer(Game& g) {   // ScriptPlayer::SetWantedLevel(1, false, true, true), for one who is not wanted yet
    if (!script::ScriptPlayer{g}.GetWantedLevel()) g.wanted.scriptSetLevel(1, false, true, true);
}
}

// ---- cAccidentCop

void AccidentCop::create(Game& g, int which, const script::VehicleType& type) {
    static constexpr int32_t kCar[3][3] = {{fx(319.11), fx(288.64), 0}, {fx(306.72), fx(279.49), 0}, {fx(291.72), fx(312.24), 0}};
    static constexpr int kHeading[3] = {200, 280, 120};
    g_ = &g;
    car_ = script::CreateVehicle(g, type);
    car_.SetPosition(kCar[which], true, false);
    car_.SetHeading(kHeading[which]);
    car_.ActivateRoofLights(true);
    car_.SetDoorsLocked(true);
    ped_ = script::CreatePed(g, 10);
    const int32_t beside[3] = {fx(-3.5), fx(0.5), 0};
    int32_t at[3] = {0, 0, 0};
    script::SimpleMover::OfVehicle(g, car_.uid()).GetOffsetInWorldCoords(beside, at);
    ped_.SetPosition(at, true);
    base_.SetToCircularArea(g, at, 0x2000);
    heading_ = car_.GetHeading() + 0x10E;
    ped_.SetHeading(heading_);
    ped_.SetPlayerDamageStatus(1);
    car_.SetPlayerDamageStatus(1);
    turn_ = 0;
    leftBase_ = false;
    myCallbacks();
}

void AccidentCop::myCallbacks() {   // MyCallBacks
    stop();
    if (!leftBase_)
        script::WhenLeaves(*g_, ped_, base_, process().call([this] {   // LeftBase
            leftBase_ = true;
            myCallbacks();
        }));
    ped_.WhenDamaged(process().call([this] { attackPlayer(); }));
    car_.WhenDamaged(process().call([this] { attackPlayer(); }));
    whenPlayerEntersVehicle([this] { checkVehicle(); });
    wait(0x78, [this] { turnAround(); });
}

void AccidentCop::attackPlayer() {   // AttackPlayer: the police at large are after him, not this one
    stop();
    wantPlayer(*g_);
    cleanup();
}

void AccidentCop::checkVehicle() {
    if (playerDrives(car_)) attackPlayer();
    else myCallbacks();
}

void AccidentCop::turnAround() {   // TurnAround: 40 degrees one way, back, 40 the other way, back
    if (!ped_.IsValid()) return;
    static constexpr int kTurn[4] = {-0x28, 0, 0x28, 0};
    ped_.SetHeading(heading_ + kTurn[turn_]);
    turn_ = (turn_ + 1) % 4;
    checkWantedRating();
}

void AccidentCop::checkWantedRating() {   // CheckWantedRating: his part is over once the player is wanted and he is seen
    if (script::ScriptPlayer{*g_}.GetWantedLevel()) {
        if (ped_.IsOnScreen()) cleanup();
        return;
    }
    if (leftBase_) cleanup();
    else myCallbacks();
}

// Cleanup. (Ped::ApplyRandomPopulationOrder is what letting go of him does: Pedestrians::dereference.)
void AccidentCop::cleanup() {
    stop();
    if (ped_.IsValid()) {
        ped_.SetPlayerDamageStatus(0);
        ped_.Release();
    }
    if (car_.IsValid()) {
        car_.SetPlayerDamageStatus(0);
        car_.Release();
    }
    base_.Delete();
}

// ---- cAccidentScene

void AccidentScene::tick(Game& g) {
    Actor::tick(g);
    for (AccidentCop& cop : cops_) cop.tick(g);
}

void AccidentScene::init(Game& g) {   // Init (WhenResourcesLoaded: the port has them when Load returns)
    g_ = &g;
    copCar_.Load(g, 0x12);
    ambulanceType_.Load(g, 8);
    fireEngineType_.Load(g, 6);
    wreckType_.Load(g, 0x15);
    lastType_.Load(g, 0x28);
    waitForTrigger();
}

void AccidentScene::waitForTrigger() {   // WaitForTrigger, SetupAccident1
    stop();
    cleaned_ = false;
    script::WhenEntersVicinityOf(*g_, player(), kScene, 0x78000, process().call([this] { setState([this] { createStuff(); }); }));
}

void AccidentScene::createStuff() {
    stop();
    Game& g = *g_;
    const int32_t centre[3] = {1233858, 1039585, 0}, half[3] = {219976, 237670, 0};   // (301.24, 253.81), (53.71, 58.02)
    roads_.SetToRectangularArea(g, centre, half);
    roads_.SetRoadNodesOff(true);
    static constexpr int32_t kWreck[2][3] = {{fx(294.06), fx(287.59), 0}, {fx(295.33), fx(301.96), 0}};
    static constexpr int kHeading[2] = {70, 200};
    for (int i = 0; i < 2; ++i) {
        wrecks_[i] = script::CreateVehicle(g, wreckType_);
        wrecks_[i].SetPosition(kWreck[i], true, false);
        wrecks_[i].SetHeading(kHeading[i]);
        wrecks_[i].SetHealth(0x78);
        wrecks_[i].SetDoorsLocked(true);
        wrecks_[i].SetHazards(true);
    }
    // (the prop's proofs and SetTargetable(false): the port's script props are not hit or aimed at)
    g.scriptProps.push_back({kPropId, 0x8C, {fx(307.08), fx(294.14), 0}, (uint16_t)(320 * 0xB6), 0});
    prop_ = true;
    for (int i = 0; i < 3; ++i) cops_[i].create(g, i, copCar_);

    const auto crew = [&g](script::Vehicle& vehicle, script::Ped& driver, const script::VehicleType& type, const int32_t at[3],
                           int heading, int subType) {
        vehicle = script::CreateVehicle(g, type);
        vehicle.SetPosition(at, true, false);
        vehicle.SetHeading(heading);
        driver = script::Ped::Of(g, script::CreatePedInVehicle(g, 1, vehicle, 0, subType));
        vehicle.SetDoorsLocked(true);
    };
    static constexpr int32_t kAmbulance[3] = {fx(318.32), fx(294.86), 0}, kFireEngine[3] = {fx(291.82), fx(277.16), 0};
    crew(ambulance_, ambulanceDriver_, ambulanceType_, kAmbulance, 100, 4);
    crew(fireEngine_, fireEngineDriver_, fireEngineType_, kFireEngine, 170, 0);
    preparing_ = false;
    script::WhenEntersVicinityOf(g, player(), kScene, 0x3C000, process().call([this] { startDoingThings(); }));
}

// StartDoingThings: the first wreck is about to go up, and once it has, or after six seconds, the fire engine is done
// Not ported: Vehicle::ActivateWaterCannon (the fire engine's jet on the wreck: the port has no cannon on it)
void AccidentScene::startDoingThings() {
    stop();
    if (fireEngine_.IsValid() && wrecks_[1].IsValid() && fireEngineDriver_.IsValid()) {
        wrecks_[0].SetHealth(0x14);
        wrecks_[0].SetHazards(false);
        wrecks_[0].WhenDead(process().call([this] { fireEnginePreparesToLeave(); }));
        wait(0xB4, [this] { fireEnginePreparesToLeave(); });
    }
    wait(0x5A, [this] { ambulanceLeaves(); });
}

void AccidentScene::fireEnginePreparesToLeave() {
    if (preparing_ || !fireEngine_.IsValid()) return;
    preparing_ = true;
    wait(0x5A, [this] { fireEngineLeaves(); });
}

// What AmbulanceLeaves and FireEngineLeaves share: off to the hospital or the station at 0x78, and an ordinary vehicle
// again when it gets there or is 200 units from the player, or at once with him that far away
void AccidentScene::leaves(const script::Vehicle& vehicle, const int32_t to[3]) {
    vehicle.SetGoTo(to, true, true, 0x20000000, 0x28000, 0x1000);
    vehicle.SetSpeed(0x78);
    int32_t at[3];
    vehicle.GetPosition(at);
    near_.SetToCircularArea(*g_, at, 0xC8000);
    if (!near_.Contains(*g_, player())) { vehiclesWander(); return; }
    const script::EntityRef it = script::EntityRef::vehicle(vehicle.uid());
    script::WhenEntersVicinityOf(*g_, it, to, 0xA000, process().call([this] { vehiclesWander(); }));
    script::WhenLeavesVicinityOf(*g_, it, player(), 0xC8000, process().call([this] { vehiclesWander(); }));
}

void AccidentScene::ambulanceLeaves() {
    if (!ambulance_.IsValid()) return;
    ambulance_.ActivateRoofLights(true);
    static constexpr int32_t kHospital[3] = {fx(172.42), fx(-871.56), 0};
    leaves(ambulance_, kHospital);
}

void AccidentScene::fireEngineLeaves() {
    if (!fireEngine_.IsValid() || !fireEngineDriver_.IsValid()) return;
    static constexpr int32_t kStation[3] = {fx(171.67), fx(-867.70), 0};
    leaves(fireEngine_, kStation);
}

void AccidentScene::vehiclesWander() {   // VehiclesWander
    stop();
    const auto letGo = [](script::Vehicle& vehicle, script::Ped& driver, int speed) {
        if (!vehicle.IsValid()) return;
        driver.Release();
        vehicle.SetWandering(0x21, 0x1000);
        vehicle.SetSpeed(speed);
        vehicle.Release();
    };
    letGo(ambulance_, ambulanceDriver_, 0x78);
    letGo(fireEngine_, fireEngineDriver_, 0xF);
    if (!cleaned_) script::WhenLeavesVicinityOf(*g_, player(), kScene, 0x190000, process().call([this] { cleanup(); }));
}

void AccidentScene::cleanup() {   // Cleanup
    if (!g_) return;
    cleaned_ = true;
    vehiclesWander();
    if (prop_) g_->removeScriptProp(kPropId);
    prop_ = false;
    for (script::Vehicle& wreck : wrecks_) wreck.Release();
    for (AccidentCop& cop : cops_) cop.cleanup();
    ambulanceDriver_.Release();
    ambulance_.Release();
    fireEngineDriver_.Release();
    fireEngine_.Release();
    if (roads_.IsValid()) roads_.SetRoadNodesOff(false);
    stop();
}

}   // namespace kena11
