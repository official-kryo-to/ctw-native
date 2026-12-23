// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// KEN_A10 on a synthetic world, without its sequences or a map: from its start to passed through every state, and each way
// to fail it. Then the shared pieces it brought: an order to follow a car at an offset and the two turns to the right.
#define SDL_MAIN_HANDLED
#include "driving.h"
#define private public   // Pedestrians' orders, the world's floor
#include "devicetext.h"
#include "game.h"
#include "lookups.h"
#undef private
#include "os/os.h"
#include "os/wad.h"
#include "random.h"
#include "script/kena10_scenes.h"
#include "straightline.h"
#include "weapons.h"
#include <SDL.h>
#include <algorithm>
#include <cmath>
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

// a sequence of 400 frames with the callbacks 1 and 2, which may be skipped from its start to frame 395
std::vector<uint8_t> sequenceFile() {
    std::vector<uint8_t> d;
    auto put = [&](auto v) { const size_t n = d.size(); d.resize(n + sizeof v); std::memcpy(d.data() + n, &v, sizeof v); };
    for (int32_t v : {1, 2, 2, 0, 0, 0, 1, 0}) put(v);
    const char name[16] = "TEST";
    for (char c : name) put(c);
    for (int32_t frame : {0, 400}) {
        put(frame);
        for (int32_t v : {-0x31947, -0x1D968F, 20 * 4096, 1, 0, 0}) put(v);
        put((uint16_t)0x1000); put((uint16_t)0x2000);
    }
    for (int32_t v : {5, 1, 390, 2, 2}) put(v);
    put((int32_t)0); put((uint32_t)0x100);     // kind 1: holding skips
    put((int32_t)395); put((uint32_t)0x200);   // kind 2: to here
    return d;
}

void sequences() {   // the two scenes that begin with a bookend; the others are not there
    const std::vector<uint8_t> file = sequenceFile();
    std::ofstream(dir / "rom.wad", std::ios::binary).write((const char*)file.data(), (std::streamsize)file.size());
    std::vector<uint32_t> hashes{Wad::hashName("CSS_KEN_A10_Intro.seq"), Wad::hashName("CSS_KEN_A10_Takedown0.seq")};
    std::sort(hashes.begin(), hashes.end());
    std::ofstream toc(dir / "rom.toc", std::ios::binary);
    for (uint32_t hash : hashes) { const uint32_t e[3] = {hash, 0, (uint32_t)file.size()}; toc.write((const char*)e, sizeof e); }
}

