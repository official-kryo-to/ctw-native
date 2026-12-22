// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The scripts' handles on vehicles (port/game/script/vehicle.h) on synthetic data: who keeps a car in the world, what
// the setters do to the running car, the callbacks, the seats and the orders its driver follows.
#define SDL_MAIN_HANDLED
#include "script/vehicle.h"
#include "damage.h"
#include "game.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

struct VehicleTestAccess {
    static void collide(Vehicle& v, const int32_t f[3], const Vehicle* other) { v.onCollision(f, other); }
    static int pending(const Vehicle& v, int slot) { return v.pendingDebris_[slot]; }
    static int32_t frontSpin(const Vehicle& v) { return v.tyre_[0].spin; }
    static int32_t radius(const Vehicle& v) { return v.wheelRadius_; }
    static void settle(Vehicle& v) { v.recalcKinematics(); }
    static void drivenByPlayer(Vehicle& v) { v.playerDriving_ = true; }
};

static void data(Game& g) {   // 0 a car with two seats, 1 a bike, 2 a heavier car
    g.vehicleInfos.resize(3);
    std::memset(g.vehicleInfos.data(), 0, g.vehicleInfos.size() * sizeof(VehicleInfo));
    for (int id = 0; id < 3; ++id) {
        VehicleInfo& v = g.vehicleInfos[id];
        const auto s16 = [&](int at, int value) { const int16_t x = (int16_t)value; std::memcpy(v.raw + at, &x, 2); };
        const auto s32 = [&](int at, int32_t value) { std::memcpy(v.raw + at, &value, 4); };
        s16(0, id == 1);
        s16(0x28, 2 << 12); s16(0x2A, 4 << 12); s16(0x2C, 1 << 12);
        s16(0x38, id == 2 ? 0x1000 : 0x800);
        s32(0x50, (id == 2 ? 3 : 1) << 12);
        s32(0x10C, 2);
    }
}

static script::Vehicle make(Game& g, int id) {
    script::VehicleType type;
    type.Load(g, id);
    return script::CreateVehicle(g, type);
}

static uint32_t driver(Game& g, const script::Vehicle& v, int type = 1) {
    const uint32_t uid = script::CreatePedInVehicle(g, type, v, 0);
    check(uid != 0, "a driver is made");
    return uid;
}

static void frame() { ++gEventManager().frameCounter; gEventManager().process(); }

static void lifetime() {
    Game g;
    data(g);
    script::VehicleType none, bike;
    check(!none.loaded() && !script::CreateVehicle(g, none).IsValid(), "a type nobody loaded makes no vehicle");
    bike.Load(g, 1);
    check(bike.Id() == 1 && bike.GetType() == 1 && bike.GetNumOfSeats() == 2, "a type reads its record");
    bike.Release();
    check(!bike.loaded() && bike.Id() == 0, "and lets go of it");
    {
        script::Vehicle v = make(g, 0);
        check(v.IsValid() && v.IsAlive() && g.cars.size() == 1 && g.cars[0].keep, "a script's car stays in the world");
        script::Vehicle other = v;
        v = script::Vehicle();
        check(!v.IsValid() && other.IsValid() && g.cars.size() == 1, "a copy holds it too");
        check(other.Release() && g.cars.size() == 1 && !g.cars[0].keep && !other.IsValid(), "released, it is the traffic's");
    }
    check(g.cars.size() == 1, "and it is still there once the handles are gone");
    {
        script::Vehicle v = make(g, 0), twin = v;
        check(!v.Release() && twin.IsValid() && g.cars[1].keep, "one of two handles released: still the script's");
        driver(g, twin);
    }
    check(g.cars.size() == 1 && g.peds.peds.empty(), "the last handle gone without a release takes the car and its driver away");
    script::Vehicle v = make(g, 0);
    check(v.Delete(false) && g.cars.size() == 1, "deleted, it goes at once");
    v = make(g, 0);
    const uint32_t uid = v.uid();
    check(v.Delete(true) && g.cars.size() == 2 && g.cars[1].uid == uid && !g.cars[1].keep, "deleted later, it is let go");
    script::Vehicle mine = make(g, 0);
    g.playerCar = (int)g.cars.size() - 1;
    g.cars.back().keep = true;
    mine = script::Vehicle();
    check(g.cars.size() == 3, "the car the player is in is not taken from under him");
    g.playerCar = -1;
    // a full pool: one of the traffic's goes for the script's
    while (g.cars.size() < 16) { const int32_t at[3] = {}; g.spawnCar(0, at, 0); }
    check(!make(g, 0).IsValid(), "a pool full of cars nobody may take makes none");
    g.cars[4].generated = true;
    const uint32_t gives = g.cars[4].uid;
    v = make(g, 0);
    bool there = false;
    for (const Vehicle& c : g.cars) there |= c.uid == gives;
    check(v.IsValid() && g.cars.size() == 16 && !there, "one of the traffic's cars makes room");
}

