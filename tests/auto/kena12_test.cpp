// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// KEN_A12 (port/game/missions/kena12.cpp) on a synthetic world: three cars driven into the garage pass it; a wreck, the
// clock, an arrest and a death fail it, also from inside the garage.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "script/vehicle.h"
#include "script/world.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

std::unique_ptr<Mission> Mission_Create_kena12();

static int failures;
static void check(bool ok, const std::string& why) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why.c_str()); ++failures; } }

struct GameTestAccess {
    static void arrest(Game& g) { g.arrested_ = true; }
};

static constexpr int32_t U = 4096;
static const int32_t kGarage[3] = {-1147453, -961372, 0}, kWalkOut[3] = {-1145118, -983244, 0};

struct World {
    Game g;
    uint32_t cars[3] = {0, 0, 0};

    World() {
        gEventManager().init();
        g.vehicleInfos.resize(0x44);
        std::memset(g.vehicleInfos.data(), 0, g.vehicleInfos.size() * sizeof(VehicleInfo));
        for (VehicleInfo& v : g.vehicleInfos) {
            const auto s16 = [&](int at, int value) { const int16_t x = (int16_t)value; std::memcpy(v.raw + at, &x, 2); };
            const auto s32 = [&](int at, int32_t value) { std::memcpy(v.raw + at, &value, 4); };
            s16(0x28, 2 << 12); s16(0x2A, 4 << 12); s16(0x2C, 1 << 12); s16(0x38, 0x800);
            s32(0x50, 1 << 12); s32(0x10C, 2);
        }
        const int32_t points[3][3] = {{-900 * U, 0, 0}, {kGarage[0], kGarage[1], 0}, {900 * U, 0, 0}};
        std::vector<uint8_t> doors(48), table(456);
        std::memcpy(table.data(), "CTWGAR01", 8);
        for (int i = 0; i < 3; ++i) std::memcpy(&doors[i * 16], points[i], 12);
        for (int i = 0; i < 27; ++i) {
            const int32_t type = i == 1 ? 3 : i == 0 ? 0 : 2;
            std::memcpy(&table[24 + i * 16], points[i % 3], 12);
            std::memcpy(&table[36 + i * 16], &type, 4);
        }
        check(g.garages.load(doors) && g.scriptGarages.load(table, g.garages), "synthetic garages");
        g.world.timeCycle().setTime(10 * U);
        g.mission = Mission_Create_kena12();
        g.mission->start(g);
        frames(2);   // (no sequence without the game's data: the intro is over at once)
        for (Vehicle& v : g.cars) for (int i = 0; i < 3; ++i) if (v.infoId == 0x1C + i) cars[i] = v.uid;
        check(cars[0] && cars[1] && cars[2] && g.cars.size() == 4, "the three cars and a parked one");
        check(!g.cutscene && !g.scriptCutscene, "the intro over, he has the controls");
    }
    void frames(int n) {
        while (n-- > 0) {
            ++g.frame;
            ++gEventManager().frameCounter;
            gEventManager().process();
            g.missionGarages.update(g);
            if (!g.mission->finished()) g.mission->tick(g);
            g.garages.process();
            g.script.process(g);
            g.screenFade.tick();
            g.secondaryFade.tick();
        }
    }
    int index(uint32_t uid) const { for (size_t i = 0; i < g.cars.size(); ++i) if (g.cars[i].uid == uid) return (int)i; return -1; }
    void enter(uint32_t uid) {
        g.playerCar = index(uid);
        g.playerSeat = 0;
        g.cars[g.playerCar].seatUser[0] = -2;
        g.player.hidden = true;
        std::copy(g.cars[g.playerCar].pos, g.cars[g.playerCar].pos + 3, g.player.pos);
        frames(1);
    }
    void leave() {
        g.cars[g.playerCar].seatUser[0] = -1;
        g.playerCar = -1;
        g.player.hidden = false;
        frames(1);
    }
    void drive(int32_t y) {   // on the line through the garage's door
        const int32_t at[3] = {kGarage[0], y, 0};
        g.cars[g.playerCar].setPosition(at, false);
        std::copy(at, at + 3, g.player.pos);
    }
    bool hotwire(bool success) {
        if (!g.onHotwire) return false;
        const auto cb = g.onHotwire;
        cb(success);
        return true;
    }
    int blips(int palette) const {
        return (int)std::count_if(g.blips.begin(), g.blips.end(), [&](const RadarBlip& b) { return b.palette == palette; });
    }
    int cops(bool random) const {
        return (int)std::count_if(g.peds.peds.begin(), g.peds.peds.end(),
                                  [&](const Pedestrians::Ped& p) { return p.type == 0xA && p.handles.random == random; });
    }
    // from the street into the garage, until he is put down beside the car
    void intoGarage() {
        drive(kGarage[1] - 15 * U);
        frames(40);
        check(g.missionGarages.handles(1), "near it the garage is looked after");
        check(!g.player.heededByPeds && !g.player.heededByPolice, "and nobody heeds the player there");
        drive(kGarage[1] - 6 * U);
        frames(40);
        check(g.garages.state(1) == Garages::kOpen && g.exitCarDisabled, "it opens for him");
        drive(kGarage[1] + 4 * U);
        for (int i = 0; i < 200 && g.playerCar >= 0; ++i) frames(1);
        check(g.playerCar < 0 && g.scriptWalk.on && g.player.collisionProof, "the car parked, he walks out");
    }
    void walkOut() {
        std::copy(kWalkOut, kWalkOut + 3, g.player.pos);
        g.scriptWalk.on = false;
        frames(3);
    }
};

