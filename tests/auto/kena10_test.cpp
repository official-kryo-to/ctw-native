// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// KEN_A10 on a synthetic world, without its sequences or a map: from its start to passed through every state, and each way
// to fail it. Then the shared pieces it brought: an order to follow a car at an offset and the two turns to the right.
#define SDL_MAIN_HANDLED
#include "driving.h"
#include "game.h"
#include "random.h"
#include "script/kena10_scenes.h"
#include "straightline.h"
#include "weapons.h"
#include <SDL.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

static int failures;
static void check(bool ok, const char* why) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; } }

std::unique_ptr<Mission> Mission_Create_kena10();

struct PedsTestAccess {
    static void records(Pedestrians& peds) {
        peds.records_.clear();
        peds.firstRecord_.assign(0xF, 0);
        for (int type : {6, 0xA, 0xB, 0xC, 0xE}) {
            peds.firstRecord_[(size_t)type] = (int)peds.records_.size();
            for (int sub = 0; sub < (type == 6 ? 9 : 2); ++sub) {
                Pedestrians::Record r{};
                r.type = (uint8_t)type;
                r.subtype = (uint8_t)sub;
                peds.records_.push_back(r);
            }
        }
    }
};

namespace {
std::filesystem::path dir;

VehicleInfo info() {
    VehicleInfo i{};
    const auto s16 = [&](int off, int16_t n) { std::memcpy(i.raw + off, &n, 2); };
    const auto s32 = [&](int off, int32_t n) { std::memcpy(i.raw + off, &n, 4); };
    s16(0x28, 2 * 4096); s16(0x2A, 4 * 4096); s16(0x2C, 4096);
    s32(0x50, 4096); s32(0x60, 40 * 4096); s32(0x64, 4 * 4096); s32(0x10C, 4);
    return i;
}

void tables() {
    WantedTables w;
    // (one star is given a rating of 0x50, which has to be above its threshold)
    for (int l = 0; l < 8; ++l) w.levels[l].threshold = (uint16_t)(l < 2 ? l * 40 : l * 100);
    for (int32_t& t : w.takeDownsPerCopCar) t = 1;
    std::ofstream out(dir / "wanted_tables.bin", std::ios::binary);
    out.write("CTWWANT1", 8);
    out.write((const char*)w.levels, sizeof w.levels);
    out.write((const char*)w.crimes, sizeof w.crimes);
    out.write((const char*)w.copCarCrimes, sizeof w.copCarCrimes);
    for (const auto* t : {&w.takeDownsPerCopCar, &w.ratingToSubtractOnReachingMaxLevel, &w.takeDownHealth, &w.copMaxCarsInCar,
                          &w.copMaxCarsOnFoot, &w.copMultiplierInCar, &w.copMultiplierOnFoot, &w.ramBlockPercent,
                          &w.flipPercent, &w.targetSpeedMult, &w.probationaryHidePercent, &w.arrivalOffsetMultiplier})
        out.write((const char*)*t, sizeof *t);
    out.write((const char*)&w.failedProbationFramesPerMinusTakedown, 4);
}

void world(Game& g) {
    RandInit(0);
    PedsTestAccess::records(g.peds);
    g.vehicleInfos.assign(0x66, info());
    check(g.wanted.init(dir.string()), "the synthetic wanted tables load");
    g.player.pos[0] = 0x14A000; g.player.pos[1] = -0x3D000; g.player.pos[2] = 0;
    g.player.setHeading(0);
    g.frame = 1000;
}

struct Play {
    std::unique_ptr<Game> game = std::make_unique<Game>();
    Game& g = *game;
    std::unique_ptr<Mission> mission = Mission_Create_kena10();
    bool sawChase = false, sawLing = false;   // the player beside a driver, Ling in the car, while a scene played
    Play() {
        world(g);
        g.actStructure.setOnMission(g, true);
        g.cutscene = g.scriptCutscene = true;   // (as a halo leaves it)
        mission->start(g);
    }
    // the parts of Game::tick a script needs
    void frame() {
        ++g.frame;
        ++gEventManager().frameCounter;
        gEventManager().process();
        if (!mission->finished()) mission->tick(g);
        g.updateWanted();
        g.screenFade.tick();
        g.secondaryFade.tick();
        g.script.process(g);
        if (g.playerCar >= 0) {
            const Vehicle& c = g.cars[(size_t)g.playerCar];
            std::copy(c.pos, c.pos + 3, g.player.pos);
            sawChase |= c.infoId == 0x5E && g.playerSeat == 1 && c.seatUser[0] > 0;
        }
        for (const auto& p : g.peds.peds) sawLing |= p.type == 6 && p.subtype == 8 && p.vehicle && p.seat == 1;
    }
    void frames(int n) { while (n-- > 0) frame(); }
    template <class F> bool until(F done, int limit = 600) {
        for (int i = 0; i < limit; ++i) { if (done()) return true; frame(); }
        return done();
    }
    Vehicle* kennys() { for (Vehicle& v : g.cars) if (v.infoId == 0x65) return &v; return nullptr; }
    void enter() { script::ScriptPlayer{g}.WarpIntoVehicle(kennys()->uid, 0); }
    void leave() { g.pullPlayerOutOfCar(); }
    void drive(int32_t x, int32_t y) {
        const int32_t at[3] = {x, y, 0};
        kennys()->setPosition(at, false);
    }
    const RadarBlip* blip(int32_t x, int32_t y) {
        for (const RadarBlip& b : g.blips) if (b.pos[0] == x && b.pos[1] == y) return &b;
        return nullptr;
    }
    const RadarBlip* carBlip() { for (const RadarBlip& b : g.blips) if (b.entity == kennys()->uid) return &b; return nullptr; }
    int count(int model) { int n = 0; for (const Vehicle& v : g.cars) n += v.infoId == model; return n; }

