// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// A mission garage at work on synthetic garages (port/game/script/missiongarage.h): the door, the controls, where the car
// ends up and what the script hears; a respray made free; and a mission's deadline by the city's clock (script/scriptclock.h).
#define SDL_MAIN_HANDLED
#include "game.h"
#include "script/scriptclock.h"
#include "script/vehicle.h"
#include "script/world.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

static int failures;
static void check(bool ok, const char* why) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; } }

static constexpr int32_t U = 4096;
static const int32_t kDoor[3] = {100 * U, 0, 0};

static void data(Game& g) {
    g.vehicleInfos.resize(0x44);
    std::memset(g.vehicleInfos.data(), 0, g.vehicleInfos.size() * sizeof(VehicleInfo));
    for (VehicleInfo& v : g.vehicleInfos) {
        const auto s16 = [&](int at, int value) { const int16_t x = (int16_t)value; std::memcpy(v.raw + at, &x, 2); };
        const auto s32 = [&](int at, int32_t value) { std::memcpy(v.raw + at, &value, 4); };
        s16(0x28, 2 << 12); s16(0x2A, 4 << 12); s16(0x2C, 1 << 12); s16(0x38, 0x800);
        s32(0x50, 1 << 12); s32(0x10C, 2);
    }
    const int32_t points[3][3] = {{-900 * U, 0, 0}, {kDoor[0], kDoor[1], 0}, {900 * U, 0, 0}};
    std::vector<uint8_t> doors(48), table(456);
    std::memcpy(table.data(), "CTWGAR01", 8);
    for (int i = 0; i < 3; ++i) std::memcpy(&doors[i * 16], points[i], 12);
    for (int i = 0; i < 27; ++i) {
        const int32_t type = i == 1 ? 3 : i == 0 ? 0 : 2;
        std::memcpy(&table[24 + i * 16], points[i % 3], 12);
        std::memcpy(&table[36 + i * 16], &type, 4);
    }
    check(g.garages.load(doors) && g.scriptGarages.load(table, g.garages), "synthetic garages");
}

static void frames(Game& g, int n) {
    while (n-- > 0) {
        ++g.frame;
        ++gEventManager().frameCounter;
        gEventManager().process();
        g.missionGarages.update(g);
        g.garages.process();
        g.script.process(g);
    }
}

static void place(Game& g, const script::Vehicle& v, int32_t y, int heading = 0) {
    const int32_t at[3] = {kDoor[0], y, 0};
    v.SetPosition(at);
    v.SetHeading(heading);
    std::copy(at, at + 3, g.player.pos);
}

static script::Vehicle driving(Game& g, int id) {
    script::VehicleType type;
    type.Load(g, id);
    script::Vehicle v = script::CreateVehicle(g, type);
    g.playerCar = (int)(v.get() - g.cars.data());
    g.playerSeat = 0;
    v.get()->seatUser[0] = -2;
    g.player.hidden = true;
    return v;
}

static void garage() {
    gEventManager().init();
    Game g;
    data(g);
    ScriptProcess script;
    const script::WorldImpl w = script::World(g);
    script::Vehicle v = driving(g, 0x1C);
    place(g, v, -60 * U);
    int inside = 0, done = 0;
    const CallBack onDone = script.call([&] { ++done; }), onInside = script.call([&] { ++inside; });
    frames(g, 10);
    check(!g.missionGarages.handles(1) && !w.SetMissionGarageCallBack(kDoor, onDone, v, onInside), "a locked garage is nobody's");
    check(w.SetMissionGarageLocked(kDoor, false), "unlocked");
    frames(g, 5);
    check(g.missionGarages.handles(1) && w.SetMissionGarageCallBack(kDoor, onDone, v, onInside), "unlocked and near, it is looked after");

    place(g, v, -6 * U);
    frames(g, 3);
    check(g.garages.state(1) == Garages::kOpening && g.exitCarDisabled && v.get()->autoLevel, "it opens for the car in front, and he stays in");
    g.enterOrExit();
    check(g.task.op == Game::CarTask::None, "the enter and exit button does nothing there");
    frames(g, 30);
    check(g.garages.state(1) == Garages::kOpen && !inside && !g.cutscene, "open, it waits for him to drive in");
    place(g, v, 4 * U);
    v.SetHealth(10);
    frames(g, 2);
    check(inside == 1 && !done && g.cutscene && v.GetHealth() == 0x23, "inside, the garage has the controls and the script hears");
    check(g.scriptDrive == v.uid() && g.carGoTos.count(v.uid()) == 1 && v.get()->scriptSpeed == 6, "and he is driven on");
    frames(g, 57);
    check(!done && g.carGoTos.count(v.uid()) == 1, "for sixty frames");
    frames(g, 4);
    int32_t at[3], centre[3];
    v.GetPosition(at);
    g.garages.insidePosition(1, centre);
    check(at[0] == centre[0] && at[1] == centre[1] && at[2] == 0 && !g.carGoTos.count(v.uid()), "then the car stands on its spot");
    check(g.garages.state(1) == Garages::kClosing && !done, "the door shuts first");
    frames(g, 30);
    check(done == 1 && g.garages.state(1) == Garages::kShut && !g.cutscene, "and the script hears when it has");

    w.SetMissionGarageLocked(kDoor, true);
    check(!g.missionGarages.handles(1) && !g.exitCarDisabled, "locked, nobody looks after it and he can get out");
}

