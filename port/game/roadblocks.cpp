// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "roadblocks.h"
#include "game.h"
#include <algorithm>
#include <cmath>

namespace {
int16_t headingFromDir(int32_t dx, int32_t dy) {
    return (int16_t)std::lround(std::atan2((double)dx, (double)dy) * 32768.0 / 3.14159265358979323846);
}
}   // namespace

// cRoadBlocks::IsAreaClearForRoadBlock
bool RoadBlocks_IsAreaClear(Game& g, const int32_t pos[3], int32_t radius) {
    if (g.collision.ok()) {
        const Collision::Ground gnd = g.collision.ground(pos[0] / 4096.f, pos[1] / 4096.f, pos[2] / 4096.f);
        if (gnd.surface == 2) return false;
    }
    const int64_t r2 = ((int64_t)radius * radius) & ~0xFFFLL;
    for (const Vehicle& car : g.cars) {
        if (car.dead()) continue;
        // Original checks +0x77 & 0xD == 0xD (script/referenced) or (+0x77 & 0xD == 0xC && VehicleID == 0x12)
        if (car.infoId != 0x12 && !car.copDriver) continue;
        const int64_t dx = (int64_t)car.pos[0] - pos[0];
        const int64_t dy = (int64_t)car.pos[1] - pos[1];
        const int64_t dz = (int64_t)car.pos[2] - pos[2];
        const int64_t d2 = dx * dx + dy * dy + dz * dz;
        if (r2 >= d2) return false;
    }
    return true;
}

// cRoadBlocks::CreateCopCar + cRoadBlocks::CreateCop + cRoadBlocks::AddRoadBlock loop
bool RoadBlocks_Place(Game& g, const int32_t centre[3], const int32_t dirIn[3], int lanes) {
    if (lanes < 1) lanes = 1;
    if (!RoadBlocks_IsAreaClear(g, centre, 0x8000)) return false;

    int32_t dir[3] = {dirIn[0], dirIn[1], dirIn[2]};
    Gps::Normalise3(dir);
    const int32_t perpX = dir[1];
    const int32_t perpY = -dir[0];
    const int32_t stepX = perpX << 3;   // 8 units across the road per lane
    const int32_t stepY = perpY << 3;
    int32_t carPos[3] = {
        centre[0] - ((stepX * (lanes - 1)) >> 1),
        centre[1] - ((stepY * (lanes - 1)) >> 1),
        centre[2],
    };
    const int16_t carHeading = headingFromDir(perpX, perpY);
    const int16_t copHeading = headingFromDir(dir[0], dir[1]);

    for (int i = 0; i < lanes; ++i) {
        // cRoadBlocks::CreateCopCar: CreateRandomCar(0x12, false), SetForward(perp), SetVehiclePedType(10, 0), SetPos
        const int idx = g.spawnCar(0x12, carPos, carHeading);
        if (idx >= 0 && idx < (int)g.cars.size()) {
            g.cars[idx].copDriver = true;
            g.cars[idx].siren = true;
        }
        // cRoadBlocks::CreateCop (x2 behind each car: carPos - 2*dir +- perp, facing dir, GiveWeapon(5, -1, false))
        const int32_t bx = carPos[0] - (dir[0] << 1);
        const int32_t by = carPos[1] - (dir[1] << 1);
        const int32_t bz = carPos[2] - (dir[2] << 1);
        const int32_t cop1[3] = {bx + perpX, by + perpY, bz};
        const int32_t cop2[3] = {bx - perpX, by - perpY, bz};
        g.peds.spawnRoadBlockCop(g, cop1, copHeading);
        g.peds.spawnRoadBlockCop(g, cop2, copHeading);

        carPos[0] += stepX;
        carPos[1] += stepY;
    }
    return true;
}

// cRoadBlocks::AddRoadBlock(cPlayer *)
bool RoadBlocks_Add(Game& g) {
    const auto& links = g.localArea.roads();
    if (links.empty() || !g.roads.ok()) return false;
    int32_t centre[3];
    g.focus(centre);
    int32_t fwd[3] = {g.player.fwd[0], g.player.fwd[1], 0};
    if (g.playerCar >= 0 && g.playerCar < (int)g.cars.size()) {
        fwd[0] = g.cars[g.playerCar].fwd[0];
        fwd[1] = g.cars[g.playerCar].fwd[1];
    }
    for (const auto& link : links) {
        const int from = link.a.index, to = link.b.index;
        if (from >= g.roads.count() || to >= g.roads.count()) continue;
        const auto& na = g.roads.node(from);
        const auto& nb = g.roads.node(to);
        if ((na.flags | nb.flags) & 0x800) continue;
        int32_t A[3], B[3], length;
        uint16_t lo, hi;
        g.roads.pos(from, A);
        g.roads.pos(to, B);
        // GetCreatePosition radius 0x14000 (20 units)
        if (!ChordCircle(A, B, centre, 0x14000, lo, hi, length) || (lo == 0 && hi == 4096)) continue;
        int32_t dir[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]};
        Gps::Normalise3(dir);
        auto eval = [&](uint16_t t, int32_t out[3]) {
            for (int k = 0; k < 3; ++k) {
                const int32_t span = (int32_t)(((int64_t)link.length * dir[k]) >> 12);
                out[k] = A[k] + (int32_t)(((int64_t)span * t) >> 12);
            }
        };
        int32_t pt[3];
        bool picked = false;
        for (uint16_t t : {lo, hi}) {
            if (t == 0 || t == 4096) continue;
            eval(t, pt);
            const int64_t ahead = (int64_t)(pt[0] - centre[0]) * fwd[0] + (int64_t)(pt[1] - centre[1]) * fwd[1];
            if (ahead <= 0) continue;
            if (g.view.canSee(pt, 0x5000)) continue;
            picked = true;
            break;
        }
        if (!picked) continue;
        const int lanes = g.roads.meta(from).lanes;
        if (RoadBlocks_Place(g, pt, dir, lanes)) return true;
    }
    return false;
}
