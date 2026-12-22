// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The scripts' pursuit cars on synthetic roads and tables: made out of sight, chasing a player nobody wants, taken down,
// replaced and let go; and the watch on a target the player must not lose.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "random.h"
#include "script/pursuit.h"
#include "weapons.h"
#include <SDL.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

static int failures;
static void check(bool ok, const char* why) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; } }

struct PedsTestAccess {
    static void records(Pedestrians& peds) {
        peds.records_.clear();
        peds.firstRecord_.assign(0xF, 0);   // (type 0xB from record 0, 0xE from record 2)
        peds.firstRecord_[0xE] = 2;
        for (int type : {0xB, 0xE}) for (int sub : {0, 1}) {
            Pedestrians::Record r{};
            r.type = (uint8_t)type;
            r.subtype = (uint8_t)sub;
            peds.records_.push_back(r);
        }
    }
};
struct VehicleTestAccess {
    static int32_t mass(const Vehicle& v) { return v.mass_; }
    static int32_t torque(const Vehicle& v) { return v.maxTorque_; }
    static int32_t spin(const Vehicle& v) { return v.tyre_[0].spin; }
};
struct TrafficTestAccess {
    static void setup(Game& g, const std::string& props) {
        g.roads.nodes_ = {{0, 4, 0, 0, 0, 0}, {1, 4, 0, 800, 0, 0}, {2, 4, 0, 1600, 0, 0}};
        g.roads.links_ = {1, 2, 0};
        g.localArea.roadLinks_ = {{{0, 0, 1, 0}, {0, 0, 0, 0}, 100 * 4096, 0, 4096}};
        check(g.traffic.drivingProps_.load(props), "the synthetic driving table loads");
    }
    static Vehicle::Controls controls(const Game& g, uint32_t uid) { return g.traffic.drivers_.at(uid).controls; }
    static bool chasing(const Game& g, uint32_t uid) { return g.traffic.drivers_.at(uid).pursuit.active; }
    static int speedValue(const Game& g, uint32_t uid) { return g.traffic.drivers_.at(uid).speedValue; }
    static void stuck(Game& g, uint32_t uid, bool on) { g.traffic.drivers_.at(uid).stuck = on; }
    static void enforce(Game& g, uint32_t uid) {
        for (Vehicle& v : g.cars) if (v.uid == uid) g.traffic.enforce(g, v, g.traffic.drivers_.at(uid));
    }
};

static VehicleInfo info(int32_t mass, int32_t torque) {
    VehicleInfo i{};
    const auto s16 = [&](int off, int16_t n) { std::memcpy(i.raw + off, &n, 2); };
    const auto s32 = [&](int off, int32_t n) { std::memcpy(i.raw + off, &n, 4); };
    s16(0x28, 2 * 4096); s16(0x2A, 4 * 4096); s16(0x2C, 4096);
    s32(0x50, mass); s32(0x60, 40 * 4096); s32(0x64, torque); s32(0x10C, 4);
    return i;
}

static void drivingTable(const std::filesystem::path& file) {
    std::ofstream out(file, std::ios::binary);
    out.write("CTWDRIV3", 8);
    int8_t gears[103][5][2]{};
    out.write((const char*)gears, sizeof gears);
    const uint16_t first[4] = {124, 130, 0, 0}, second[4] = {90, 95, 0, 0};
    const int32_t steer[10][2] = {{4096, -2048}, {2048, -4096}};
    out.write((const char*)first, sizeof first); out.write((const char*)second, sizeof second);
    out.write((const char*)steer, sizeof steer);
    const int32_t offsets[15][2]{}, speeds[5] = {0, 4, 6, 15, 120};
    int32_t next[30]{};
    int64_t remap[8]{};
    for (int i = 0; i < 8; ++i) remap[i] = i;
    out.write((const char*)offsets, sizeof offsets); out.write((const char*)next, sizeof next);
    out.write((const char*)remap, sizeof remap); out.write((const char*)speeds, sizeof speeds);
}

