// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cKill (port/game/killtask.cpp): a ped told to kill another walks into range, goes round what stops its shots and
// hurts its target; cFindCover (port/game/cover.cpp): it takes cover behind a parked car and fights from there. Synthetic
// weapon tables and an empty world with a wall or a car in it.
#define SDL_MAIN_HANDLED
#include "damage.h"
#include "game.h"
#include "sound.h"
#include "weapons.h"
#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>

static int failures;
static void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; }
}
struct CollisionTestAccess {
    static void wall(Collision& collision, int y, int halfWidth) {   // across x = 0, in the two cells it lies in
        for (int cx : {69, 70}) {
            auto cell = std::make_unique<Collision::Cell>();
            cell->loaded = true;
            cell->boxes.push_back({0, y * 4096, 8192, halfWidth * 4096, 512, 8192, 0, 0});
            collision.cells_[cx * 100 + 50] = std::move(cell);
        }
    }
};
struct PedsTestAccess {
    static void look(Game& g) {   // the player's knowledge of what is around, made anew
        g.localArea.rebuiltEntities_ = true;
        g.traffic.avoidance().update(g);
        g.localArea.rebuiltEntities_ = false;
    }
};
struct SoundTestAccess {
    static void prepare() {
        Sound& sound = TheSound();
        sound.res_.data.resize(1);
        sound.people_.clear();
        for (auto& event : sound.tables_.events) event.mode = 2;
    }
};

namespace {
constexpr uint32_t kFreely = 0;                                 // Ped::SetKill's flags: it may move and take cover
constexpr uint32_t kStand = 0x10000000u, kNoCover = 0x100000u, kNotBlocked = 0x400000u;
std::string dataDir;

void tables(const std::filesystem::path& dir) {
    static WeaponTables table{};
    for (auto& weapon : table.info) weapon.scale[0] = weapon.scale[1] = 4096;
    for (int type : {0, 5}) {
        auto& weapon = table.info[type];
        weapon.maxAmmo = type ? 1000 : -1;
        weapon.range = (type ? 30 : 3) * 4096;
        weapon.damage = 10;
        weapon.fireDelay = 6;
        weapon.reloadTime = 8;
        weapon.effect = type;
    }
    table.info[5].clip = 10;
    table.info[5].slot = 2;
    for (int32_t& life : table.traceLife) life = 3;
    std::ofstream weapons(dir / "weapon_tables.bin", std::ios::binary);
    weapons.write("CTWWPN01", 8);
    weapons.write((const char*)table.info, sizeof table.info);
    weapons.write((const char*)table.defaultAmmo, sizeof table.defaultAmmo);
    weapons.write((const char*)table.traceLife, sizeof table.traceLife);
}

struct Scene {
    std::unique_ptr<Game> game = std::make_unique<Game>();
    Game& g = *game;
    uint32_t shooter = 0, victim = 0;

