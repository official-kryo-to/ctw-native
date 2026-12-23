// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// kena11::cRunner, cGang and cBoss, and the walk along points of cRoute (see kena11_people.h for what they cannot do).
// Not ported: Entity::Set and Ped::SetUseUmbrella on them (the port's peds have neither the collision flags nor umbrellas)
#include "script/kena11_people.h"
#include "fixedmath.h"
#include "game.h"
#include <algorithm>

namespace kena11 {

using script::RandomInt;

namespace {
void placeAlley(Game& g, script::Area& area) {   // the alley the gang holds: the same rectangle for all of them
    const int32_t centre[3] = {fx(89.51), fx(382.60), 0}, half[3] = {fx(17.50), fx(27.67), 0};
    area.SetToRectangularArea(g, centre, half);
}
int32_t less(int32_t a, int32_t b) { return (int32_t)((uint32_t)a - (uint32_t)b); }
int32_t plus(int32_t a, int32_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }

int MPHToMPS(int mph) {
    const int64_t metres = ((int64_t)(int32_t)((uint32_t)mph << 12) * 0x19BE00000LL) >> 32;
    return (int32_t)(uint32_t)((uint64_t)((int64_t)(int32_t)metres * 0x471) >> 12) >> 12;
}

// WorldImpl::GetAnyVehicleInArea(area, false, true): the first one in it that is alive, whoever holds it. (The original goes
// through the world's sectors, the port through its list of cars; the port's cars neither fade nor hide.)
script::Vehicle anyVehicleIn(Game& g, const script::Area& area) {
    for (Vehicle& car : g.cars)
        if (!car.dead() && area.Contains(car.pos)) return script::Vehicle(g, car);
    return {};
}
}

// ---- Actor

bool Actor::playerDrives(const script::Vehicle& car) const {
    return car.IsValid() && g_->playerCar >= 0 && g_->playerCar < (int)g_->cars.size() && g_->cars[g_->playerCar].uid == car.uid();
}

void Actor::whenPlayerEntersVehicle(std::function<void()> fn) {
    listen([this, in = g_->playerCar >= 0]() mutable {
        const bool was = in;
        in = g_->playerCar >= 0;
        return in && !was;
    }, std::move(fn));
}

void Actor::whenOutOfVehicle(const script::Ped& ped, std::function<void()> fn) {
    listen([&ped, in = ped.GetVehicle() != 0]() mutable {
        const bool was = in;
        in = ped.GetVehicle() != 0;
        return was && !in && ped.IsValid();
    }, std::move(fn));
}

// ---- cRoute

void Route::start(Game& g, const script::Ped& ped, const int32_t (*points)[3], int count, int32_t radius, uint32_t flags,
                  bool running) {
    g_ = &g;
    ped_ = ped;
    points_ = points;
    count_ = count;
    index_ = 0;
    radius_ = radius;
    flags_ = flags;
    running_ = running;
    ended_ = false;
    setState([this] { update(); });
}

// Update and Update_MovePed: off to the point; there already, the next one at once. His death ends the walk.
void Route::update() {
    if (ended_) return;
    area_.SetToCircularArea(*g_, points_[index_], radius_);
    if (!ped_.IsAlive()) { end(); return; }
    ped_.SetGoTo(points_[index_], flags_);
    ped_.SetWalking(!running_);
    ped_.SetRunning(running_);
    if (area_.Contains(*g_, ped_)) nextPoint();
    else script::WhenEnters(*g_, ped_, area_, process().call([this] { nextPoint(); }));
    ped_.WhenDead(process().call([this] { end(); }));
}

void Route::nextPoint() {   // NextPt, SetNextPt, and at the last point RouteFinished
    if (ended_) return;
    if (count_ >= 2 && index_ + 1 < count_) {
        ++index_;
        setState([this] { update(); });
        return;
    }
    end();
    if (const auto done = onDone) done();
}

void Route::end() {
    if (ended_) return;
    stop();
    ped_.Release();
    area_.Delete();
    ended_ = true;
}

// ---- cRunner

void Runner::tick(Game& g) {
    Actor::tick(g);
    route_.tick(g);
}

void Runner::create(Game& g, const script::Ped& ped, const int32_t (*points)[3], int count, int delay) {
    g_ = &g;
    ped_ = ped;
    ped_.ClearFriends();
    ped_.ClearThreats();
    ped_.SetPlayerDamageStatus(1);
    marker_ = script::HUD(g).AddBlip(ped_, script::kRadarOnly, script::kLongRange);
    placeAlley(g, area_);
    delay_ = delay;
    if (!points) return;
    route_.start(g, ped_, points, count, 0x3000, 0x23000000, true);
    setState([this] { route(); });
}

void Runner::setDefaultCallbacks() { ped_.WhenDead(process().call([this] { dead(); })); }   // GLOBAL

void Runner::dead() {   // GLOBAL_Dead
    stop();
    marker_.Delete();
    ped_.Release();
}

// Not ported: Ped::SetInfiniteStamina (the port's peds do not tire)
void Runner::route() {
    state_ = kRoute;
    ped_.WhenDamaged(process().call([this] {   // ROUTE_Damaged: he turns on the player only once he is among his own
        if (area_.Contains(*g_, ped_)) setState([this] { attack(); });
    }));
    route_.onDone = process().callback([this] { routeDone(); });
}

void Runner::routeDone() {
    ped_.SetRunning(false);
    ped_.SetConstraintArea(area_);
    setState([this] { waitForPlayer(); });
}

void Runner::waitForPlayer() {   // WAIT
    state_ = kWait;
    ped_.SetIdle(0, false);
    ped_.WhenDamaged(process().call([this] { setState([this] { attack(); }); }));
    if (area_.Contains(*g_, player())) trigger();
    else script::WhenEnters(*g_, player(), area_, process().call([this] { trigger(); }));
}

void Runner::trigger() {   // WAIT_Trigger
    if (delay_ < 1) setState([this] { attack(); });
    else wait(delay_, [this] { setState([this] { attack(); }); });
}

void Runner::attack() {   // ATTACK
    state_ = kAttack;
    ped_.SetBurstTime(1);
    ped_.SetFireChance(1);
    ped_.SetKill(script::SimpleMover::OfPlayer(*g_), 0);
    wait(RandomInt(20, 40), [this] { setState([this] { strafe(); }); });
}

void Runner::strafe() {   // STRAFE: six units to one side or the other, across the way to the player
    state_ = kStrafe;
    int32_t him[3], at[3];
    g_->focus(him);
    ped_.GetPosition(at);
    int32_t side[3] = {less(him[1], at[1]), less(0, less(him[0], at[0])), 0};
    Normalise3(side);
    const int64_t length = RandomInt(0, 2) ? -0x6000 : 0x6000;
    ped_.GetPosition(at);
    for (int k = 0; k < 3; ++k) at[k] = plus(at[k], (int32_t)(uint32_t)((uint64_t)(length * side[k]) >> 12));
    ped_.SetGoTo(at, 0);
    wait(RandomInt(10, 15), [this] { setState([this] { approach(); }); });
}

void Runner::approach() {   // APPROACH
    state_ = kApproach;
    ped_.SetGoTo(script::SimpleMover::OfPlayer(*g_), 0);
    script::WhenEntersVicinityOf(*g_, ped_, player(), 0x3000, process().call([this] { setState([this] { attack(); }); }));
    wait(RandomInt(20, 35), [this] { setState([this] { strafe(); }); });
}

// ---- cGang

namespace {
constexpr int32_t kGoonPlace[2][3] = {{fx(73.08), fx(381.38), 0}, {fx(76.40), fx(380.62), 0}};   // behind the car: nodes too
constexpr int32_t kGoonOpen[2][3] = {{fx(73.34), fx(388.19), 0}, {fx(79.94), fx(379.46), 0}};    // out at either end of it
constexpr int kGoonHeading[2] = {0x1E, 0x14};
}

// Create.
void Gang::create(Game& g, std::function<void()> onAttack) {
    g_ = &g;
    placeAlley(g, area_);
    for (int i = 0; i < 2; ++i)
        cover_.AddNode(kGoonPlace[i], kGoonOpen[i], kGoonHeading[i], script::kPopOutOpen, 0x5000, 0x19000);
    carType_.Load(g, 0);
    car_ = script::CreateVehicle(g, carType_);
    const int32_t at[3] = {fx(76.93), fx(383.39), 0};
    car_.SetPosition(at, true, false);
    car_.SetHeading(0x7D);
    for (int i = 0; i < 2; ++i) {
        peds_[i] = script::CreatePed(g, kGangster);
        peds_[i].SetPosition(kGoonPlace[i], true);
        peds_[i].SetHeading(kGoonHeading[i]);
        setupGoon(peds_[i]);
        cover_.AddPed(g, peds_[i], script::kPresetAttack, true);
    }
    const auto threeSeconds = [](script::CoverPed::Waits& w) { w.inCover[0] = 90; w.inCover[1] = 120; };
    threeSeconds(cover_.waits);
    for (int i = 0; i < script::CoverManager::kPeds; ++i) if (cover_.ped(i).ped().IsAlive()) threeSeconds(cover_.ped(i).waits);
    onAttack_ = std::move(onAttack);
    setState([this] { idle(); });
}

void Gang::setupGoon(const script::Ped& ped) {
    ped.SetTargetPriority(1);
    ped.SetPlayerDamageStatus(1);
    ped.SetDamageTakenMultiplier(0xC8);
    ped.SetTargetable(true);
    ped.SetConstraintArea(area_);
    ped.GiveWeapon(5, 0x32, false);
    ped.SetDropWeapons(true);
    ped.SetAccuracy(0x2000);
    ped.SetFireChance(0x28);
    ped.SetBurstTime(1);
}

// IDLE: the car or one of them seen, hurt or dead has them all up
void Gang::idle() {
    const auto trigger = [this] { setState([this] { attack(); }); };
    if (car_.IsAlive()) {
        listen([this] { return script::SimpleMover::OfVehicle(*g_, car_.uid()).IsOnScreen(); }, trigger);   // WhenOnScreen
        car_.WhenDamaged(process().call(trigger));
        car_.WhenDead(process().call(trigger));
    }
    for (const script::Ped& ped : peds_) {
        if (!ped.IsAlive()) continue;
        listen([&ped] { return ped.IsOnScreen(); }, trigger);
        ped.WhenDamaged(process().call(trigger));
        ped.WhenDead(process().call(trigger));
    }
}

void Gang::attack() {   // ATTACK
    if (car_.IsAlive()) {
        carGone_ = false;
        car_.WhenDamaged(process().call([this] { carDamaged(); }));
    }
    for (int i = 0; i < 2; ++i) {
        if (!peds_[i].IsAlive()) continue;
        markers_[i] = script::HUD(*g_).AddBlip(peds_[i], script::kRadarOnly, script::kLongRange);
        peds_[i].WhenOutOfAmmo(process().call([this] {   // ATTACK_PedOtuOfAmmo
            for (const script::Ped& ped : peds_) if (ped.IsAlive() && !ped.GetAmmo(2)) ped.GiveWeapon(5, 0x32, false);
        }));
        peds_[i].WhenDead(process().call([this] { pedDead(); }));
    }
    cover_.SetTarget(script::SimpleMover::OfPlayer(*g_));
    cover_.start(*g_);
    if (const auto attacking = onAttack_) attacking();
    if (peds_[0].IsAlive() || peds_[1].IsAlive()) return;
    if (const auto told = onEnemyDead) told();
}

void Gang::removeNodes() { for (const auto& place : kGoonPlace) cover_.RemoveNode(place); }

void Gang::carDamaged() {   // ATTACK_CarDamaged: a car about to burn is no cover
    if (carGone_ || !car_.IsAlive() || car_.GetHealth() > 0x31) return;
    removeNodes();
    carGone_ = true;
}

void Gang::pedDead() {   // ATTACK_PedDead: with either dead both nodes go, and the other comes out
    for (int i = 0; i < 2; ++i) {
        if (peds_[i].IsAlive() || !markers_[i].IsValid()) continue;
        markers_[i].Delete();
        removeNodes();
    }
    if (const auto told = onEnemyDead) told();
}

// ---- cBoss

namespace {
constexpr int32_t kSpawn[4][3] = {{fx(74.70), fx(335.60), 0}, {fx(75.09), fx(435.36), 0},      // the ends of the alleys,
                                  {fx(106.78), fx(408.09), 0}, {fx(104.69), fx(354.92), 0}};
constexpr int32_t kStop[4][3] = {{fx(78.53), fx(375.05), 0}, {fx(76.67), fx(395.34), 0},       // and where he stops
                                 {fx(84.75), fx(390.89), 0}, {fx(85.54), fx(376.94), 0}};
constexpr int32_t kNorthWay[2][3] = {{fx(75.25), fx(411.49), 0}, {fx(75.41), fx(443.81), 0}};   // the ways out on foot
constexpr int32_t kSouthWay[3][3] = {{fx(74.42), fx(352.44), 0}, {fx(75.30), fx(327.36), 0}, {fx(144.32), fx(325.89), 0}};

int32_t distance2(const int32_t a[3], const int32_t b[3]) {
    uint64_t sum = 0;
    for (int k = 0; k < 3; ++k) { const int64_t d = less(a[k], b[k]); sum += (uint64_t)(d * d); }
    return (int32_t)(uint32_t)(sum >> 12);
}
}

void Boss::create(Game& g, const script::Vehicle& vehicle) {
    g_ = &g;
    const bool rides = vehicle.IsValid();
    if (rides) {
        vehicle_ = vehicle;
        ped_ = script::Ped::Of(g, script::CreatePedInVehicle(g, kGangster, vehicle_, 1));
    } else {
        // out of sight, to a stop that is in sight; else out of sight; else the first
        const script::WorldImpl world = script::World(g);
        for (spawn_ = 0; spawn_ < 4; ++spawn_)
            if (!world.IsOnScreen(kSpawn[spawn_], 0x5000) && world.IsOnScreen(kStop[spawn_], 0x1000)) break;
        if (spawn_ == 4) {
            for (spawn_ = 0; spawn_ < 4; ++spawn_) if (!world.IsOnScreen(kSpawn[spawn_], 0x5000)) break;
            if (spawn_ == 4) spawn_ = 0;
        }
        vehicle_ = script::CreateVehicle(g, carType_);
        vehicle_.SetPosition(kSpawn[spawn_], true, false);
        vehicle_.TurnTo(kStop[spawn_]);
        ped_ = script::Ped::Of(g, script::CreatePedInVehicle(g, kGangster, vehicle_, 0));
    }
    ped_.SetTargetPriority(1);
    ped_.SetDamageTakenMultiplier(0x78);
    ped_.SetTargetable(true);
    ped_.SetMale(true);
    marker_ = script::HUD(g).AddBlip(ped_, script::kRadarOnly, script::kLongRange);
    ped_.GiveWeapon(5, 0x32, false);
    ped_.SetDropWeapons(true);
    ped_.SetAccuracy(0x2000);
    ped_.SetFireChance(0x3C);
    ped_.SetBurstTime(1);
    placeAlley(g, area_);
    route_ = nullptr;
    count_ = index_ = 0;
    if (rides) setState([this] { passenger(); });
    else setState([this] { enter(); });
}

void Boss::setDefaultCallbacks() {   // GLOBAL, GLOBAL_Dead, GLOBAL_OutOfAmmo
    ped_.WhenDead(process().call([this] {
        if (const auto told = onDead) told();
        release();
    }));
    ped_.WhenOutOfAmmo(process().call([this] { ped_.GiveWeapon(5, 0x32, false); }));
}

void Boss::release() {
    stop();
    marker_.Delete();
    ped_.Release();
    if (!vehicle_.IsValid()) return;
    vehicle_.SetPlayerDamageStatus(0);
    vehicle_.Release();
}

// ENTER: into the alley at 80 miles an hour, braking for the stop; there, or after six seconds, they get out
// Not ported: ENTER_GoingToHitPlayer (Ped::WhenCollisionImminent: nothing in the port warns the player of a car), which stops
// the car when it is about to run him down
void Boss::enter() {
    state_ = kEnter;
    target_.SetToCircularArea(*g_, kStop[spawn_], 0x4000);
    const int speed = MPHToMPS(0x50);
    vehicle_.SetSpeed(speed);
    int32_t v[3];
    vehicle_.GetForward(v);
    for (int32_t& k : v) k *= speed;
    vehicle_.SetVelocity(v);
    vehicle_.SetGoTo(kStop[spawn_], false, false, 0x21, 0x28000, 0x1000);
    script::WhenEnters(*g_, script::EntityRef::vehicle(vehicle_.uid()), target_, process().call([this] { stopCar(); }));
    wait(0xB4, [this] { stopCar(); });
}

void Boss::stopCar() {   // ENTER_Dest
    vehicle_.SetStop(true);
    wait(10, [this] { getOut(); });
}

void Boss::getOut() {   // ENTER_GetOut
    vehicle_.AllOccupantsLeave(true);
    ped_.SetConstraintArea(area_);
    setState([this] { attack(); });
}

void Boss::passenger() {
    state_ = kPassenger;
    whenOutOfVehicle(ped_, [this] {   // PASSENGER_ExitsVehicle
        ped_.SetConstraintArea(area_);
        setState([this] { attack(); });
    });
}

void Boss::attack() {   // ATTACK: two and a half to three and a third seconds of it, then he moves about
    state_ = kAttack;
    ped_.SetKill(script::SimpleMover::OfPlayer(*g_), 0);
    wait(RandomInt(0x4B, 0x64), [this] { setState([this] { strafe(); }); });   // ATTACK_TimeOut
}

void Boss::strafe() {   // STRAFE
    state_ = kStrafe;
    side_ = RandomInt(0, 2) ? -0x6000 : 0x6000;
    edges_ = RandomInt(2, 5);
    strafeEdge();
}

void Boss::strafeEdge() {   // STRAFE_Edge: six units on, across the way to the player, every ten frames
    if (edges_-- == 0) { setState([this] { attack(); }); return; }
    int32_t him[3], at[3];
    g_->focus(him);
    ped_.GetPosition(at);
    int32_t side[3] = {less(him[1], at[1]), less(0, less(him[0], at[0])), 0};
    Normalise3(side);
    for (int k = 0; k < 3; ++k) at[k] = plus(at[k], (int32_t)(uint32_t)((uint64_t)((int64_t)side_ * side[k]) >> 12));
    ped_.SetKillStrafe(script::SimpleMover::OfPlayer(*g_), at, 0);
    wait(0xA, [this] { strafeEdge(); });
}

// SetEscape: the other one is dead. In a car he fights on; else he makes for one in the alley, failing that the one they
// came in, and runs only when that is gone or the player has it
void Boss::setEscape(std::function<void()> onEscaped) {
    onEscaped_ = std::move(onEscaped);
    ped_.ClearConstraintArea();
    if (ped_.GetVehicle()) { setState([this] { attack(); }); return; }
    const auto look = [this] {
        const script::Vehicle found = anyVehicleIn(*g_, area_);
        if (found.IsValid()) vehicle_ = found;   // (Entity::operator= keeps what it has when there is none)
    };
    look();
    if (playerDrives(vehicle_) || vehicle_.GetHealth() < 0x64) look();
    if (!vehicle_.IsValid() || playerDrives(vehicle_)) setState([this] { escapeOnFoot(); });
    else setState([this] { escapeToCar(); });
}

// ESCAPETOCAR: the car is only the player's to hurt, and he fights on if the player takes it or it is wrecked
void Boss::escapeToCar() {
    state_ = kEscapeToCar;
    ped_.SetDamageTakenMultiplier(0x4B);
    vehicle_.SetPlayerDamageStatus(1);
    health_ = vehicle_.GetHealth();
    ped_.SetEnterVehicle(vehicle_.uid(), 0, true, false, true, true);
    ped_.WhenEntersVehicle(process().call([this] { setState([this] { escapeInCar(); }); }));   // ESCAPETOCAR_InCar
    whenPlayerEntersVehicle([this] { if (playerDrives(vehicle_)) setState([this] { attack(); }); });
    vehicle_.WhenDead(process().call([this] { setState([this] { attack(); }); }));
}

// ESCAPEINCAR_Abort, FLEEINCAR_Abort and SWERVE_AttackOnFoot: the car wrecked, or he is out of it
void Boss::fightWithoutCar() {
    vehicle_.WhenDead(process().call([this] { setState([this] { attack(); }); }));
    whenOutOfVehicle(ped_, [this] { setState([this] { attack(); }); });
}

// ESCAPEINCAR: out by the end of the alley the car faces, at 60 miles an hour, a point at a time
void Boss::escapeInCar() {
    state_ = kEscapeInCar;
    if (!route_) {
        if (const auto told = onEscaped_) told();
        int32_t at[3] = {0, 0, 0}, ahead[3];
        vehicle_.GetPosition(at);
        vehicle_.GetForward(ahead);
        const auto facing = [&](const int32_t point[3]) {
            int32_t way[3];
            for (int k = 0; k < 3; ++k) way[k] = less(point[k], at[k]);
            Normalise3(way);
            int64_t sum = 0;
            for (int k = 0; k < 3; ++k) sum += (int64_t)way[k] * ahead[k];
            return (int32_t)(uint32_t)((uint64_t)sum >> 12);
        };
        const bool north = facing(kSouthWay[0]) < facing(kNorthWay[0]);
        index_ = 0;
        route_ = north ? kNorthWay : kSouthWay;
        count_ = north ? 2 : 3;
    }
    if (playerDrives(vehicle_)) { setState([this] { attack(); }); return; }
    vehicle_.SetGoTo(route_[index_], false, false, 0x20000021, 0x28000, 0x1000);
    vehicle_.SetSpeed(MPHToMPS(0x3C));
    target_.SetToCircularArea(*g_, route_[index_], 0xC000);
    const auto car = script::EntityRef::vehicle(vehicle_.uid());
    if (target_.Contains(*g_, car)) nextInCar();
    else script::WhenEnters(*g_, car, target_, process().call([this] { nextInCar(); }));
    fightWithoutCar();
    whenPlayerEntersVehicle([this] { if (playerDrives(vehicle_)) setState([this] { attack(); }); });
}

void Boss::nextInCar() {   // ESCAPEINCAR_AtPoint
    if (++index_ < count_) setState([this] { escapeInCar(); });
    else setState([this] { fleeInCar(); });
}

void Boss::fleeInCar() {   // FLEEINCAR: anywhere, at 45 miles an hour
    state_ = kFleeInCar;
    health_ = vehicle_.GetHealth();
    ped_.SetDamageTakenMultiplier(0x78);
    vehicle_.SetWandering(0x21, 0x1000);
    vehicle_.SetSpeed(MPHToMPS(0x2D));
    vehicle_.WhenDamaged(process().call([this] { carDamaged(); }));
    fightWithoutCar();
}

// FLEEINCAR_Damaged: run into, he loses hold of the car; with the car nearly done for he gives it up for a fight
void Boss::carDamaged() {
    const bool rammed = vehicle_.GetLastDamageType() == 8;
    const int health = vehicle_.GetHealth();
    if (health > 0x73) {
        if (!rammed || health > health_ - 2) { health_ = health; return; }
        vehicle_.SetHealth(std::max(health - 0x1E, 0x73));
    } else if (!rammed) {
        setState([this] { attack(); });
        return;
    }
    setState([this] { swerve(); });
}

void Boss::swerve() {   // SWERVE: a second and a half on the handbrake, to one side or the other
    state_ = kSwerve;
    vehicle_.SetStop(false);
    vehicle_.SetTempAction(RandomInt(0, 2) == 0 ? DirectVehicleControl::HandbrakeRight : DirectVehicleControl::HandbrakeLeft, 0x2D);
    fightWithoutCar();
    wait(0x2D, [this] { setState([this] { fleeInCar(); }); });   // SWERVE_TimeOut
    const auto check = [this] { if (vehicle_.GetHealth() <= 0x73) setState([this] { attack(); }); };   // SWERVE_CheckCarDamage
    vehicle_.WhenDamaged(process().call(check));
    check();
}

// ESCAPEONFOOT: out by the nearer end of the alley, a point at a time, then away from the player
void Boss::escapeOnFoot() {
    state_ = kEscapeOnFoot;
    if (!route_) {
        if (const auto told = onEscaped_) told();
        int32_t at[3] = {0, 0, 0};
        ped_.GetPosition(at);
        const bool north = distance2(kNorthWay[0], at) < distance2(kSouthWay[0], at);
        index_ = 0;
        route_ = north ? kNorthWay : kSouthWay;
        count_ = north ? 2 : 3;
    }
    ped_.SetGoTo(route_[index_], 0x20000000);
    target_.SetToCircularArea(*g_, route_[index_], 0x5000);
    if (target_.Contains(*g_, ped_)) atPoint();
    else script::WhenEnters(*g_, ped_, target_, process().call([this] { atPoint(); }));
}

void Boss::atPoint() {   // ESCAPEONFOOT_AtPoint
    if (++index_ < count_) setState([this] { escapeOnFoot(); });
    else setState([this] { fleeOnFoot(); });
}

void Boss::fleeOnFoot() {
    state_ = kFleeOnFoot;
    ped_.SetFlee(script::SimpleMover::OfPlayer(*g_), 0x20000000);
}

}   // namespace kena11
