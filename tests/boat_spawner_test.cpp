// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The spawn menus put boats on the water: the mods' vehicle_spawnable / spawn_vehicle (the Cheat Example's F7 menu)
// list every boat record (vehicle types 2 and 3) and spawn one on open water near the player, ahead first, clear of
// the boats already there, with the physical properties of its own record. Synthetic inputs only: a vehicle table of
// a car, a boat, a jet ski and a helicopter, and one collision cell whose west half is land and east half the sea.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "plugins.h"
#include <SDL.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

// Cell (20, 20) covers x -2500..-2450, y -1500..-1450 in a 40 x 40 ground map (1.25 units a square, 2 bits each:
// 1 land, 0 the sea at -7.5). Columns 0..19 (x < -2475) are land, columns 20..39 the sea.
struct CollisionTestAccess {
    static void scene(Collision& col, bool seaToTheEast) {
        col.world_.assign(10000 * 4, 0);
        col.cells_.clear();
        auto cell = std::make_unique<Collision::Cell>();
        cell->loaded = true;
        cell->groundMap.assign(400, 0x55);
        if (seaToTheEast)
            for (int row = 0; row < 40; ++row)
                for (int b = 5; b < 10; ++b) cell->groundMap[row * 10 + b] = 0;
        col.cells_[2020] = std::move(cell);
    }
};

static void setS16(VehicleInfo& vi, int off, int16_t v) { vi.raw[off] = (uint8_t)v; vi.raw[off + 1] = (uint8_t)(v >> 8); }
static void setS32(VehicleInfo& vi, int off, int32_t v) { for (int i = 0; i < 4; ++i) vi.raw[off + i] = (uint8_t)(v >> (8 * i)); }

// A boat record (resource 1994): a 2 x 6 x 3 hull of this mass, the flotation spring of the boat tests.
static VehicleInfo boatInfo(int type, int32_t mass, int16_t halfLength) {
    VehicleInfo vi;
    std::memset(vi.raw, 0, sizeof vi.raw);
    setS16(vi, 0x00, (int16_t)type);
    setS16(vi, 0x28, 0x1000);       // half width 1.0
    setS16(vi, 0x2A, halfLength);   // half length
    setS16(vi, 0x2C, 0x1800);       // half height 1.5
    setS32(vi, 0x50, mass);
    setS16(vi, 0x34, 0x6000);       // BoatSpringStiffness
    setS16(vi, 0x36, 0x6000);       // BoatSpringDamp
    setS32(vi, 0x10C, 1);           // one seat
    return vi;
}

static bool overSea(Game& g, const int32_t p[3]) { return g.collision.ground(p[0] / 4096.f, p[1] / 4096.f, 3.f).surface == 2; }
static double dist(const int32_t a[3], const int32_t b[3]) {
    const double dx = (a[0] - b[0]) / 4096.0, dy = (a[1] - b[1]) / 4096.0;
    return std::sqrt(dx * dx + dy * dy);
}