static void passed() {
    World w;
    Game& g = w.g;
    check(w.blips(9) == 3, "the three cars are on the radar");
    check(g.cars[w.index(w.cars[0])].hotwireClass == 2 && g.cars[w.index(w.cars[2])].hotwireClass == 3 &&
          !g.cars[w.index(w.cars[1])].needsHotwiring(), "two of them have to be hot-wired");
    check(g.cars[w.index(w.cars[0])].damagePercent == 0x32, "they take half the damage");

    for (Vehicle& v : g.cars) if (v.infoId == 0x12) { w.enter(v.uid); break; }
    check(w.blips(9) == 3 && !g.onHotwire, "another car is none of the script's business");
    w.leave();
    check(g.player.heededByPeds && g.player.heededByPolice, "far from the garage he is heeded");

    // the first: hot-wired, left once, taken again
    w.enter(w.cars[0]);
    check(w.blips(9) == 0 && w.hotwire(true) && w.blips(9) == 0, "in it the cars go off the radar, and it is hot-wired");
    check(g.blips.size() == 1 && g.blips[0].marker == script::kChevron, "the garage is shown");
    w.leave();
    check(w.blips(9) == 3 && g.blips.size() == 3, "out of it the cars are shown again");
    w.enter(w.cars[0]);
    check(!g.onHotwire && g.blips.size() == 1, "it needs no hot-wiring twice");
    w.intoGarage();
    check(g.blips.empty(), "the garage goes off the radar");
    w.walkOut();
    check(w.index(w.cars[0]) < 0 && !g.player.collisionProof && !g.missionGarages.handles(1), "delivered, the car is gone and the garage locked");
    check(w.blips(9) == 2 && g.mission->outcome() == Mission::kRunning, "two are left");

    // the second needs none
    w.enter(w.cars[1]);
    check(!g.onHotwire && g.blips.size() == 1, "the second is open");
    w.intoGarage();
    w.walkOut();
    check(w.blips(9) == 1, "one is left");

    // the third: it goes wrong, and the policemen come
    w.enter(w.cars[2]);
    check(w.cops(false) == 0 && w.hotwire(false), "the third is hot-wired");
    check(w.cops(false) == 2 && g.doors.size() == 1, "it goes wrong: two policemen and their door");
    w.frames(0x2E);
    for (Pedestrians::Ped& p : g.peds.peds) if (p.type == 0xA) check(p.body.collisionProof, "they come through the door");
    const int32_t targets[2][3] = {{1174446, -2752389, 0}, {1180999, -2744279, 0}};
    int n = 0;
    for (Pedestrians::Ped& p : g.peds.peds) if (p.type == 0xA && n < 2) { std::copy(targets[n], targets[n] + 3, p.body.pos); ++n; }
    w.frames(3);
    check(w.cops(true) == 2, "outside they are the city's");
    w.intoGarage();
    w.walkOut();
    check(g.mission->outcome() == Mission::kRunning && g.blips.empty(), "all three are in");
    w.frames(0x3E);
    check(g.mission->outcome() == Mission::kPassed, "and it is passed");
    check(g.player.heededByPeds && g.player.heededByPolice, "the ignoring over with it");
    check(g.doors.size() == 1, "its door is there until the script goes");
    g.mission.reset();
    check(g.doors.empty() && g.cars.empty(), "what the script held goes with it");
}