static void weaponTable(const std::filesystem::path& file) {
    WeaponTables w{};
    for (int32_t& life : w.traceLife) life = 3;
    for (int type : {5, 8}) { w.info[type].maxAmmo = 100; w.info[type].clip = 3; w.info[type].slot = type == 5 ? 2 : 3; }
    std::ofstream out(file, std::ios::binary);
    out.write("CTWWPN01", 8);
    out.write((const char*)w.info, sizeof w.info);
    out.write((const char*)w.defaultAmmo, sizeof w.defaultAmmo);
    out.write((const char*)w.traceLife, sizeof w.traceLife);
}

static Vehicle* find(Game& g, uint32_t uid) { for (Vehicle& v : g.cars) if (v.uid == uid) return &v; return nullptr; }

static void world(Game& g, const std::string& props) {
    RandInit(0);
    TrafficTestAccess::setup(g, props);
    PedsTestAccess::records(g.peds);
    g.vehicleInfos.assign(0x3A, info(4096, 4 * 4096));
    g.vehicleInfos[0x39] = info(3 * 4096, 9 * 4096);
    const int32_t eye[3] = {1000 * 4096, 1000 * 4096, 10 * 4096};
    g.view.set(eye, 0, 0xC000, 1024, 768);
    g.player.pos[0] = 30 * 4096; g.player.pos[1] = g.player.pos[2] = 0;
    std::fill(g.player.vel, g.player.vel + 3, 0);
    g.player.setHeading(0);
    g.sectors.setAdditionalAreas({{0, 62 * 4096, 0}});   // (the road's lanes lie on both sides of a sector's edge)
    g.frame = 1000;
}

template <class Script> static void frames(Game& g, Script& s, int n) {
    for (int i = 0; i < n; ++i) {
        ++g.frame;
        ++gEventManager().frameCounter;
        gEventManager().process();
        s.tick(g);
    }
}

static void pretendCar(const std::string& props) {
    Game g; world(g, props);
    script::PretendCopCar script;
    script.setAutoCreate(g, 3, 0xE, 3, 0x5A, false);
    script.setWeapon(5);
    script.setBurstTime(0xF);
    script.setFireChance(0x1E);
    check(!script.vehicleUid(), "no car is made before its wait is over");
    frames(g, script, 20);
    uint32_t uid = script.vehicleUid();
    Vehicle* car = find(g, uid);
    check(car && g.cars.size() == 1, "the car is made within twenty frames");
    if (!car) return;
    check(car->infoId == 3 && car->pursuitLevel == 3 && car->keep && !g.view.canSee(car->pos, 0x5000),
          "it is the car asked for, held by the script, with its own wanted level, out of sight");
    check(car->pos[1] > 60 * 4096 && car->pos[1] < 63 * 4096, "it starts on the road at the edge of the player's area");
    const Pedestrians::Ped* driver = script.cops[0].ped();
    const Pedestrians::Ped* second = script.cops[1].ped();
    check(driver && second && driver->type == 0xE && second->type == 0xE && driver->seat == 0 && second->seat == 1,
          "a driver and one more of the type asked for sit in it");
    check(driver && driver->script.on && driver->script.fire.chance == 0x1E && driver->script.fire.burstLength == 0xF &&
          driver->script.weapons && driver->script.weapons->current() && driver->script.weapons->current()->type == 5, "its people are armed as the script says");
    Vehicle plain; plain.init(g.vehicleInfos[0x39], 0x39, car->pos, 0, 0);
    check(VehicleTestAccess::mass(*car) == VehicleTestAccess::mass(plain) &&
          VehicleTestAccess::torque(*car) == VehicleTestAccess::torque(plain), "it handles as vehicle 0x39");
    check(TrafficTestAccess::speedValue(g, uid) == 0x78 && TrafficTestAccess::chasing(g, uid), "it is after him from the start");

    check(g.wanted.level() == 0, "nobody wants the player");
    TrafficTestAccess::enforce(g, uid);
    check(car->pursuing && car->physicsActive() && TrafficTestAccess::controls(g, uid).throttle > 0,
          "it drives at the player all the same");

    // on foot within ten units it only says that its people would get out; the script then lets them out
    g.player.pos[0] = car->pos[0]; g.player.pos[1] = car->pos[1] - 9 * 4096;
    TrafficTestAccess::enforce(g, uid);
    check(!g.peds.find(script.cops[0].uid())->exiting, "the driver does not leave by himself");
    frames(g, script, 1);
    frames(g, script, 1);
    check(g.peds.find(script.cops[0].uid())->script.pending.kind == Pedestrians::Ped::Script::Order::ExitVehicle &&
          g.peds.find(script.cops[1].uid())->script.pending.kind == Pedestrians::Ped::Script::Order::ExitVehicle,
          "the script orders both of them out");
    for (int i = 0; i < 80; ++i) { g.peds.update(g); frames(g, script, 1); }
    check(script.cops[0].alive() && !script.cops[0].ped()->vehicle && !script.cops[1].ped()->vehicle, "both get out");
    check(script.vehicleUid() == uid, "while they are near the player the car is not replaced");
    g.player.pos[1] -= 100 * 4096;
    frames(g, script, 12);
    check(script.vehicleUid() != uid && !find(g, uid)->keep && find(g, uid)->pursuitLevel == 0,
          "once he has left them behind the old car is let go");
    script.end();
}