    void toTheCar() {
        check(until([&] { return !g.scriptCutscene; }) && kennys(), "the intro brings the car and gives the controls back");
        frame();
        check(kennys()->pos[0] == 0x147A3D && kennys()->pos[1] == -0x2C999 && kennys()->damagePercent == 0x4B,
              "Kenny's car stands in the street, sturdier than most");
        check(g.wanted.maxLevel() == 1 && g.wanted.multiplier() == 5 && carBlip(), "one star at most, and the car is marked");
        enter();
        frames(3);
        check(!carBlip() && blip(-0x31599, -0x1D65C2), "in it, Ling's place is marked instead");
    }
    void toLings() {
        toTheCar();
        drive(-0x31599, -0x1D65C2);
        check(until([&] { return g.scriptCutscene; }, 5), "arriving starts the scene");
        check(until([&] { return !g.scriptCutscene; }, 900), "which ends");
        frames(3);
    }
};
const int32_t kHome[2] = {0x13B6B8, 0x1907A};
}

static void passed() {
    Play p;
    Game& g = p.g;
    p.toTheCar();
    p.leave();
    p.frames(3);
    check(p.carBlip() && !p.blip(-0x31599, -0x1D65C2), "out of the car, the car is marked again");
    p.enter();
    p.frames(3);
    check(!p.carBlip() && p.blip(-0x31599, -0x1D65C2), "and back in it, Ling's");

    p.drive(0xA82B8, -0x7D547);
    p.frames(4);
    check(p.count(0x41) == 1 && p.count(0x42) == 1 && p.count(0x52) == 1 && p.count(0x54) == 1,
          "the four cars of the incidental event drive the road to Ling's");
    for (const Vehicle& v : g.cars)
        if (v.infoId == 0x54) check(v.doorsLocked && v.playerDamageOnly && v.seatUser[0] > 0 && g.carGoTos.count(v.uid),
                                    "locked, driven and after the one in front");
    p.drive(-0x31599, -0x1D65C2);
    check(p.until([&] { return g.scriptCutscene; }, 5), "arriving starts the scene");
    check(p.until([&] { return !g.scriptCutscene; }, 900), "which ends");
    check(p.sawChase && p.sawLing, "Ling got in, and the player rode in the chase");
    p.frames(3);
    check(p.kennys() && g.playerCar >= 0 && &g.cars[(size_t)g.playerCar] == p.kennys() && g.playerSeat == 0,
          "the player is back at the wheel of Kenny's car");
    check(p.count(0x5E) == 0 && p.count(0x12) == 1, "the chase's cars are gone, one police car stands at Ling's");
    int ling = 0, cops = 0;
    for (const auto& ped : g.peds.peds) { ling += ped.type == 6; cops += ped.type == 0xA; }
    check(ling == 0 && cops == 2, "with its two policemen");
    check(g.wanted.level() == 2 && g.wanted.maxLevel() == 2, "the player has two stars");

    p.leave();
    p.frames(3);
    check(p.carBlip(), "out of the car while wanted, the car is marked");
    p.enter();
    p.frames(3);
    check(!p.carBlip() && !p.blip(kHome[0], kHome[1]), "back in it he still has the police to lose");

    g.wanted.scriptSetLevel(0, false, false, true);   // a respray: the stars flash for a while
    p.frames(3);
    check(g.wanted.onProbation() && !p.blip(kHome[0], kHome[1]), "the stars flash");
    check(p.until([&] { return p.blip(kHome[0], kHome[1]) != nullptr; }), "with them gone the apartment is marked");
    check(g.wanted.multiplier() == 5, "and crimes count little");

    g.wanted.scriptSetLevel(1, false, true, true);
    p.frames(3);
    check(!p.blip(kHome[0], kHome[1]) && g.wanted.multiplier() == 0x64, "wanted again, he has to lose them first");
    g.wanted.scriptSetLevel(0, false, true, true);
    p.frames(3);
    check(p.blip(kHome[0], kHome[1]), "and then may go home");

    p.drive(kHome[0], kHome[1]);
    check(p.until([&] { return g.scriptCutscene; }, 5), "the apartment starts the outro");
    check(p.until([&] { return p.mission->finished(); }), "which ends the mission");
    check(p.mission->outcome() == Mission::kPassed && g.actStructure.isMissionPassed(g, 0x3BA), "KEN_A10 is passed");
    check(!g.scriptCutscene && !g.cutscene && g.playerCar < 0 && !p.kennys(), "he stands free, the car gone to the shop");
    check(g.player.pos[0] == 0x1402E1 && g.player.pos[1] == 0x19199, "in front of the apartment");
    check(g.helpDisplayed(0xC) && g.helpDisplayed(0xD) && g.blips.empty(), "its helps are noted and nothing is marked");
    check(g.population.car == 0x64 && g.population.ped == 0x64, "and the street fills again");
}