    explicit Scene(int away, int aside = 0) {
        g.player.pos[0] = -60 * 4096;
        g.player.pos[1] = g.player.pos[2] = 0;
        g.playerCar = -1;
        g.sectors.reset();
        for (int x : {-20, 20}) for (int y : {-20, 20, 70}) g.sectors.hold(x * 4096, y * 4096);
        SoundTestAccess::prepare();
        shooter = person(0, 0);
        victim = person(aside, away);
        g.peds.giveWeapon(ped(shooter), 5, 900, false);
        g.peds.setFireChance(ped(shooter), 100);
    }
    uint32_t person(int x, int y) {
        const int32_t at[3] = {x * 4096, y * 4096, 0};
        const uint32_t uid = g.peds.createMissionPed(g, 1, at);
        auto& p = ped(uid);
        std::copy(at, at + 3, p.body.pos);
        p.body.health = 127;
        ++p.handles.references;   // the script holds it
        return uid;
    }
    Pedestrians::Ped& ped(uint32_t uid) { return *g.peds.find(uid); }
    void frame() {
        ++g.frame;
        ++gEventManager().frameCounter;
        g.peds.update(g);
    }
    bool hit() {   // a frame with the target whole at its start: whether it is hurt
        ped(victim).body.health = 127;
        frame();
        return hurt();
    }
    double away(uint32_t a, const int32_t to[3]) {
        const int32_t* p = ped(a).body.pos;
        return std::hypot((double)(p[0] - to[0]), (double)(p[1] - to[1])) / 4096;
    }
    double apart() { return away(shooter, ped(victim).body.pos); }
    // A car across the way at y = 8, ten units from node to node, two high: from the row before it, towards x = 5, a ped
    // reaches a target at x = 7, and has the places (4, 6) and (2.5, 6) and the corner (5, 6.5).
    Vehicle& park(int32_t halfHeight = 4096) {
        VehicleInfo info{};
        const int32_t at[3] = {0, 8 * 4096, 0};
        g.cars.emplace_back();
        Vehicle& car = g.cars.back();
        car.init(info, 0, at, 0, 0);
        std::copy(at, at + 3, car.pos);
        car.uid = 70 + (uint32_t)g.cars.size();
        car.hx = 4096;
        car.hy = 18432;
        car.hz = halfHeight;
        const int16_t fwd[3] = {4096, 0, 0}, right[3] = {0, -4096, 0}, up[3] = {0, 0, 4096};
        std::copy(fwd, fwd + 3, car.fwd);
        std::copy(right, right + 3, car.right);
        std::copy(up, up + 3, car.up);
        std::fill(car.vel, car.vel + 3, 0);
        return car;
    }
    void stand(uint32_t uid, double x) {   // before the row
        ped(uid).body.pos[0] = (int32_t)(x * 4096);
        ped(uid).body.pos[1] = 14336;
    }
    double from(uint32_t uid, double x, double y) {
        const int32_t* p = ped(uid).body.pos;
        return std::hypot(p[0] / 4096.0 - x, p[1] / 4096.0 - y);
    }
    // (a goto ends within a unit of its target)
    bool covered(uint32_t uid) { return from(uid, 4, 6) < 1.3 || from(uid, 2.5, 6) < 1.3; }
    void where() {   // what a failed check needs
        static int seen = 0;
        if (failures == seen) return;
        seen = failures;
        std::fprintf(stderr, " after %d failures:\n", failures);
        for (const auto& p : g.peds.peds)
            std::fprintf(stderr, "  ped %u at %.2f %.2f health %d kill state %d sub %d cover state %d sub %d op %d\n", p.uid,
                         p.body.pos[0] / 4096.0, p.body.pos[1] / 4096.0, p.body.health, p.script.kill.state,
                         (int)p.script.kill.sub, p.script.kill.cover.state, (int)p.script.kill.cover.sub, p.script.kill.cover.op);
    }
    bool hurt() { return ped(victim).body.health < 127; }
};
}  // namespace

