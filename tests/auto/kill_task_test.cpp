// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cKill (port/game/killtask.cpp): a ped told to kill another walks into range, goes round what stops its shots and
// hurts its target. Synthetic weapon tables and an empty world with a wall in it.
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

    explicit Scene(int away) {
        g.player.pos[0] = 400 * 4096;
        g.player.pos[1] = g.player.pos[2] = 0;
        g.playerCar = -1;
        g.sectors.reset();
        for (int x : {-20, 20}) for (int y : {-20, 20, 70}) g.sectors.hold(x * 4096, y * 4096);
        SoundTestAccess::prepare();
        shooter = person(0, 0);
        victim = person(0, away);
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
    double away(uint32_t a, const int32_t to[3]) {
        const int32_t* p = ped(a).body.pos;
        return std::hypot((double)(p[0] - to[0]), (double)(p[1] - to[1])) / 4096;
    }
    double apart() { return away(shooter, ped(victim).body.pos); }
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
        check(!s.g.peds.setKill(s.ped(s.victim), s.shooter, kFreely), "a ped with no weapon manager takes none");
    }
    for (uint32_t flags : {kFreely, kNoCover}) {   // cKill::OutOfRange, cKill::CreateGoto
        Scene s(60);
        s.g.peds.setKill(s.ped(s.shooter), s.victim, flags);
        int i = 0;
        for (; i < 600 && !s.hurt(); ++i) s.frame();
        check(s.hurt(), "the ped walks up to its target and shoots it");
        check(s.apart() > 20 && s.apart() < 26, "it stops at 0.8 of its weapon's range");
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
        check(s.hurt() && s.apart() < 26, "a target that leaves the range is followed and shot");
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
        check(s.g.player.health < 127 && s.away(s.shooter, s.g.player.pos) < 26,
              "an attacker comes up to a player out of its range and shoots");
    }
    std::filesystem::remove_all(dir);
    SDL_Quit();
    return failures ? 1 : 0;
}