static void placing() {
    Game g;
    data(g);
    script::Vehicle v = make(g, 0);
    Vehicle& c = *v.get();
    c.vel[0] = 5 << 12;
    c.angVel[2] = 5 << 12;
    const int32_t at[3] = {10 << 12, 20 << 12, 3 << 12};
    int32_t p[3];
    check(v.SetPosition(at), "it is placed");
    v.GetPosition(p);
    check(!std::memcmp(p, at, sizeof p) && !c.vel[0] && !c.angVel[2], "where it is told, standing still");
    check(v.SetHeading(90) && std::abs(v.GetHeading() - 90) <= 1 && std::abs(c.fwd[0] - 4096) <= 2 && std::abs(c.fwd[1]) <= 8,
          "90 degrees point along +x");
    const int32_t run[3] = {4 << 12, 0, 0};
    v.SetVelocity(run);
    check(v.GetSpeed() == 4 << 12 && std::abs(VehicleTestAccess::frontSpin(c) - (8 << 12)) <= 32, "its front wheels turn with the ground");
    v.SetPosition(at);
    check(!VehicleTestAccess::frontSpin(c), "and stand when it does");
    // a car under physics keeps its new place
    c.setToPhysics(true);
    const int32_t there[3] = {-7 << 12, 0, 1 << 12};
    v.SetPosition(there);
    v.SetHeading(180);
    v.GetPosition(p);
    check(!std::memcmp(p, there, sizeof p), "turning a car under physics does not move it");
    check(std::abs(c.fwd[1] + 4096) <= 2, "180 degrees point along -y");
    v.SetPosition(there, false, true);
    check(std::abs(c.fwd[0] + 4096) <= 8 && c.up[2] >= 4090, "placed upright, it faces to the right of where it did");

    // tilted, with SetAutoLevel: it spins back
    c.up[1] = 0x800; c.up[2] = 0xDDB; c.up[0] = 0;
    c.angVel[0] = c.angVel[1] = 0;
    VehicleTestAccess::settle(c);
    check(!c.angVel[0], "a tilted car is left alone");
    v.SetAutoLevel(true);
    VehicleTestAccess::settle(c);
    check(c.angVel[0] > 0 && !c.angVel[1], "with auto level it turns back up");
    c.angVel[0] = 0;
    c.up[1] = 0; c.up[2] = 0x1000;
    VehicleTestAccess::settle(c);
    check(!c.angVel[0], "an upright one does not turn");

    const int32_t mass = v.GetMass(), width = c.hx;
    v.SetProperties(2);
    check(v.GetMass() == 3 * mass && VehicleTestAccess::radius(c) == 0x1000 && c.hx == width && v.GetId() == 0,
          "another vehicle's handling in its own body");
}