int main() {
    SDL_Init(0);
    const auto dir = std::filesystem::temp_directory_path() / "ctw-kill-task-test";
    std::filesystem::create_directories(dir);
    tables(dir);
    dataDir = dir.string();
    check(Weapons_Init(dataDir), "the synthetic weapon tables load");
    {   // the gate
        Scene s(10);
        check(!s.g.peds.setKill(s.ped(s.shooter), s.victim, 0x4000000u), "an order that minds the drops is not taken");
        for (uint32_t flags : {kFreely, kStand, kNoCover, kNotBlocked})
            check(s.g.peds.setKill(s.ped(s.shooter), s.victim, flags), "every other kill order is taken");
        s.ped(s.victim).script.weapons.reset();
        check(!s.g.peds.setKill(s.ped(s.victim), s.shooter, kFreely), "a ped with no weapon manager takes none");
    }
    for (uint32_t flags : {kFreely, kNoCover}) {   // cKill::OutOfRange, cKill::CreateGoto
        Scene s(60);
        s.g.peds.setKill(s.ped(s.shooter), s.victim, flags);
        int i = 0;
        for (; i < 600 && !s.hurt(); ++i) s.frame();
        check(s.hurt(), "the ped walks up to its target and shoots it");
        for (i = 0; i < 60; ++i) s.hit();
        check(s.apart() > 27 && s.apart() <= 30, "it stops once its weapon reaches");
        s.where();
    }
    {   // task flag 0x10000000
        Scene s(60);
        s.g.peds.setKill(s.ped(s.shooter), s.victim, kStand);
        for (int i = 0; i < 300; ++i) s.frame();
        check(s.apart() == 60 && !s.hurt() && s.ped(s.shooter).script.weapons->current()->ammo == 900,
              "a ped told to stand its ground stays out of range and holds its fire");
    }
    {   // the target walks off: the ped follows
        Scene s(20);
        s.g.peds.setKill(s.ped(s.shooter), s.victim, kNoCover);
        for (int i = 0; i < 20; ++i) s.frame();
        check(s.hurt() && s.away(s.shooter, s.ped(s.victim).body.pos) == 20, "in range it fires from where it is");
        s.ped(s.victim).body.pos[1] = 60 * 4096;
        s.ped(s.victim).body.health = 127;
        for (int i = 0; i < 600 && !s.hurt(); ++i) s.frame();
        check(s.hurt() && s.apart() <= 30, "a target that leaves the range is followed and shot");
        s.where();
    }
    for (uint32_t flags : {kNoCover, kNoCover | kNotBlocked}) {   // iAITask::IsTargetBlocked
        Scene s(20);
        CollisionTestAccess::wall(s.g.collision, 10, 3);
        s.g.peds.setKill(s.ped(s.shooter), s.victim, flags);
        bool round = false;
        int i = 0;
        for (; i < 3000 && !s.hurt(); ++i) {
            s.frame();
            round = round || std::abs(s.ped(s.shooter).body.pos[0]) > 2 * 4096;
        }
        if (flags & kNotBlocked)
            check(!round && !s.hurt() && s.apart() == 20, "with the flag 0x400000 it goes on shooting at the wall");
        else check(round && s.hurt(), "a ped whose shots hit a wall goes round it and shoots its target");
    }
    {   // cPed::HandleReaction's Attack on the player (flags 0x0204041B)
        Scene s(60);
        s.ped(s.victim).body.pos[0] = 45 * 4096;
        s.g.player.pos[0] = 0;
        s.g.player.pos[1] = 60 * 4096;
        s.g.player.health = 127;
        s.g.peds.attackPlayer(s.ped(s.shooter));
        for (int i = 0; i < 600 && s.g.player.health == 127; ++i) s.frame();
        check(s.g.player.health < 127 && s.away(s.shooter, s.g.player.pos) <= 30,
              "an attacker comes up to a player out of its range and shoots");
        s.where();
    }
    // A ped looks for a place no more than 3 units away: `stand` puts it near one.
    // (0x400000: on its way to its place a ped already fires, and the car stops that)
    {   // cFindCover, cCoverFireQueue
        Scene s(20, 7);
        s.park();
        PedsTestAccess::look(s.g);
        s.stand(s.shooter, 3.5);
        s.g.peds.setKill(s.ped(s.shooter), s.victim, kNotBlocked);
        double waiting = 0, out = 0;   // how far along x the ped is as each turn ends
        int there = 0, health = 0, turns = 0, last = 1;
        bool hitWaiting = false, hitFromCorner = false;
        for (int i = 0; i < 900; ++i) {
            const bool hit = s.hit();
            const auto& cover = s.ped(s.shooter).script.kill.cover;
            if (cover.state != 2) continue;
            if (++there == 5) health = s.g.cars[0].health();
            const double x = s.ped(s.shooter).body.pos[0] / 4096.0;
            if (cover.op == 3) { out = x; hitFromCorner = hitFromCorner || hit; }
            else if (cover.op == 1 && !out) { waiting = x; hitWaiting = hitWaiting || hit; }
            if (cover.op != last) { ++turns; last = cover.op; }
        }
        check(there > 600 && s.from(s.shooter, 4.5, 6.2) < 2, "a ped takes a place behind a parked car");
        check(out > waiting + 0.3 && turns >= 6, "it steps out to the car's corner and goes back, by turns");
        check(hitWaiting && hitFromCorner, "it hurts its target from both");
        check(s.g.cars[0].health() == health, "its shots pass the car it is behind");
        if (failures) std::fprintf(stderr, "  there %d waiting %.2f out %.2f turns %d hits %d %d car %d %d\n", there, waiting, out, turns,
                                   hitWaiting, hitFromCorner, health, s.g.cars[0].health());
        s.where();
    }
    {
        Scene s(20, 7);
        s.park();
        PedsTestAccess::look(s.g);
        s.stand(s.shooter, 3.5);
        s.g.peds.setKill(s.ped(s.shooter), s.victim, kNoCover | kNotBlocked);
        for (int i = 0; i < 200; ++i) s.frame();
        check(s.from(s.shooter, 3.5, 3.5) == 0 && !s.hurt(), "with the flag 0x100000 a ped stays in the open, and hits the car");
        s.where();
    }
    {   // cCrouchAndFire: a car no more than a unit high does not hide the target, wherever it is
        Scene s(20);
        s.park(2048);
        PedsTestAccess::look(s.g);
        s.stand(s.shooter, 3.5);
        s.g.peds.setKill(s.ped(s.shooter), s.victim, kNotBlocked);
        for (int i = 0; i < 120; ++i) s.hit();
        const double x = s.ped(s.shooter).body.pos[0] / 4096.0, y = s.ped(s.shooter).body.pos[1] / 4096.0;
        const int health = s.g.cars[0].health();
        bool hit = false;
        int low = 0, turns = 0;
        for (int i = 0; i < 200; ++i) {
            const bool was = s.ped(s.shooter).body.crouching;
            hit = s.hit() || hit;
            low += s.ped(s.shooter).body.crouching;
            turns += was != s.ped(s.shooter).body.crouching;
        }
        check(low > 60 && low < 140 && turns >= 2, "it crouches behind it and stands up to fire, by turns");
        check(s.ped(s.shooter).script.kill.cover.state == 2 && std::abs(y - 6) < 1.3 && s.from(s.shooter, x, y) < 0.2,
              "behind a low car a ped keeps its place");
        check(hit && s.g.cars[0].health() == health, "and hurts its target over it");
        s.where();
    }
    {   // two peds do not share a place; one that dies leaves its own
        Scene s(20, 7);
        s.park();
        PedsTestAccess::look(s.g);
        s.stand(s.shooter, 3.5);
        const uint32_t other = s.person(1, 0);
        s.stand(other, 1.5);
        s.g.peds.giveWeapon(s.ped(other), 5, 900, false);
        for (uint32_t uid : {s.shooter, other}) s.g.peds.setKill(s.ped(uid), s.victim, kNotBlocked);
        for (int i = 0; i < 120; ++i) s.hit();
        check(s.covered(s.shooter) && s.covered(other) && s.away(s.shooter, s.ped(other).body.pos) > 0.6,
              "two peds take two places behind the car");
        s.where();
        const auto place = s.ped(other).script.kill.cover.place;
        check(place && place.use_count() == 2, "a place in cover is held by the ped's task");
        s.ped(other).body.dead = true;
        s.frame();
        check(place.use_count() == 1, "a dead ped's place is free again");
    }
    {   // a place goes with its car
        Scene s(20, 7);
        s.park();
        PedsTestAccess::look(s.g);
        s.stand(s.shooter, 3.5);
        s.g.peds.setKill(s.ped(s.shooter), s.victim, kNotBlocked);
        for (int i = 0; i < 120; ++i) s.hit();
        check(s.covered(s.shooter), "the ped is behind the car");
        s.g.cars[0].pos[0] += 30 * 4096;
        bool hit = false;
        for (int i = 0; i < 60; ++i) hit = s.hit() || hit;
        check(!s.ped(s.shooter).script.kill.cover.place && s.ped(s.shooter).script.kill.state == 4 && hit,
              "when the car leaves, the ped has no cover: it stands and fires");
        s.where();
    }
    for (bool moving : {true, false}) {   // no nodes round a car that moves; none good round one about to blow up
        Scene s(20, 7);
        Vehicle& car = s.park();
        if (moving) car.vel[0] = 4096;
        PedsTestAccess::look(s.g);
        s.stand(s.shooter, 3.5);
        if (!moving) {
            DamageInfo hit = DamageInfo::from(DamageInfo::NoSource, 0, 20, 1);
            DamageTarget target;
            target.car = &car;
            for (int i = 0; i < 400 && car.health() >= 0x28; ++i) Damage(s.g, target, hit);
            check(car.health() > 0 && car.health() < 0x28, "the car burns");
        }
        s.g.peds.setKill(s.ped(s.shooter), s.victim, kNotBlocked);
        bool took = false;
        int frames = 0;
        for (; frames < 100 && car.health() > 0; ++frames) {   // (its shots may finish the car: a wreck is cover)
            s.hit();
            took = took || (car.health() > 0 && s.ped(s.shooter).script.kill.cover.place);
        }
        check(frames > 5 && !took, moving ? "a car that moves gives no cover" : "nor does one about to blow up");
        s.where();
    }
    std::filesystem::remove_all(dir);
    SDL_Quit();
    return failures ? 1 : 0;
}