static void takeDownAndEnd(const std::string& props) {
    Game g; world(g, props);
    script::PretendCopCar script;
    int told = 0;
    script.onTakeDown = [&] { ++told; };
    script.setAutoCreate(g, 3, 0xE, 2, 0x5A, false);
    frames(g, script, 20);
    const uint32_t uid = script.vehicleUid();
    Vehicle* car = find(g, uid);
    check(car != nullptr, "a car to take down");
    if (!car) return;
    check(!g.signalPossibleTakeDown(*car, true), "a car that is not stamped is not taken down");
    car->stampTakeDownInfo();
    const uint32_t takeDowns = g.wanted.takeDowns();
    check(g.signalPossibleTakeDown(*car, true) && car->takenDown, "with nobody wanting the player its own level will do");
    check(told == 1 && g.wanted.takeDowns() == takeDowns, "its script is told at once, and it does not count for the police");
    frames(g, script, 20);
    check(script.vehicleUid() == uid, "its people count as near the player from the start, up to 80 units away");
    g.player.pos[1] = -100 * 4096;
    for (int i = 0; i < 10 && script.vehicleUid(); ++i) frames(g, script, 1);
    g.player.pos[1] = 0;
    check(script.vehicleUid() == 0 && !find(g, uid)->keep && find(g, uid)->pursuitLevel == 0 &&
          g.peds.find((uint32_t)find(g, uid)->seatUser[0]) && !g.peds.find((uint32_t)find(g, uid)->seatUser[0])->script.on,
          "with its people out of the player's range it is let go");
    g.cars.clear();
    g.peds.peds.clear();
    frames(g, script, 0x59);
    check(!script.vehicleUid(), "the next one waits for the respawn delay");
    frames(g, script, 3);
    const uint32_t next = script.vehicleUid();
    check(next && next != uid, "and then it comes");
    TrafficTestAccess::enforce(g, next);
    check(find(g, next)->pursuing, "after him again");

    script.end();
    check(!script.vehicleUid() && !find(g, next)->keep && !find(g, next)->pursuitLevel && !find(g, next)->pursuing,
          "the end of the script lets the car go");
    TrafficTestAccess::enforce(g, next);
    check(!find(g, next)->pursuing, "and it drives on without a thought for the player");
    g.cars.clear();
    frames(g, script, 200);
    check(g.cars.empty(), "no more are made");
}

static void stuckAndDriven(const std::string& props) {
    Game g; world(g, props);
    script::PretendCopCar script;
    script.setAutoCreate(g, 3, 0xE, 2, 0x5A, false);
    frames(g, script, 20);
    const uint32_t uid = script.vehicleUid();
    check(uid != 0, "a car to get stuck");
    if (!uid) return;
    const auto ordered = [&] { return g.peds.find(script.cops[0].uid())->script.pending.kind == Pedestrians::Ped::Script::Order::ExitVehicle; };
    g.player.pos[1] = 20 * 4096;   // (near enough for its people to count as in range)
    TrafficTestAccess::stuck(g, uid, true);
    frames(g, script, 0xEE);
    check(!ordered(), "a stuck car's people stay in it for 240 frames");
    frames(g, script, 10);
    check(ordered(), "then they get out");
    script.end();

    g.cars.clear(); g.peds.peds.clear();
    world(g, props);
    script.setAutoCreate(g, 3, 0xE, 2, 0x5A, false);
    frames(g, script, 20);
    const uint32_t taken = script.vehicleUid();
    check(taken != 0, "a car for the player to take");
    if (!taken) return;
    for (int i = 0; i < (int)g.cars.size(); ++i) if (g.cars[i].uid == taken) g.playerCar = i;
    frames(g, script, 4);
    check(find(g, taken)->pursuitLevel == 0, "the player in its car ends the chase");
    script.end();
    check(find(g, taken)->keep, "and the car stays his");
}