static void damaging() {
    Game g;
    data(g);
    EventManager& events = gEventManager();
    events.init();
    ScriptProcess script;
    script::Vehicle v = make(g, 0);
    Vehicle& c = *v.get();
    std::string heard;
    v.WhenDamaged(script.call([&heard] { heard += 'd'; }));
    v.WhenDead(script.call([&heard] { heard += 'x'; }));
    const auto hit = [&](int type, uint32_t damage) {
        DamageTarget on;
        on.car = &c;
        Damage(g, on, DamageInfo::from(DamageInfo::LocalPlayer, 0, damage, type));
    };
    v.SetDamageTakenMultiplier(50);
    check(v.GetDamageTakenMultiplier() == 50, "the multiplier is read back");
    hit(7, 40);
    check(v.GetHealth() == 255 - 20, "at 50 percent a blast of 40 costs 20");
    frame();
    check(heard == "d", "and the script hears of the damage");
    v.SetProofs(false, false, true, false, false, false, false, false, false);
    hit(7, 40);
    frame();
    check(v.GetHealth() == 235 && heard == "d", "proof against blasts, nothing happens");
    v.SetProofs(false, true, false, false, false, false, false, false, false);
    Vehicle ram;
    const int32_t at[3] = {};
    ram.init(g.vehicleInfos[0], 0, at, 0, 0);
    const int32_t force[3] = {0, 700 << 12, 0};
    VehicleTestAccess::collide(c, force, &ram);
    check(v.GetHealth() == 235, "proof against collisions");
    v.SetProofs(false, false, false, false, false, false, false, false, false);
    v.SetPlayerDamageStatus(1);
    VehicleTestAccess::collide(c, force, &ram);
    check(v.GetHealth() == 235, "only the player hurts it: another car does not");
    v.SetPlayerDamageStatus(2);
    hit(7, 40);
    check(v.GetHealth() == 235, "the player cannot hurt it");
    VehicleTestAccess::collide(c, force, &ram);
    check(v.GetHealth() < 235 && v.IsAlive(), "another car can");
    v.SetPlayerDamageStatus(0);
    v.SetHealth(100);
    check(v.GetHealth() == 100 && v.IsSensibleForAIToUse(), "its health is set");
    v.SetHealth(0x1E);
    check(!v.IsSensibleForAIToUse(), "a car about to burn is no use");
    v.SetHealth(100);
    c.setInWater(true);
    check(v.IsInWater() && !v.IsSensibleForAIToUse(), "nor one in the water");
    c.setInWater(false);

    std::string water;
    v.WhenInWater(script.call([&water] { water += 'i'; }));
    v.WhenOutOfWater(script.call([&water] { water += 'o'; }));
    c.setInWater(true); c.setInWater(true); frame();
    c.setInWater(false); frame();
    check(water == "io", "going in and coming out are heard once each");

    std::string more;
    v.WhenSetOnFire(script.call([&more] { more += 'f'; }));
    v.WhenResprayed(script.call([&more] { more += 'r'; }));
    v.Respray();
    check(v.GetHealth() == 255, "a respray repairs it");
    Fires_SetVehicleOnFire(g, c);
    check(v.IsOnFire(), "it burns");
    Fires_SetVehicleOnFire(g, c);
    frame();
    check(more == "rf", "resprayed and set on fire, once each");

    v.BlowDoorsOff(-3);
    check(!VehicleTestAccess::pending(c, 0) && !VehicleTestAccess::pending(c, 2), "doors 0 to 2 stay on");
    check(v.SetTakenDown() && c.takenDown && !v.SetTakenDown(), "it is taken down once");

    heard.clear();
    v.SetDamageTakenMultiplier(1);
    check(v.Explode() && !v.IsAlive() && !v.Explode(), "it blows up whatever it can take, once");
    frame();
    check(heard == "xd", "the death is heard before the damage");
    heard.clear();
    v.WhenDead(script.call([&heard] { heard += 'y'; }));
    check(c.deadCallbacks.size() == 1, "a dead car takes no more death watches");

    script::Vehicle later = make(g, 0);
    later.WhenDead(script.call([&heard] { heard += 'z'; }));
    Vehicle& l = *later.get();
    later.Release();
    l.setHealth(0, false);
    frame();
    check(l.dead() && heard.empty(), "a car let go tells its script nothing");
}