static void bribe() {
    Play p;
    p.toLings();
    // as the pickup does it, before the same frame's wanted update
    const auto take = [&p] {
        p.g.wanted.forceDropWantedLevel(true);
        gEventManager().event(p.g.playerListener.policeBribe);
        p.g.updateWanted();
        p.frames(3);
    };
    take();
    check(p.g.wanted.level() == 1 && !p.blip(kHome[0], kHome[1]), "a bribe takes one star: the police are not lost yet");
    take();
    check(p.g.wanted.level() == 0 && p.blip(kHome[0], kHome[1]), "the one that takes the last star sends him home at once");
}

static void failed() {
    {
        Play p;
        p.toTheCar();
        script::Vehicle(p.g, *p.kennys()).Explode();
        check(p.until([&] { return p.mission->finished(); }, 60) && p.mission->outcome() == Mission::kFailed,
              "the car lost on the way fails it");
        check(p.g.blips.empty(), "with nothing marked any more");
    }
    {
        Play p;
        p.toLings();
        p.kennys()->inWater = true;
        gEventManager().event(p.kennys()->inWaterCallbacks);
        check(p.until([&] { return p.mission->finished(); }, 60) && p.mission->outcome() == Mission::kFailed,
              "so does the car in the water with Ling");
    }
    {
        Play p;
        p.toTheCar();
        p.g.player.dead = true;
        check(p.until([&] { return p.mission->finished(); }, 5) && p.mission->outcome() == Mission::kFailed,
              "so does the player's death");
    }
    {
        Play p;
        p.toTheCar();
        p.drive(-0x31599, -0x1D65C2);
        p.until([&] { return p.count(0x5E) > 0; });
        p.g.player.dead = true;
        check(p.until([&] { return p.mission->finished(); }, 5) && p.mission->outcome() == Mission::kFailed && !p.g.scriptCutscene &&
              p.count(0x5E) <= 1, "inside a scene too, which gives everything back");
    }
}

static void offset() {
    Game g; world(g);
    const int32_t at[3] = {10 * 4096, 20 * 4096, 0};
    const int i = g.spawnCar(1, at, 0x4000, 0);
    check(i >= 0, "a car to follow");
    if (i < 0) return;
    Vehicle& c = g.cars[(size_t)i];
    c.setPosition(at, false);
    c.fwd[0] = 4096; c.fwd[1] = c.fwd[2] = 0;
    c.right[0] = 0; c.right[1] = -4096; c.right[2] = 0;
    const int32_t behind[3] = {2 * 4096, -8 * 4096, 0};
    AITarget target;
    target.setEntity(c.uid, behind);
    int32_t out[3];
    target.worldPos(g, nullptr, 0, out);
    check(out[0] == 2 * 4096 && out[1] == 18 * 4096, "the place to follow is eight behind it and two to its right");
}

static void turns() {
    Game g; world(g);
    const int32_t at[3] = {0, 0, 0};
    const int i = g.spawnCar(1, at, 0, 0);
    if (i < 0) { check(false, "a car to turn"); return; }
    Vehicle& c = g.cars[(size_t)i];
    c.vel[1] = 20 * 4096;
    for (const auto action : {DirectVehicleControl::HandbrakeTurn, DirectVehicleControl::HandbrakeTurnRight}) {
        DirectVehicleControl turn(action, 20, c);
        Vehicle::Controls yoke;
        turn.process(c, g.frame, yoke);
        check(yoke.handbrake && yoke.steer == (action == DirectVehicleControl::HandbrakeTurn ? -0x1000 : 0x1000),
              "the turn to the right is the other's mirror");
    }
    DirectVehicleControl slide(DirectVehicleControl::HandbrakeRight, 12, c);
    Vehicle::Controls yoke;
    check(!slide.process(c, g.frame, yoke) && yoke.handbrake && yoke.steer == 0x1000 && yoke.throttle == 0,
          "the police car slides to a stop with its wheels to the right");
    for (int i = 1; i < 11; ++i) check(!slide.process(c, g.frame, yoke), "for its twelve frames");
    check(slide.process(c, g.frame, yoke), "and no longer");
}

int main(int, char**) {
    dir = std::filesystem::temp_directory_path() / "ctw_kena10_test";
    std::filesystem::create_directories(dir);
    tables();
    passed();
    bribe();
    failed();
    offset();
    turns();
    std::filesystem::remove_all(dir);
    if (!failures) std::puts("kena10: ok");
    return failures != 0;
}
