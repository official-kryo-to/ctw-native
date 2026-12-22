// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The fighting stance comes with fire held on somebody, not with somebody being in front of him. (Issue 12: Huang took it
// whenever he walked towards a person.) Synthetic weapon tables: made-up values, not the game's.
#define SDL_MAIN_HANDLED
#define private public
#include "game.h"
#undef private
#include <SDL.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>

int main() {
    int failures = 0;
    auto check = [&](bool ok, const char* what) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; } };
    SDL_Init(0);
    const auto dir = std::filesystem::temp_directory_path() / "ctw-fight-stance-synthetic";
    std::filesystem::create_directories(dir);
    auto table = std::make_unique<WeaponTables>();
    for (int32_t& life : table->traceLife) life = 3;
    {
        std::ofstream file(dir / "weapon_tables.bin", std::ios::binary);
        file.write("CTWWPN01", 8);
        file.write((const char*)table->info, sizeof table->info);
        file.write((const char*)table->defaultAmmo, sizeof table->defaultAmmo);
        file.write((const char*)table->traceLife, sizeof table->traceLife);
    }
    check(Weapons_Init(dir.string()), "synthetic weapon tables load");

    Game& g = TheGame();
    g.playerCar = -1;
    g.playerWeapons.clearAll();
    g.player.pos[0] = g.player.pos[1] = g.player.pos[2] = 0;
    g.player.fwd[0] = 0; g.player.fwd[1] = 4096; g.player.fwd[2] = 0;
    g.peds.peds.resize(1);
    Pedestrians::Ped& ped = g.peds.peds[0];
    ped.uid = 1;
    ped.body.pos[0] = 0; ped.body.pos[1] = 6 * 4096; ped.body.pos[2] = 0;
    int upper = 0, legs = 0;

    for (int i = 0; i < 10; ++i) {
        Weapons_PlayerFrame(g, false, 0);
        check(!g.player.fightIdle(upper, legs), "no stance for a person ahead while fire is up");
    }
    check(g.targeting.target.uid == 1, "the person ahead is the sensor's target all the same");

    for (int i = 0; i < 3; ++i) Weapons_PlayerFrame(g, true, 0);
    check(g.player.upperAim && g.player.fightIdle(upper, legs), "fire held on him: the stance");
    Weapons_PlayerFrame(g, false, 0);
    check(!g.player.upperAim, "fire let go: the aim ends");
    int left = 0;
    while (left < 200 && g.player.fightIdle(upper, legs)) { ++left; Weapons_PlayerFrame(g, false, 0); }
    check(left > 80 && left <= 90, "the stance runs out in its 90 frames though he is still there");

    // the port's own aim (the mouse, the right stick): the same with the fists
    g.peds.peds.clear();
    g.aimOverride.on = true;
    g.aimOverride.target[0] = 20 * 4096; g.aimOverride.target[1] = 0;
    for (int i = 0; i < 10; ++i) {
        Weapons_PlayerFrame(g, false, 0);
        check(!g.player.fightIdle(upper, legs), "no stance for aiming the fists");
    }
    check(g.player.fireDir[0] > 4000, "the aim still sets where a punch would go");
    Weapons_PlayerFrame(g, true, 0);
    check(g.player.upperAim, "a punch turns him to the aim");
    return failures;
}
