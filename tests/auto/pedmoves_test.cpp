// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// port/game/script/pedmoves.cpp and what script::Ped has of it: looking about, crouching, a roll on foot, seeing somebody,
// a goto with the flags of a kill's, and the callbacks for fire, a car, an explosion and getting up. An empty world.
#define SDL_MAIN_HANDLED
#include "fire.h"
#include "game.h"
#include "script/ped.h"
#include "weapons.h"
#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>

static int failures;
static void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; }
}
struct PedsTestAccess {
    static void records(Pedestrians& peds) {   // the types 0 and 1
        peds.records_.clear();
        peds.firstRecord_ = {0, 1};
        for (int i = 0; i < 2; ++i) {
            Pedestrians::Record r{};
            r.type = (uint8_t)i;
            peds.records_.push_back(r);
        }
    }
    static void look(Game& g) {   // the player's knowledge of what is around, made anew
        g.localArea.rebuiltEntities_ = true;
        g.traffic.avoidance().update(g);
        g.localArea.rebuiltEntities_ = false;
    }
};
struct PedSpritesTestAccess {
    static void twentyFrames(PedSprites& sprites) {   // every animation the same made-up one, of forty ticks
        std::vector<uint8_t> all(1120 + 8, 0);
        for (size_t i = 2; i < 1104; i += 2) { all[i] = 1120 / 4 & 0xFF; all[i + 1] = 1120 / 4 >> 8; }
        all[1120] = 20;
        all[1123] = 0x10;   // (its rate 0x1000)
        sprites.anims_ = std::move(all);
    }
};
struct ProjectilesTestAccess {
    static void grenade(Projectiles& all, int lifetime) {   // held up in the air, far away
        Projectiles::Projectile p;
        p.id = 1;
        p.pos[0] = -300 * 4096;
        p.pos[2] = 60 * 4096;
        p.lifetime = (int16_t)lifetime;
        all.list_.push_back(p);
    }
};

namespace {
using Order = Pedestrians::Ped::Script::Order;

struct Scene {
    std::unique_ptr<Game> game = std::make_unique<Game>();
    Game& g = *game;
    script::Ped ped;
    ScriptProcess events;