static void wrecked() {
    World w;
    w.enter(w.cars[1]);
    script::Vehicle(w.g, w.g.cars[w.index(w.cars[0])]).Explode();
    w.frames(3);
    check(w.g.mission->outcome() == Mission::kFailed, "a wrecked car fails it");
    check(w.g.blips.empty() && w.index(w.cars[2]) >= 0 && !w.g.cars[w.index(w.cars[2])].keep, "the others stay in the city");
}

static void outOfTime() {
    World w;
    w.g.world.timeCycle().setTime(10 * U + 0x500);
    w.frames(62);
    w.g.world.timeCycle().setTime(16 * U + 0x3FF);
    w.frames(31);
    check(w.g.mission->outcome() == Mission::kRunning, "until a quarter past four there is time");
    w.g.world.timeCycle().setTime(16 * U + 0x400);
    w.frames(31);
    check(w.g.mission->outcome() == Mission::kFailed, "then there is none");
}

static void outOfTimeInside() {
    World w;
    w.g.world.timeCycle().setTime(10 * U + 0x500);
    w.frames(62);
    w.enter(w.cars[1]);
    w.intoGarage();
    w.g.world.timeCycle().setTime(17 * U);
    for (int i = 0; i < 40 && !w.g.screenFade.fading(); ++i) w.frames(1);
    check(w.g.screenFade.fading() && w.g.mission->outcome() == Mission::kRunning, "inside the garage it goes dark first");
    w.frames(20);
    check(std::abs(w.g.player.pos[0] - kWalkOut[0]) < U && std::abs(w.g.player.pos[1] - kWalkOut[1]) < U && !w.g.scriptWalk.on,
          "he is put in front of it");
    w.frames(100);
    check(w.g.mission->outcome() == Mission::kFailed && !w.g.cutscene && w.g.screenFade.level() == 0, "light again, it has failed");
}

static void deadOrBusted() {
    { World w; w.g.player.dead = true; w.frames(1); check(w.g.mission->outcome() == Mission::kFailed, "his death fails it"); }
    { World w; GameTestAccess::arrest(w.g); w.frames(1); check(w.g.mission->outcome() == Mission::kFailed, "his arrest fails it"); }
    {
        World w;
        w.enter(w.cars[2]);
        w.leave();
        check(w.cops(false) == 2 && w.g.doors.empty(), "the third left alone brings the policemen too");
        w.g.mission.reset();
        check(w.g.blips.empty() && w.cops(false) == 0, "stopped in the middle nothing of it stays");
    }
}

int main() {
    passed();
    wrecked();
    outOfTime();
    outOfTimeInside();
    deadOrBusted();
    if (!failures) std::printf("kena12_test: all passed\n");
    return failures ? 1 : 0;
}
