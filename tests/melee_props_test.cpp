// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The melee weapons' hits on props (the prop branch of cMeleeBasedWeapon's HitStuffHelper) on a synthetic weapon
// table and synthetic props; no game data.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "sound.h"
#include <SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

struct PropTestAccess {
    // one prop definition: a 1 x 1 x 2 box (half sizes 0.5, 0.5 and 1) of the given health, smash effect 0, never
    // pushed over or smashed by force
    static void define(Game& g, int health, bool melee) {
        g.props.defs_.clear(); g.props.kinds_.clear();
        PropLibrary::Def def{}; def.model = 100; def.broken = 0xFFFE; def.kind = 0;
        def.shapes = {{1, {0, 0, 0, 4096, 4096, 8192}}};
        g.props.defs_.push_back(def);
        PropLibrary::Kind kind{};
        kind.hitEffect = 1; kind.health = (uint8_t)health; kind.smashForce = -1; kind.uprootForce = -1;
        kind.smashEffect = 0; kind.mass = 4096; kind.meleeDamage = melee;
        g.props.kinds_.push_back(kind);
    }
};
struct CollisionTestAccess {
    // the props, in units, in sector (70, 50), the one holding the origin
    static void props(Game& g, std::initializer_list<std::pair<double, double>> at) {
        g.collision.cells_.clear();
        auto cell = std::make_unique<Collision::Cell>(); cell->loaded = true;
        for (const auto& xy : at) {
            Collision::Prop p{}; p.x = (int32_t)(xy.first * 4096); p.y = (int32_t)(xy.second * 4096);
            cell->props.push_back(p);
            Collision::Cell::PropShapes shapes{}; shapes.box0 = (uint32_t)cell->boxes.size();
            shapes.cyl0 = (uint32_t)cell->cyls.size(); shapes.mesh0 = (uint32_t)cell->meshes.size();
            g.props.shapes(p, cell->boxes, cell->cyls, cell->meshes);
            shapes.boxes = (uint32_t)cell->boxes.size() - shapes.box0;
            shapes.cyls = (uint32_t)cell->cyls.size() - shapes.cyl0;
            shapes.meshes = (uint32_t)cell->meshes.size() - shapes.mesh0;
            cell->propShapes.push_back(std::move(shapes));
        }
        g.collision.cells_[70 * 100 + 50] = std::move(cell);
    }
};
struct SoundTestAccess {
    // sound on with synthetic tables: the one-shot events 0x23 (the fist's hit) and 0x5D (a prop hit), smash effect
    // 0's gPropSfx entry sample 77 at volume 66
    static void prepare() {
        Sound& sound = TheSound(); sound.res_.data.resize(1);
        sound.tables_.events[0x23].mode = sound.tables_.events[0x5D].mode = 2;
        sound.tables_.propSfx[0].sample = 77; sound.tables_.propSfx[0].volume = 66;
        sound.stopSlots(sound.ped_);
    }
    // the player's slots holding the event (prop hits checked for their sample, volume and radius); clears them
    static int playerEvents(int event) {
        Sound& sound = TheSound(); int count = 0;
        for (const auto& slot : sound.ped_.s) {
            if (slot.event != event) continue;
            if (event == 0x5D)
                check(slot.sfx == 77 && slot.volume == 66 && slot.radius == 0x12C,
                      "a prop hit plays the smash effect's gPropSfx sample and volume, squared radius 0x12C");
            ++count;
        }
        sound.stopSlots(sound.ped_);
        return count;
    }
};
struct PropDynamicsTestAccess {
    static int health(Game& g, int index) {
        return g.propDynamics.health(g, g.propDynamics.makeBody(g, 70, 50, index));
    }
};

// the player at the origin aiming along +y with a sword
static void scene(Game& g, int health, bool melee, std::initializer_list<std::pair<double, double>> props) {
    g.player = Player{};
    std::fill(g.player.pos, g.player.pos + 3, 0);
    g.playerCar = -1;
    g.cars.clear();
    g.peds.clear();
    g.propDynamics = PropDynamics{};
    PropTestAccess::define(g, health, melee);
    CollisionTestAccess::props(g, props);
    g.playerWeapons.clearAll();
    g.aimOverride.on = true;
    g.aimOverride.target[0] = 0; g.aimOverride.target[1] = 20 * 4096; g.aimOverride.target[2] = 0;
    Weapons_PlayerFrame(g, false, 0);
    check(g.playerWeapons.give(3, 0, true), "a sword can be equipped");
}

// fire, the six animation ticks to cSword's delayed hit, then the rest of the swing
static void swing(Game& g) {
    Weapons_PlayerFrame(g, true, 0);
    for (int i = 0; i < 6; ++i) Weapons_PlayerFrame(g, false, 0);
    for (int i = 0; i < 20; ++i) Weapons_PlayerFrame(g, false, 0);
}