    Scene() {
        g.player.pos[0] = -60 * 4096;
        g.player.pos[1] = g.player.pos[2] = 0;
        g.playerCar = -1;
        g.sectors.reset();
        for (int x : {-20, 20}) for (int y : {-20, 20}) g.sectors.hold(x * 4096, y * 4096);
        ped = person(0, 0);
    }
    script::Ped person(int x, int y) {
        const int32_t at[3] = {x * 4096, y * 4096, 0};
        const uint32_t uid = g.peds.createMissionPed(g, 1, at);
        auto& p = *g.peds.find(uid);
        std::copy(at, at + 3, p.body.pos);
        p.body.health = 127;
        p.body.setHeading(0);
        return script::Ped::Of(g, uid);
    }
    Pedestrians::Ped& p() { return *ped.AsPed(); }
    void frames(int n) {
        while (n-- > 0) {
            ++g.frame;
            ++gEventManager().frameCounter;
            gEventManager().process();
            g.peds.update(g);
        }
    }
    CallBack counts(int& n) { return events.call([&n] { ++n; }); }
};

void looksAbout() {
    Scene s;
    check(!s.ped.SetLookAround(0xFF, 0, 0), "looking about for a time is not taken");
    check(s.ped.SetLookAround(0xFF, 0x40000000, 0), "looking about for good is");
    int least = 0, most = 0, last = 0;
    bool still = true;
    for (int i = 0; i < 200; ++i) {
        s.frames(1);
        last = s.p().body.heading();
        least = std::min(least, last);
        most = std::max(most, last);
        still &= std::abs(s.p().body.pos[0]) < 64 && std::abs(s.p().body.pos[1]) < 64;
    }
    check(least < -0x1000 && least >= -0x2010 && most > -0x800 && most <= 0x2010, "he turns one way and back, 45 degrees at most");
    check(still && s.p().script.cur.kind == Order::LookAround, "where he stands, and goes on with it");
}

void crouches() {
    Scene s;
    s.ped.SetHeading(90);
    const int heading = s.p().body.heading();
    s.ped.SetCrouching(true);
    s.frames(20);
    check(s.p().script.cur.kind == Order::Crouch && std::abs((int16_t)(s.p().body.heading() - heading)) < 64, "he crouches as he faced");
    s.ped.SetCrouching(false);
    s.frames(5);
    check(s.p().script.cur.kind == Order::Idle && std::abs((int16_t)(s.p().body.heading() - heading)) < 64, "and stands up the same way");
}

void dives() {
    Scene s;
    PedSpritesTestAccess::twentyFrames(s.g.pedSprites);
    s.frames(2);
    int up = 0;
    s.ped.WhenStanding(s.counts(up));
    check(script::SimpleMover(s.ped).IsStanding(), "he is on his feet");
    int32_t right[3];
    s.ped.GetRight(right);
    check(s.ped.SetDive(right, 0), "a dive on foot is taken");
    int down = 0;
    for (int i = 0; i < 120 && !up; ++i) { s.frames(1); down += !s.ped.IsStanding(); }
    check(down > 3 && up == 1 && s.ped.IsStanding(), "he is down for the roll, and it is told when he is up again");
    check(s.p().body.pos[0] > 4096 && std::abs(s.p().body.pos[1]) < 2048, "he has rolled to his right");
}

void sees() {
    Scene s;
    const auto to = [&](int x, int y) {
        const script::Ped other = s.person(x, y);
        const bool seen = s.ped.HasSpottedEntity(other);
        return seen;
    };
    check(to(0, 20) && to(10, 20), "he sees who is before him");
    check(!to(0, -20) && !to(20, 0), "not who is behind him or beside him");
    check(!to(0, 60), "nor who is beyond 40 units");
    s.ped.SetWeaponRangeOverride(80);
    check(to(0, 60), "unless his range is longer");
    const script::Ped dead = s.person(0, 10);
    dead.AsPed()->body.dead = true;
    check(!s.ped.HasSpottedEntity(dead), "a dead one is not seen");
}

void goes() {
    Scene s;
    const int32_t to[3] = {0, 12 * 4096, 0};
    check(!s.ped.SetGoTo(to, 0x80000), "a goto with a flag the port has not is refused");
    check(s.ped.SetGoTo(to, 0xC00000), "one with a kill's is taken");
    int i = 0;
    for (; i < 400 && std::hypot(s.p().body.pos[0] - to[0], s.p().body.pos[1] - to[1]) > 1.3 * 4096; ++i) s.frames(1);
    check(i < 400, "and he gets there");
    s.frames(10);
    check(s.p().script.cur.kind == Order::Idle, "where it ends, and he stands about");
}

void told() {
    Scene s;
    int fire = 0, blast = 0, car = 0;
    s.ped.WhenSetOnFire(s.counts(fire));
    s.ped.WhenExplosionImminent(s.counts(blast));
    ProjectilesTestAccess::grenade(s.g.projectiles, 64);
    s.g.projectiles.process(s.g);
    s.frames(1);
    check(!blast, "a grenade just thrown is no news");
    s.g.projectiles.process(s.g);
    s.frames(1);
    check(blast == 1, "near its end it is");
    check(!s.ped.IsOnFire(), "he is not on fire");
    Fires_SetPedOnFire(s.g, s.ped.uid());
    check(s.ped.IsOnFire(), "now he is");
    s.frames(1);
    check(fire == 1, "and it is told");

    Scene t;   // a car before him at 20 units a second, towards him and then away
    for (bool past : {false, true}) {
        t.g.cars.clear();
        t.frames(2);   // (what the last frame queued is told)
        VehicleInfo info{};
        const int32_t at[3] = {0, 10 * 4096, 0};
        t.g.cars.emplace_back();
        Vehicle& v = t.g.cars.back();
        v.init(info, 0, at, 0, 0);
        std::copy(at, at + 3, v.pos);
        v.uid = 70;
        v.hx = 4096; v.hy = 8192; v.hz = 4096;
        const int16_t way = past ? 4096 : -4096;
        const int16_t fwd[3] = {0, way, 0}, right[3] = {way, 0, 0}, up[3] = {0, 0, 4096};
        std::copy(fwd, fwd + 3, v.fwd);
        std::copy(right, right + 3, v.right);
        std::copy(up, up + 3, v.up);
        v.vel[0] = v.vel[2] = 0;
        v.vel[1] = 20 * way;
        car = 0;
        t.ped.WhenCollisionImminent(t.counts(car));
        PedsTestAccess::look(t.g);
        t.frames(2);
        check(past ? !car : car > 0, past ? "a car that drives away is not" : "a car about to run him over is told");
    }
}

void hates() {
    Scene s;
    PedsTestAccess::records(s.g.peds);
    s.ped.ClearThreats();
    const auto before = s.p().enemies;
    const auto friends = s.p().friends;
    s.ped.AddThreat(1);
    check(s.p().enemies != before && s.p().friends == friends, "a type of ped becomes his enemy, and no friend");
}
}  // namespace

int main() {
    SDL_Init(0);
    gEventManager().init();
    looksAbout();
    crouches();
    dives();
    sees();
    goes();
    told();
    hates();
    SDL_Quit();
    if (!failures) std::puts("pedmoves_test: ok");
    return failures ? 1 : 0;
}