static void force(const std::string& props) {
    Game g; world(g, props);
    script::PretendCopForce force;
    force.setFireChance(20, 21);
    force.start(g, 3, 0xB, 2, 3, 0xB4, false);
    for (int i = 0; i < 60; ++i) {
        frames(g, force, 1);
        if (!g.cars.empty() && g.cars.size() < 2) g.cars[0].pos[1] = 300 * 4096;   // (off the only spot there is)
    }
    check(force.cars[0].vehicleUid() && force.cars[1].vehicleUid() && !force.cars[2].vehicleUid() && g.cars.size() == 2,
          "a force of two makes two cars");
    check(force.cars[0].cops[0].fireChance == 20 && force.cars[3].cops[1].fireChance == 20, "the range is a half-open one");
    force.cleanAtPoint = true;
    std::copy(g.player.pos, g.player.pos + 3, force.point);
    force.point[1] += 81 * 4096;
    frames(g, force, 6);
    check(force.cars[0].vehicleUid() != 0, "81 units from the place it goes on");
    force.point[1] -= 2 * 4096;
    frames(g, force, 6);
    check(!force.cars[0].vehicleUid() && !force.cars[1].vehicleUid() && !force.cleanAtPoint, "at the place it is over");
}

static void monitor() {
    Game g;
    std::fill(g.player.pos, g.player.pos + 3, 0);
    g.cars.emplace_back();
    g.cars[0].uid = 5;
    g.cars[0].pos[1] = 10 * 4096;
    script::PursuitMonitor m;
    int in = 0, out = 0, lost = 0;
    m.lostFrames = 30; m.distance = 50;
    m.onInRange = [&] { ++in; }; m.onOutOfRange = [&] { ++out; }; m.onLost = [&] { ++lost; };
    m.start(g, 5, true);
    check(in == 1, "the watch starts in range");
    frames(g, m, 5);
    g.cars[0].pos[1] = 50 * 4096;
    frames(g, m, 5);
    check(!out, "the distance itself is in range");
    ++g.cars[0].pos[1];
    frames(g, m, 2);
    check(out == 1 && !lost, "past it the target is out of range");
    g.cars[0].pos[1] = 0;
    frames(g, m, 40);
    check(in == 2 && !lost, "back in time it is not lost");
    g.cars[0].pos[1] = 90 * 4096;
    frames(g, m, 2);
    frames(g, m, 29);
    check(out == 2 && !lost, "it has all its frames");
    frames(g, m, 1);
    check(lost == 1 && !m.running(), "then it is lost, once and for all");
    frames(g, m, 40);
    check(lost == 1 && out == 2, "and the watch is over");
    m.start(g, 5, true);
    g.player.dead = true;
    frames(g, m, 40);
    check(lost == 1, "a dead player loses nobody");
}

int main() {
    SDL_Init(0);
    const auto dir = std::filesystem::temp_directory_path() / "ctw-pursuit-synthetic";
    std::filesystem::create_directories(dir);
    const auto props = dir / "driving_props.bin";
    drivingTable(props);
    weaponTable(dir / "weapon_tables.bin");
    check(Weapons_Init(dir.string()), "the synthetic weapon table loads");
    pretendCar(props.string());
    takeDownAndEnd(props.string());
    stuckAndDriven(props.string());
    force(props.string());
    monitor();
    std::filesystem::remove_all(dir);
    SDL_Quit();
    if (!failures) std::puts("pursuit_test: ok");
    return failures ? 1 : 0;
}