void floor(Game& g) {   // round Ling's
    if (g.collision.world_.empty()) g.collision.world_.assign(10000 * 4, 0);
    for (int cx = 68; cx <= 70; ++cx) for (int cy = 39; cy <= 41; ++cy) {
        auto c = std::make_unique<Collision::Cell>();
        c->loaded = true;
        c->groundMap.assign(400, 0x55);
        c->boxes.push_back({-0x31947, -0x1D968F, -4096, 100 * 4096, 100 * 4096, 4096, 0, 0});
        g.collision.cells_[cx * 100 + cy] = std::move(c);
    }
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
    int aiming = 0;                           // the police with their guns up and told to crouch
    bool sawChase = false, sawLing = false;   // the player beside a driver, Ling in the car, while a scene played
    bool held = false;   // Ling cannot get on
    bool music = false, unheeded = true;   // the scene's music with a sequence; ignored in every frame of a cutscene
    explicit Play(bool files = false, const int32_t* traffic = nullptr, const char* scene = nullptr) {
        world(g);
        floor(g);
        g.scriptedInput = true;
        if (files) g.dataDir = dir.string();
        if (traffic) {
            const int i = g.spawnCar(1, traffic, 0, 0);
            check(i >= 0, "a car in the street");
            if (i >= 0) g.cars[(size_t)i].setPosition(traffic, false);
        }
        g.actStructure.setOnMission(g, true);
        g.cutscene = g.scriptCutscene = scene == nullptr;   // (as a halo leaves it)
        if (scene) check(!mission->testScene("nowhere") && mission->testScene(scene), "it knows its scenes for testing");
        mission->start(g);
    }
    // the parts of Game::tick a script needs
    void frame() {
        ++g.frame;
        g.updateSequence();
        music |= g.sequence && g.radio.pauseStream() == 0x1D;
        if (g.scriptCutscene) unheeded &= !g.player.heededByPeds && !g.player.heededByPolice;
        g.globalFader.tick();
        g.cutsceneBookend.tick();
        ++gEventManager().frameCounter;
        gEventManager().process();
        if (mission && !mission->finished()) mission->tick(g);
        g.updateWanted();
        g.screenFade.tick();
        g.secondaryFade.tick();
        g.script.process(g);
        if (g.playerCar >= 0) {
            const Vehicle& c = g.cars[(size_t)g.playerCar];
            std::copy(c.pos, c.pos + 3, g.player.pos);
            sawChase |= c.infoId == 0x5E && g.playerSeat == 1 && c.seatUser[0] > 0;
        }
        for (auto& p : g.peds.peds) {
            if (held || !p.script.on || p.vehicle) continue;
            g.peds.scriptOrders(g, p);
            g.peds.scriptStep(g, p);
            p.body.advance(&g.collision, true);
        }
        int guns = 0;
        for (const auto& p : g.peds.peds) {
            const auto& order = p.script.pending.kind ? p.script.pending : p.script.cur;
            guns += p.type == 0xA && (p.playAnim.on || p.playAnim.pending) && p.playAnim.next.upper == 0xEA && p.playAnim.next.hold &&
                    order.kind == Pedestrians::Ped::Script::Order::Crouch;
        }
        aiming = std::max(aiming, guns);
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
    const Pedestrians::Ped* ling() { for (const auto& p : g.peds.peds) if (p.type == 6 && p.subtype == 8) return &p; return nullptr; }
    // how far Ling is from her place, three units to the car's right
    double lingAway() {
        const Vehicle& c = *kennys();
        return std::hypot((double)ling()->body.pos[0] - (c.pos[0] + 3 * c.fwd[1]), (double)ling()->body.pos[1] - (c.pos[1] - 3 * c.fwd[0])) / 4096;
    }
    void toTheWalk() {
        toTheCar();
        drive(-0x31599, -0x1D65C2);
        check(until([&] { return g.scriptCutscene; }, 5) && until([&] { return ling() != nullptr; }, 5), "arriving brings Ling");
        frames(3);
        check(ling() && !g.sequence && g.seqCamera.active && lingAway() > 6, "she sets off, the camera too: no sequence yet");
    }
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
const int32_t kThere[2] = {-0x31599, -0x1D65C2};   // Ling's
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
    check(p.aiming == 2, "the two policemen aimed at him, on a knee");
    for (const auto& ped : g.peds.peds)
        check(ped.type != 0xA || (ped.script.cur.kind != Pedestrians::Ped::Script::Order::Crouch && (!ped.playAnim.on || ped.playAnim.cur.stop)),
              "and are up again after the scene");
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

// What is before the sequence of the first two scenes
static void bookends() {
    {
        Play p(true);
        check(p.until([&] { return p.g.sequence != nullptr; }, 5) && !p.g.cutsceneBookend.failed(), "in a clear street the intro plays at once");
    }
    {
        const int32_t inTheStreet[3] = {1437716, -185139, 0};
        Play p(true, inTheStreet);
        p.frames(5);
        check(!p.g.sequence && p.g.cars.size() == 1, "with a car in it, not yet");
        check(p.until([&] { return p.g.cars.empty(); }, 40) && p.g.screenFade.level() == 16 * 4096 && !p.g.sequence,
              "the car goes while the screen is black");
        check(p.until([&] { return p.g.sequence != nullptr; }, 200) && p.g.screenFade.level() == 0, "then the intro plays");
        p.toTheCar();
    }
    {
        Play p(true);
        p.toTheWalk();
        check(p.until([&] { return p.g.sequence != nullptr; }, 330) && !p.g.cutsceneBookend.failed(), "she is there in time, and it plays");
        check(p.lingAway() < 2.2, "with her beside the car");
        const auto& ling = p.ling()->body;
        const double x = p.g.player.pos[0] - ling.pos[0], y = p.g.player.pos[1] - ling.pos[1];
        check(ling.fwd[0] * x + ling.fwd[1] * y > 3900 * std::hypot(x, y), "looking at the player");
        check(p.until([&] { return p.count(0x12) == 1; }, 420), "the police come");
        check(p.until([&] { return !p.g.scriptCutscene; }, 900) && !p.ling() && p.g.playerCar >= 0, "and she is gone after the scene");
        check(p.music && p.g.radio.pauseStream() == -1, "the intro had its music, and it is over");
        check(p.unheeded && p.g.player.heededByPeds && p.g.player.heededByPolice, "nobody heeded the player while the scenes had him");
    }
    {
        Play p(true);
        p.toTheWalk();
        p.held = true;
        check(!p.until([&] { return p.g.cutsceneBookend.failed(); }, 280), "one who is held up is waited for");
        check(p.until([&] { return p.g.cutsceneBookend.failed(); }, 30) && p.lingAway() > 6, "for three hundred frames");
        check(p.until([&] { return p.lingAway() < 6.5 && p.g.screenFade.level() == 16 * 4096; }, 40), "then she is put near her place");
        p.held = false;
        check(p.until([&] { return p.g.sequence != nullptr; }, 200) && p.lingAway() < 4, "and it plays");
    }
    {
        Play p(true);
        p.toTheWalk();
        check(p.g.cutsceneKey(SDL_SCANCODE_ESCAPE), "Escape while she walks is the scene's");
        p.frames(3);
        check(!p.g.sequence && p.ling(), "the walk goes on");
        check(p.until([&] { return p.count(0x5E) > 0; }, 180), "and the sequence after it is skipped: the chase comes");
        check(p.count(0x12) <= 2 && p.until([&] { return !p.g.scriptCutscene; }, 900), "the scene ends as ever");
    }
    {
        Play p(true);
        p.toTheWalk();
        p.g.player.dead = true;
        check(p.until([&] { return p.mission->finished(); }, 5) && !p.ling() && !p.g.seqCamera.active && !p.g.scriptCutscene,
              "failed while she walks: she goes, and the camera is given back");
        p.frames(330);
        check(!p.g.sequence && !p.g.cutsceneBookend.failed(), "and nothing comes of it later");
    }
    {
        Play p(true);
        p.toTheWalk();
        p.mission.reset();
        check(!p.ling() && !p.g.seqCamera.active, "stopped from outside, the same");
        p.frames(330);
        check(!p.g.sequence && !p.g.cutsceneBookend.failed(), "and no time runs out");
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

// Ling gets in on the sequence's cue, by the passenger's door, well before the next scene would put her there
static void lingGetsIn() {
    SeatTables t;
    for (auto& side : t.plans) side[1][0][0] = 2;   // (made up: by the seat's own door)
    std::ofstream f(dir / "seat_tables.bin", std::ios::binary);
    f.write("CTWSEAT1", 8);
    f.write((const char*)t.plans, sizeof t.plans);
    f.close();
    check(LoadSeatTables(dir.string()), "the made-up way into a car loads");
    Play p(true);
    for (VehicleInfo& v : p.g.vehicleInfos) {   // the passenger's door a unit and a half out, the seat half a unit
        const int32_t door = 0x1800, seat = 0x800;
        v.raw[0x95] = 2;
        std::memcpy(v.raw + 0xA0, &door, 4);
        std::memcpy(v.raw + 0xE8, &seat, 4);
    }
    p.toTheWalk();
    check(p.until([&] { return p.g.sequence != nullptr; }, 330) && p.ling() && !p.ling()->vehicle, "it plays with her outside");
    check(p.until([&] { return p.sawLing; }, 200), "she gets in beside the player");
    check(p.g.sequence && !p.count(0x5E) && p.g.screenFade.level() == 0, "in that scene, before the chase is set up");
    check(p.until([&] { return p.count(0x5E) > 0; }, 600) && p.ling() && p.ling()->seat == 1, "and is still there for the next");
}

static void startsAtLings() {   // --scene ling
    Play p(false, nullptr, "ling");
    check(p.until([&] { return p.kennys() != nullptr; }, 5), "asked for Ling's, the car is there at once");
    p.frames(3);
    check(p.g.playerCar >= 0 && p.g.playerSeat == 0 && !p.g.scriptCutscene && p.blip(-0x31599, -0x1D65C2), "the player drives, Ling's place marked");
    p.drive(-0x31599, -0x1D65C2);
    check(p.until([&] { return p.g.scriptCutscene; }, 5), "and arriving starts the scene");
}

// After a try that failed with Ling in the car the next one offers to skip the drive; taken, with each device's own way,
// the player is in Kenny's car at Ling's and the mission goes on from there
static void tripSkip(int way) {
    Play p;
    Game& g = p.g;
    g.mainText_.resize(0x167);
    g.mainText_[0x166] = u"Touch here to skip";
    DeviceText::Add("main", g.mainText_);
    const auto launch = [&] {
        p.mission = Mission_Create_kena10();
        g.cutscene = g.scriptCutscene = true;   // (cMissionLauncher::DoLaunch, before the launch)
        g.actStructure.launchMission(g, 0x3BA);
        p.mission->start(g);
    };
    const auto until = [&](auto done, int limit) {
        for (int i = 0; i < limit && !done(); ++i) { p.frame(); g.updateHudText(); }
        return (bool)done();
    };
    p.mission.reset();
    launch();
    p.toTheCar();
    check(!until([&] { return g.tripSkip.displaying(); }, 200), "a first try offers nothing");
    p.drive(kThere[0], kThere[1]);
    check(p.until([&] { return g.scriptCutscene; }, 5) && p.until([&] { return !g.scriptCutscene; }, 900), "it gets to Ling's");
    p.leave();
    script::Vehicle(g, *p.kennys()).Explode();
    check(p.until([&] { return p.mission->finished(); }, 60) && p.mission->outcome() == Mission::kFailed, "and fails there");

    Host_TestDevice(way == 0 ? InputDevice::Gamepad : way == 1 ? InputDevice::KeyboardMouse : InputDevice::Touch);
    p.mission.reset();
    check(g.playerCar < 0, "he is out of the wreck");
    g.cars.clear();   // (the wreck is of the same model: kennys() would find it at Ling's)
    launch();
    check(p.until([&] { return !g.scriptCutscene; }) && p.kennys(), "the second try begins as the first");
    if (way != 1) p.enter();   // (with the keyboard he is still on foot)
    check(until([&] { return g.tripSkip.displaying() && g.hudText.boxTakesTouch(); }, 200), "and offers to skip the drive");
    const auto words = [&] { const HudText::HudString* s = g.hudText.help().current(); return s ? s->shown : std::u16string(); };
    check(words() == (way == 0 ? u"Press LB + D-pad up to skip" : way == 1 ? u"Press T or click here to skip" : u"Touch here to skip"),
          "in the words of the device in use");
    if (way == 0) {
        Host_TestDevice(InputDevice::KeyboardMouse);
        check(until([&] { return words() == u"Press T or click here to skip" && g.hudText.boxTakesTouch(); }, 60),
              "which change with it");
        HostPad pad;
        pad.connected = pad.lb = pad.up = true;
        Host_TestPad(&pad);
        until([&] { return !g.tripSkip.displaying(); }, 3);
        Host_TestPad(nullptr);
    } else if (way == 1) {
        check(g.key(SDL_SCANCODE_T), "T is the box's");
        until([&] { return !g.tripSkip.displaying(); }, 3);
    } else {
        for (int y = 0; y < 768 && g.tripSkip.displaying(); y += 8)
            for (int x = 0; x < 1024 && g.tripSkip.displaying(); x += 8) {
                const int touch[2] = {x, y};
                g.hudText.update(false, touch);
            }
    }
    check(!g.tripSkip.displaying() && !g.tripSkip.available(), "taken, the offer is over");
    const uint32_t clock = g.world.timeCycle().time();
    check(p.kennys() && p.kennys()->pos[0] != kThere[0], "the car is still where the mission began");
    check(until([&] { return p.kennys() && p.kennys()->pos[0] == kThere[0] && p.kennys()->pos[1] == kThere[1]; }, 40),
          "the car is at Ling's");
    check(g.playerCar >= 0 && &g.cars[(size_t)g.playerCar] == p.kennys() && g.screenFade.level() == 16 * 4096,
          "with the player in it, while the screen is black");
    check(g.world.timeCycle().time() != clock, "and the clock on by the way there");
    check(until([&] { return !g.scriptCutscene; }, 1200), "the scene there plays and ends");   // (it shows two stars on its way)
    check(!p.mission->finished() && g.wanted.level() == 2, "the mission goes on: the police to lose");
    p.frames(40);
    check(g.screenFade.level() == 0 && g.playerSeat == 0 && !g.hudText.help().findInQueue(g.mainText(0x166)),
          "and he sees where he drives, the offer gone from the screen");
}

static void refused() {   // an offer nobody takes goes by itself, and a death empties the brief
    Play p;
    Game& g = p.g;
    g.mainText_.resize(0x3BC);
    g.mainText_[0x166] = u"Touch here to skip";
    g.mainText_[0x45] = u"nothing";
    g.mainText_[0x3BA] = u"name";
    p.until([&] { return !g.scriptCutscene; });
    g.actStructure.launchMission(g, 0x3BA);
    g.tripSkip.setCurrent(0);
    g.actStructure.launchMission(g, 0x3BA);
    check(p.until([&] { return g.tripSkip.displaying(); }, 200), "offered");
    p.frames(0x98);
    check(!g.tripSkip.displaying() && !g.tripSkip.available(), "for a hundred and fifty frames");
    check(g.hudText.brief.tree().head()->text == u"name", "the brief has the mission's name");
    g.deathState_ = 4; g.deathTimer_ = 0;
    g.processDeathWatcher();
    check(g.hudText.brief.tree().head()->text == u"nothing" && g.hudText.brief.tree().numItems() == 1, "and no mission after a death");
}

int main(int, char**) {
    dir = std::filesystem::temp_directory_path() / "ctw_kena10_test";
    std::filesystem::create_directories(dir);
    tables();
    sequences();
    passed();
    bribe();
    failed();
    bookends();
    lingGetsIn();
    offset();
    turns();
    startsAtLings();
    for (int way = 0; way < 3; ++way) tripSkip(way);
    refused();
    std::filesystem::remove_all(dir);
    if (!failures) std::puts("kena10: ok");
    return failures != 0;
}
