// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Police road blocks on synthetic data: cWantedManager::Process's 128-frame roll, cRoadBlocks::IsAreaClearForRoadBlock,
// cRoadBlocks::AddRoadBlock / CreateCopCar / CreateCop placement geometry.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "roadblocks.h"
#include <SDL.h>
#include <cstdio>
#include <filesystem>
#include <fstream>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

static void writeWantedFixture(const std::filesystem::path& path, uint8_t roadBlockChance) {
    std::ofstream out(path, std::ios::binary);
    out.write("CTWWANT1", 8);
    const uint16_t thresholds[8] = {0, 40, 150, 500, 1000, 2000, 4000, 8000};
    for (int i = 0; i < 8; ++i) {
        const uint8_t rb = i >= 3 ? roadBlockChance : 0;
        const uint8_t st = 0;
        out.write((const char*)&thresholds[i], 2);
        out.write((const char*)&rb, 1);
        out.write((const char*)&st, 1);
    }
    const uint16_t crimes[26]{};
    const int32_t carCrimes[13]{}, levels[7] = {0, 1, 1, 1, 1, 1, 1}, zero[7]{}, probation = 100;
    out.write((const char*)crimes, sizeof crimes);
    out.write((const char*)carCrimes, sizeof carCrimes);
    out.write((const char*)levels, sizeof levels);
    for (int i = 0; i < 11; ++i) out.write((const char*)zero, sizeof zero);
    out.write((const char*)&probation, 4);
}

int main() {
    SDL_Init(0);
    Game& g = TheGame();
    const auto dir = std::filesystem::temp_directory_path() / "ctw-roadblocks-synthetic";
    std::filesystem::create_directories(dir);
    writeWantedFixture(dir / "wanted_tables.bin", 100);
    check(g.wanted.init(dir.string()), "synthetic wanted fixture loads");

    // Populate minimal vehicleInfos (at least 0x13 entries so vehicle 0x12 exists)
    g.vehicleInfos.assign(0x14, VehicleInfo{});
    g.cars.clear();
    g.peds.clear();

    // 1. WantedManager::process triggers roadBlockPending at level >= 3, inVehicle, every 128 frames
    {
        const int32_t pos[3] = {0, 0, 0};
        g.wanted.setLevel(2, false, true);
        g.wanted.process(127, pos, true);
        check(!g.wanted.takeRoadBlockRequest(), "wanted level 2 does not request a road block");
        g.wanted.setLevel(3, false, true);
        g.wanted.process(126, pos, true);
        check(!g.wanted.takeRoadBlockRequest(), "non-128th frame does not request a road block");
        g.wanted.process(127, pos, false);
        check(!g.wanted.takeRoadBlockRequest(), "on foot at level 3 does not request a road block");
        g.wanted.process(127, pos, true);
        check(g.wanted.takeRoadBlockRequest(), "driving at level 3 on frame 127 requests a road block");
        check(!g.wanted.takeRoadBlockRequest(), "takeRoadBlockRequest clears the pending flag");
    }

    // 2. RoadBlocks_Place geometry: 2 lanes along +Y -> perp = (+1, 0), 2 cop cars 8 units apart at X = -4, +4
    {
        g.cars.clear();
        g.peds.clear();
        const int32_t centre[3] = {100 * 4096, 200 * 4096, 0};
        const int32_t north[3] = {0, 4096, 0};
        check(RoadBlocks_IsAreaClear(g, centre, 0x8000), "empty area is clear for road block");
        check(RoadBlocks_Place(g, centre, north, 2), "2-lane road block places successfully");
        check(g.cars.size() == 2, "2-lane road block spawns 2 cop cars");
        if (g.cars.size() == 2) {
            check(g.cars[0].infoId == 0x12 && g.cars[1].infoId == 0x12, "road block cars are vehicle 0x12 (Cop Car)");
            check(g.cars[0].pos[0] == 96 * 4096 && g.cars[0].pos[1] == 200 * 4096,
                  "first cop car placed 4 units left of centre");
            check(g.cars[1].pos[0] == 104 * 4096 && g.cars[1].pos[1] == 200 * 4096,
                  "second cop car placed 4 units right of centre (8 units apart)");
        }
        // Existing cop cars block overlapping road block within 8 units (0x8000)
        check(!RoadBlocks_IsAreaClear(g, centre, 0x8000), "existing cop car blocks overlapping road block");
        check(!RoadBlocks_Place(g, centre, north, 2), "overlapping road block is rejected");
    }

    // 3. Stinger traps (cRoadBlocks::AddStingerTrap + cStinger::OnCollision + cWheeledVehicle::BurstTyre)
    {
        RoadBlocks_ClearStingers();
        g.cars.clear();
        g.player.pos[0] = 300 * 4096; g.player.pos[1] = 400 * 4096; g.player.pos[2] = 0;
        const int32_t pos[3] = {300 * 4096, 400 * 4096, 0};
        const int32_t north[3] = {0, 4096, 0};
        check(RoadBlocks_PlaceStinger(g, pos, north, 1, 5 * 4096) && RoadBlocks_StingerCount() == 1,
              "stinger trap places on clear road");
        // Spawn a car away from the stinger: tyres stay intact
        const int32_t farPos[3] = {300 * 4096, 420 * 4096, 0};
        const int idx = g.spawnCar(0, farPos, 0);
        check(idx >= 0, "test car spawns");
        if (idx >= 0) {
            RoadBlocks_ProcessStingers(g);
            check(!g.cars[idx].tyreBurst(0) && !g.cars[idx].tyreBurst(1), "car clear of stinger keeps intact tyres");
            // Drive over the stinger: both front (0) and rear (1) tyres burst
            g.cars[idx].pos[0] = 300 * 4096;
            g.cars[idx].pos[1] = 400 * 4096;
            g.cars[idx].pos[2] = 0;
            RoadBlocks_ProcessStingers(g);
            check(g.cars[idx].tyreBurst(0) && g.cars[idx].tyreBurst(1),
                  "driving over a stinger strip bursts both front and rear tyres");
        }
        // Moving far away cleans up the stinger
        g.player.pos[0] = g.player.pos[1] = 0;
        RoadBlocks_ProcessStingers(g);
        check(RoadBlocks_StingerCount() == 0, "stinger strip despawns when player moves far away");
        RoadBlocks_ClearStingers();
    }

    std::filesystem::remove_all(dir);
    std::fprintf(stderr, failures ? "roadblocks test: %d failures\n" : "roadblocks test ok\n", failures);
    SDL_Quit();
    return failures ? 1 : 0;
}