int main() {
    SDL_Init(0);
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "ctw-melee-props-test";
    fs::create_directories(dir);
    WeaponTables table{};
    for (auto& weapon : table.info) {
        weapon.scale[0] = weapon.scale[1] = 4096;
        weapon.fireDelay = 10; weapon.reloadTime = 20; weapon.damage = 10; weapon.range = 2 << 12;
    }
    table.info[0].maxAmmo = table.info[3].maxAmmo = -1;
    table.info[3].slot = 1;
    table.info[3].damage = 17;   // the peds' damage; props take the sword's own 0xA
    table.info[3].range = 4 * 4096;
    table.info[3].fireDelay = 24;
    for (int32_t& life : table.traceLife) life = 3;   // the loader takes trace lifetimes 1..127
    {
        std::ofstream file(dir / "weapon_tables.bin", std::ios::binary);
        file.write("CTWWPN01", 8);
        file.write((const char*)table.info, sizeof table.info);
        file.write((const char*)table.defaultAmmo, sizeof table.defaultAmmo);
        file.write((const char*)table.traceLife, sizeof table.traceLife);
    }
    check(Weapons_Init(dir.string()), "synthetic weapon tables load");

    Game& g = TheGame();
    // ahead (the point 2 units along the aim is its centre), behind, 1.5 units aside, 0.75 units aside
    scene(g, 25, true, {{0, 2}, {0, -2}, {1.5, 2}, {0.75, 2}});
    Weapons_PlayerFrame(g, true, 0);
    for (int i = 0; i < 5; ++i) Weapons_PlayerFrame(g, false, 0);
    check(PropDynamicsTestAccess::health(g, 0) == 25, "the sword does not reach the prop before its delayed hit");
    Weapons_PlayerFrame(g, false, 0);
    check(PropDynamicsTestAccess::health(g, 0) == 15, "the sword's delayed hit takes 10 from the prop ahead");
    check(PropDynamicsTestAccess::health(g, 1) == 25, "a prop behind the player is not hit");
    check(PropDynamicsTestAccess::health(g, 2) == 25, "a prop whose box is 1.5 units aside is missed");
    check(PropDynamicsTestAccess::health(g, 3) == 15,
          "a box narrower than a unit still counts as one unit either side of the prop");
    for (int i = 0; i < 20; ++i) Weapons_PlayerFrame(g, false, 0);
    check(PropDynamicsTestAccess::health(g, 0) == 15, "a swing hits once");
    const int kills = g.stats.data().weaponKills[3];
    swing(g);
    check(PropDynamicsTestAccess::health(g, 0) == 5 && g.propDynamics.looseCount() == 0,
          "a second swing takes another 10 and leaves the prop standing");
    swing(g);
    check(PropDynamicsTestAccess::health(g, 0) == 0 && (*g.collision.props(70, 50))[0].state == 1 &&
          g.propDynamics.looseCount() == 2,
          "the hit beyond the prop's health smashes it (the two props in reach)");
    check(g.stats.data().weaponKills[3] == kills + 2, "each prop the player's sword leaves with no health is a sword kill");

    // the prop definition's melee byte: without it the hit does nothing
    scene(g, 25, false, {{0, 2}});
    swing(g);
    check(PropDynamicsTestAccess::health(g, 0) == 25, "a prop that takes no melee damage keeps its health");

    // the hit sounds, once for each thing hit: HitPropSfx for every prop the swing reaches, none for the hit that
    // smashes one (its Smash makes the sound)
    scene(g, 25, true, {{0, 2}, {0.75, 2}});
    SoundTestAccess::prepare();
    swing(g);
    check(SoundTestAccess::playerEvents(0x5D) == 2, "a swing that reaches two props plays two prop hits");
    swing(g);
    check(SoundTestAccess::playerEvents(0x5D) == 2, "each swing plays them again");
    swing(g);
    check(PropDynamicsTestAccess::health(g, 0) == 0 && SoundTestAccess::playerEvents(0x5D) == 0,
          "the hits that smash the props play no prop hit");
    scene(g, 25, false, {{0, 2}});
    SoundTestAccess::prepare();
    swing(g);
    check(SoundTestAccess::playerEvents(0x5D) == 1, "a prop that takes no melee damage still sounds the hit");
    // cFistWeapon::HitSfx after each ped the punch damages
    scene(g, 25, true, {});
    g.playerWeapons.setUse(0, false);
    for (int i = 0; i < 2; ++i) {
        Pedestrians::Ped p;
        p.uid = (uint32_t)i + 1;
        p.body.playerControlled = false;
        p.body.pos[0] = i * 2048; p.body.pos[1] = 6144; p.body.pos[2] = 0;
        g.peds.peds.push_back(std::move(p));
    }
    SoundTestAccess::prepare();
    const int health0 = g.peds.peds[0].body.health, health1 = g.peds.peds[1].body.health;
    Weapons_PlayerFrame(g, true, 0);
    check(g.peds.peds[0].body.health < health0 && g.peds.peds[1].body.health < health1, "the punch hits both peds");
    check(SoundTestAccess::playerEvents(0x23) == 2, "a punch that hits two peds plays the fist's hit twice");

    if (failures) return EXIT_FAILURE;
    std::printf("melee props: all checks passed\n");
    return EXIT_SUCCESS;
}