int main() {
    SDL_Init(0);
    Game& g = TheGame();
    const CtwHostApi& api = Plugins_HostApi();
    g.vehicleInfos.resize(4);
    std::memset(g.vehicleInfos[0].raw, 0, sizeof g.vehicleInfos[0].raw);   // a car (type 0)
    g.vehicleInfos[0].raw[0x94] = 1;                                         // (its driver door)
    g.vehicleInfos[1] = boatInfo(2, 0x28000, 0x3000);                       // a boat, mass 40
    g.vehicleInfos[2] = boatInfo(3, 0x0C000, 0x1400);                       // a jet ski, mass 12
    std::memset(g.vehicleInfos[3].raw, 0, sizeof g.vehicleInfos[3].raw);
    g.vehicleInfos[3].raw[0] = 4;                                            // a helicopter (not ported)

    check(api.vehicle_spawnable(0) && api.vehicle_spawnable(1) && api.vehicle_spawnable(2),
          "cars, boats and the jet ski are in the spawn menu");
    check(!api.vehicle_spawnable(3) && !api.vehicle_spawnable(-1) && !api.vehicle_spawnable(4),
          "helicopters and bad ids are not");

    // On the quay (x -2480, land) facing east, the sea 5 units ahead: the boat goes on the water in front.
    CollisionTestAccess::scene(g.collision, true);
    g.player.pos[0] = -2480 * 4096; g.player.pos[1] = -1475 * 4096; g.player.pos[2] = 0;
    g.player.setHeading(0x4000);   // east: forward = (sin h, cos h) = +x
    check(api.spawn_vehicle(1) == 1 && g.boats.size() == 1, "a boat spawns");
    if (g.boats.size() != 1) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    const Boat& boat = g.boats[0];
    check(boat.infoId == 1 && boat.mass() == 0x28000 && !boat.jetSki(), "it is that record's boat, with its mass");
    check(overSea(g, boat.pos) && boat.pos[0] > -2475 * 4096 + 0x1000 * 4, "it is on the sea, its hull clear of the quay");
    check(boat.pos[0] > g.player.pos[0] && std::abs(boat.pos[1] - g.player.pos[1]) < 0x1000 && dist(boat.pos, g.player.pos) < 15,
          "it is straight ahead of the player, close by");
    check(boat.heading() > 0x3F00 && boat.heading() < 0x4100, "it faces the way the player faces");

    // Facing west (inland), the jet ski still finds the sea, behind the player, and not where the boat is.
    g.player.setHeading((int16_t)0xC000);
    check(api.spawn_vehicle(2) == 1 && g.boats.size() == 2, "a jet ski spawns with the sea behind the player");
    if (g.boats.size() != 2) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    check(g.boats[1].infoId == 2 && g.boats[1].jetSki() && g.boats[1].mass() == 0x0C000, "it is the jet ski, with its mass");
    check(overSea(g, g.boats[1].pos) && dist(g.boats[1].pos, g.boats[0].pos) >= (0x3000 + 0x1400) / 4096.0 + 1.5,
          "on the sea, clear of the first boat");

    // Both float: after ten seconds of frames each rides the sea surface (-7.5) by its own record's buoyancy.
    for (int i = 0; i < 300; ++i) for (Boat& b : g.boats) g.stepBoat(b);
    for (const Boat& b : g.boats) {
        const double z = b.pos[2] / 4096.0;
        std::fprintf(stderr, "boat %d at (%.2f, %.2f, %.2f)\n", b.infoId, b.pos[0] / 4096.0, b.pos[1] / 4096.0, z);
        check(z > -9.5 && z < -5.5 && b.up[2] > 0xE00, "a spawned boat floats upright on the sea");
    }

    // From the player's boat, the next one spawns near it, on the water, clear of both.
    g.playerBoat = 0;
    const size_t before = g.boats.size();
    check(api.spawn_vehicle(1) == 1 && g.boats.size() == before + 1, "a boat spawns while the player drives one");
    if (g.boats.size() == before + 1) {
        const Boat& b = g.boats.back();
        check(overSea(g, b.pos) && dist(b.pos, g.boats[0].pos) < 60 && dist(b.pos, g.boats[0].pos) >= 2 * (0x3000 / 4096.0) + 1.4,
              "near the player's boat and clear of it");
    }
    g.playerBoat = -1;

    // No water within reach: nothing spawns, and the menu says so (0).
    CollisionTestAccess::scene(g.collision, false);
    const size_t boats = g.boats.size();
    check(api.spawn_vehicle(1) == 0 && g.boats.size() == boats, "no boat on dry land");
    check(api.spawn_vehicle(3) == 0 && g.boats.size() == boats && g.cars.empty(), "a helicopter id spawns nothing");
    // Cars still spawn as before.
    check(api.spawn_vehicle(0) == 1 && g.cars.size() == 1 && g.boats.size() == boats, "a car id still spawns a car");

    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    else std::printf("boat spawner: ok\n");
    return failures ? 1 : 0;
}