static void heldOpenAndWrongCar() {
    gEventManager().init();
    Game g;
    data(g);
    ScriptProcess script;
    const script::WorldImpl w = script::World(g);
    script::Vehicle v = driving(g, 0x1C);
    int done = 0;
    const CallBack onDone = script.call([&] { ++done; });
    // back to front, with the script holding the door open
    place(g, v, -6 * U, 180);
    w.SetMissionGarageLocked(kDoor, false);
    frames(g, 5);
    w.SetGarageOpenForCutscene(kDoor, true);
    w.SetMissionGarageCallBack(kDoor, onDone, v, {});
    frames(g, 40);
    place(g, v, 4 * U, 180);
    frames(g, 2);
    check(g.directControls.count(v.uid()) == 1 && g.directControls.at(v.uid()).action() == DirectVehicleControl::Reverse,
          "back to front, he is backed in");
    Vehicle::Controls yoke;
    g.directControls.at(v.uid()).process(*v.get(), 0, yoke);
    check(yoke.throttle == -0x1000 && !yoke.steer, "straight, in full reverse");
    frames(g, 60);
    check(done == 1 && g.garages.state(1) == Garages::kOpen && std::abs(v.GetHeading() - 180) <= 1, "held open, the door does not shut");

    // another car than the one it takes
    script::Vehicle other = driving(g, 0x1D);
    place(g, other, -6 * U);
    w.SetMissionGarageLocked(kDoor, true);
    w.SetMissionGarageLocked(kDoor, false);
    frames(g, 5);
    w.SetMissionGarageCallBack(kDoor, onDone, v, {});
    frames(g, 40);
    place(g, other, 4 * U);
    frames(g, 62);
    check(done == 1 && g.directControls.count(other.uid()) == 1 && g.cutscene, "the wrong car is sent out again");
    frames(g, 26);
    check(done == 1 && !g.cutscene, "and he has the controls back");
    // far away the garage is let go of
    const int32_t far[3] = {500 * U, 0, 0};
    other.SetPosition(far);
    std::copy(far, far + 3, g.player.pos);
    frames(g, 6);
    check(!g.missionGarages.handles(1) && !g.exitCarDisabled, "far away it is let go of");
    w.SetAllMissionGaragesLocked();
    check(g.scriptGarages.closest(kDoor, true, false, 3, 0xE10) == -1, "all locked");
}

// WorldImpl::SetGaragesFree counts for a Pay 'n' Spray from when he comes near it
static void freeRespray() {
    gEventManager().init();
    Game g;
    data(g);
    const script::WorldImpl w = script::World(g);
    script::Vehicle v = driving(g, 0x1C);
    const auto at = [&](int32_t x) {
        const int32_t to[3] = {x, 0, 0};
        v.SetPosition(to);
        std::copy(to, to + 3, g.player.pos);
        frames(g, 6);
        g.processPlayerInVehicle();
    };
    g.money = 1000;
    v.SetHealth(100);
    at(900 * U);
    check(g.money == 800 && v.GetHealth() > 100, "a respray costs two hundred");
    w.SetGaragesFree(true, false);
    at(850 * U);
    at(900 * U);
    check(g.money == 600, "made free while he is near it, it still does");
    at(500 * U);
    g.money = 0;
    v.SetHealth(100);
    at(900 * U);
    check(g.money == 0 && v.GetHealth() > 100, "come back to, it costs nothing, even with nothing to pay");
    w.SetGaragesFree(false, false);
    at(500 * U);
    g.money = 1000;
    at(900 * U);
    check(g.money == 800, "and the price is back afterwards");
}

static void deadline() {
    gEventManager().init();
    Game g;
    ScriptProcess script;
    int expired = 0;
    const auto at = [&](int32_t t) {
        g.world.timeCycle().setTime((uint32_t)t);
        for (int i = 0; i < 31; ++i) { ++gEventManager().frameCounter; gEventManager().process(); }
    };
    script::ScriptClock c;
    g.world.timeCycle().setTime(20 * U + 0x100);
    c.Init(g, 6 * U);
    check(c.end() == 2 * U + 0x400, "from 20:03 six hours are up at 2:15");
    c.AddMessage(1, 5 * U);
    c.Start(script.call([&] { ++expired; }));
    at(20 * U + 0x500);
    at(23 * U);
    check(!expired && !g.hudText.isObjectiveBeingDisplayed(), "three hours on nothing has happened");
    at(1 * U + 0x3FF);
    check(!expired, "the day turning does not end it");
    at(2 * U + 0x3FF);
    check(!expired, "nor the last minute");
    at(2 * U + 0x400);
    check(expired == 1, "the time is up on the quarter");
    at(3 * U);
    check(expired == 1, "once");

    g.world.timeCycle().setTime(23 * U + 0xD00);
    c.Init(g, 1 * U);
    c.Start(script.call([&] { ++expired; }));
    at(23 * U + 0xF00);
    at(0x800);
    at(3 * U);
    check(expired == 1, "started in the last quarter of the day it waits for a twenty-fifth hour, as the original does");
    g.world.timeCycle().setTime(10 * U);
    c.Init(g, 1 * U);
    c.Start(script.call([&] { ++expired; }));
    at(10 * U + 0x500);
    c.Cleanup();
    at(15 * U);
    check(expired == 1, "cleaned up, it is over");

    // his car is resprayed as the time runs out
    data(g);
    script::Vehicle v = driving(g, 0x1C);
    g.world.timeCycle().setTime(10 * U);
    c.Init(g, 1 * U);
    c.Start(script.call([&] { ++expired; }));
    at(10 * U + 0x500);
    v.get()->respray();
    ++gEventManager().frameCounter;
    gEventManager().process();
    at(15 * U);
    check(expired == 1, "a respray holds the clock's hand");
    for (int i = 0; i < 6; ++i) at(15 * U);
    check(expired == 2, "for six seconds");
}

int main() {
    garage();
    heldOpenAndWrongCar();
    freeRespray();
    deadline();
    if (!failures) std::printf("mission_garage_test: all passed\n");
    return failures ? 1 : 0;
}