static void seatsAndDoors() {
    Game g;
    data(g);
    script::Vehicle v = make(g, 0), bike = make(g, 1);
    check(v.GetNumberOfSeats() == 2 && v.GetNumberOfFreeSeats() == 2 && !v.HasDriver(), "an empty car");
    const uint32_t cop = script::CreatePedInVehicle(g, 10, v, -1);
    const uint32_t mate = script::CreatePedInVehicle(g, 1, v, -1);
    check(cop && mate && v.GetDriver() == cop && v.GetPedInSeat(1) == mate && v.HasDriver() && !v.HasFreeSeat(),
          "peds take the first free seats");
    check(v.get()->driverIsCop(), "a cop drives it");
    const size_t people = g.peds.peds.size();
    check(!script::CreatePedInVehicle(g, 1, v, -1) && !script::CreatePedInVehicle(g, 1, v, 1) && g.peds.peds.size() == people,
          "no seat, no ped");
    check(v.SetDoorsLocked(true) && v.get()->doorsLocked && v.SetDoorsLocked(false) && !v.get()->doorsLocked, "its doors lock");
    check(!bike.SetDoorsLocked(true) && !bike.get()->doorsLocked, "a bike has none");
    g.task.op = Game::CarTask::OpenDoor;
    g.task.car = 0;
    check(!v.SetDoorsLocked(true) && !v.get()->doorsLocked, "nor do they lock while the player gets in");
    g.task = Game::CarTask{};
    bike.CanFallOffBike(false);
    v.CanFallOffBike(true);
    check(!bike.get()->canFallOff && !v.get()->canFallOff, "CanFallOffBike is for bikes");
    v.CanFallOffVehicle(true);
    check(v.get()->canFallOff, "CanFallOffVehicle for any");
    v.SetHotWireMode(2);
    check(v.GetHotWireMode() == 2 && v.get()->needsHotwiring(), "it is to be hotwired");
    v.ActivateRoofLights(true);
    v.SetHazards(true);
    check(v.AreRoofLightsActive() && v.get()->hazards, "its lights are on");
}

static void orders() {
    Game g;
    data(g);
    script::Vehicle v = make(g, 0), lead = make(g, 0);
    const int32_t at[3] = {0, 0, 0}, near[3] = {0, 1 << 12, 0}, far[3] = {0, 100 << 12, 0};
    v.SetPosition(at);
    check(!v.SetGoTo(far, true, false, 0, 0x28000, 0x1000) && !v.SetWandering(0x21, 0x1000) &&
          !v.SetTempAction(DirectVehicleControl::BrakeStop, 5) && !v.SetStop(false), "nobody is there to take an order");
    driver(g, v);
    v.SetSpeed(20);
    check(v.SetGoTo(near, false, false, 0, 0x28000, 0x1000) && v.get()->physicsActive() && v.get()->engineOn, "an order is taken");
    const uint32_t uid = v.uid();
    Vehicle::Controls y = g.carControls(*v.get());
    check(y.throttle == -0x1000 && !g.carGoTos.count(uid), "at its target it brakes and is done");
    y = g.carControls(*v.get());
    check(!y.throttle && !g.traffic.drivingAway(uid), "held by its script, it then idles");

    check(v.SetGoTo(near, true, false, 0, 0x28000, 0x1000), "told to keep going");
    g.carControls(*v.get());
    check(g.carGoTos.count(uid) == 1, "it does");
    check(v.SetTempAction(DirectVehicleControl::BrakeStop, 2) && g.carGoTos.count(uid) == 1, "a temporary action goes over its order");
    check(v.SetStop(false) && !g.carGoTos.count(uid) && g.directControls.count(uid) == 1, "a stop replaces it");
    check(v.SetGoTo(lead, true, false, 0, 0x28000, 0x1000) && !g.directControls.count(uid), "and a goto the stop");
    v.get()->vel[1] = 9 << 12;
    check(v.SetStop(true) && !v.get()->vel[1] && !g.carGoTos.count(uid), "stopped now, it stands");
    v.SetGoTo(far, true, false, 0, 0x28000, 0x1000);
    v.ClearAllOrders();
    check(!g.carGoTos.count(uid) && !g.carControls(*v.get()).throttle, "without orders it idles");

    v.SetSpeed(33);
    v.SetGoTo(far, true, false, 0, 0x28000, 0x1000);
    check(v.SetWandering(0x21, 0x1000) && g.traffic.drivingAway(uid) && !g.carGoTos.count(uid), "it wanders with the traffic");
    v.SetGoTo(near, false, false, 0, 0x28000, 0x1000);
    check(!g.traffic.drivingAway(uid), "a goto takes it back");
    v.Release();
    for (Vehicle& c : g.cars) if (c.uid == uid) g.carControls(c);
    check(g.traffic.drivingAway(uid) && !g.carGoTos.count(uid), "let go of, it wanders once its order is done");
}

int main() {
    gEventManager().init();
    lifetime();
    placing();
    damaging();
    seatsAndDoors();
    orders();
    return failures ? 1 : 0;
}
