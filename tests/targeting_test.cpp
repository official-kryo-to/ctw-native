// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cSensorCone::GetSensorPriority through PlayerTargeting::handleAiming, with synthetic peds and a synthetic
// wanted_tables.bin (made-up values, not the game's).
#define SDL_MAIN_HANDLED
#include "game.h"
#include <SDL.h>
#include <cstdio>
#include <filesystem>
#include <fstream>

static int failures;
static void check(bool value, const char* message) {
    if (!value) { std::fprintf(stderr, "FAIL: %s\n", message); ++failures; }
}

static void wantedTable(const std::filesystem::path& path) {
    std::ofstream out(path, std::ios::binary);
    out.write("CTWWANT1", 8);
    const uint16_t thresholds[8] = {0, 40, 150, 500, 1000, 2000, 4000, 8000};
    for (uint16_t threshold : thresholds) {
        const uint16_t chances = 0;
        out.write((const char*)&threshold, 2); out.write((const char*)&chances, 2);
    }
    const uint16_t crimes[26]{};
    const int32_t carCrimes[13]{}, levels[7] = {0, 1, 1, 1, 1, 1, 1}, zero[7]{}, probation = 100;
    out.write((const char*)crimes, sizeof crimes); out.write((const char*)carCrimes, sizeof carCrimes);
    out.write((const char*)levels, sizeof levels);
    for (int i = 0; i < 11; ++i) out.write((const char*)zero, sizeof zero);
    out.write((const char*)&probation, 4);
}

// The player at the origin facing +Y (the default facing). A civilian (uid 2) 30 units ahead is listed first, then a
// cop (ped type 10, uid 1) 4 units ahead. Both are in the cone and in the fire-sensor sphere.
// Priorities: the civilian 5; the cop 7 while the player has no wanted level, 5 with one. Equal priorities go to the
// nearer band, so the cop is the target only with a wanted level.
static uint32_t aimedPed(Game& g, int wantedLevel) {
    g.wanted.setLevel(wantedLevel, false, true);
    g.player.pos[0] = g.player.pos[1] = g.player.pos[2] = 0;
    g.peds.peds.resize(2);
    auto& civilian = g.peds.peds[0];
    civilian.uid = 2; civilian.type = 0;
    civilian.body.pos[0] = 0; civilian.body.pos[1] = 30 * 4096; civilian.body.pos[2] = 0;
    auto& cop = g.peds.peds[1];
    cop.uid = 1; cop.type = 10;
    cop.body.pos[0] = 0; cop.body.pos[1] = 4 * 4096; cop.body.pos[2] = 0;
    g.targeting.reset();
    g.targeting.handleAiming(g, false);
    return g.targeting.target.kind == 1 ? g.targeting.target.uid : 0;
}

int main() {
    SDL_Init(0);
    const auto dir = std::filesystem::temp_directory_path() / "ctw-targeting-synthetic";
    std::filesystem::create_directories(dir);
    wantedTable(dir / "wanted_tables.bin");
    Game g;
    check(g.wanted.init(dir.string()), "synthetic wanted fixture loads");

    check(aimedPed(g, 0) == 2, "with no wanted level the cop (priority 7) loses to the civilian (priority 5)");
    check(aimedPed(g, 1) == 1, "with a wanted level the cop (priority 5) ties the civilian and the nearer band wins");
    check(aimedPed(g, 0) == 2, "clearing the wanted level again puts the civilian back in front");

    if (failures) return 1;
    std::printf("targeting priority: ok\n");
    return 0;
}
