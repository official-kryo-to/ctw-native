// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "roadblocks.h"
#include "game.h"
#include "sound.h"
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

namespace {
std::vector<StingerTrap> gStingers;
constexpr int32_t kStingerHalfX = 20480;   // qword_47DE10[0]: 5.0 units across the road
constexpr int32_t kStingerHalfY = 819;     // qword_47DE10[1]: 0.2 units along the road
constexpr int32_t kStingerHalfZ = 0x800;   // 0.5 units vertically
constexpr int32_t kStingerMaxDist = 120 * 4096;
}   // namespace

void RoadBlocks_ClearStingers() { gStingers.clear(); }
int RoadBlocks_StingerCount() { return (int)gStingers.size(); }

// cRoadBlocks::AddStingerTrap + cStinger::cStinger
bool RoadBlocks_PlaceStinger(Game& g, const int32_t pos[3], const int32_t fwdIn[3], int lanes, int32_t laneWidth) {
    if (!RoadBlocks_IsAreaClear(g, pos, 0x8000)) return false;
    int32_t fwd[3] = {fwdIn[0], fwdIn[1], fwdIn[2]};
    Gps::Normalise3(fwd);
    const int32_t right[3] = {fwd[1], -fwd[0], 0};
    // Cop placed at pos + (lanes * laneWidth / 2) * right, facing right
    const int32_t halfRoad = (int32_t)(((int64_t)laneWidth * (lanes << 12)) >> 13);
    int32_t copPos[3] = {
        pos[0] + (int32_t)(((int64_t)halfRoad * right[0]) >> 12),
        pos[1] + (int32_t)(((int64_t)halfRoad * right[1]) >> 12),
        pos[2] + (int32_t)(((int64_t)halfRoad * right[2]) >> 12),
    };
    g.peds.spawnRoadBlockCop(g, copPos, headingFromDir(right[0], right[1]));
    // cStinger::cStinger: placed at copPos - (laneWidth / 2) * right, z + 0x333
    const int32_t halfLane = laneWidth >> 1;
    StingerTrap s;
    s.pos[0] = copPos[0] - (int32_t)(((int64_t)halfLane * right[0]) >> 12);
    s.pos[1] = copPos[1] - (int32_t)(((int64_t)halfLane * right[1]) >> 12);
    s.pos[2] = copPos[2] - (int32_t)(((int64_t)halfLane * right[2]) >> 12) + 0x333;
    for (int k = 0; k < 3; ++k) { s.fwd[k] = fwd[k]; s.right[k] = right[k]; }
    if (gStingers.size() >= 8) gStingers.erase(gStingers.begin());
    gStingers.push_back(s);
    return true;
}

// cRoadBlocks::AddStingerTrap(cPlayer *): targets 69 units (0x45 * fwd) ahead of the player on a road link
bool RoadBlocks_AddStinger(Game& g) {
    const auto& links = g.localArea.roads();
    if (links.empty() || !g.roads.ok()) return false;
    int32_t centre[3];
    g.focus(centre);
    int32_t fwd[3] = {g.player.fwd[0], g.player.fwd[1], 0};
    if (g.playerCar >= 0 && g.playerCar < (int)g.cars.size()) {
        fwd[0] = g.cars[g.playerCar].fwd[0];
        fwd[1] = g.cars[g.playerCar].fwd[1];
    }
    const int32_t target[3] = {centre[0] + fwd[0] * 0x45, centre[1] + fwd[1] * 0x45, centre[2]};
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
        if (!ChordCircle(A, B, target, 0x3000, lo, hi, length)) continue;
        int32_t dir[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]};
        Gps::Normalise3(dir);
        const uint16_t mid = (uint16_t)((lo + hi) >> 1);
        int32_t pt[3];
        for (int k = 0; k < 3; ++k) {
            const int32_t span = (int32_t)(((int64_t)link.length * dir[k]) >> 12);
            pt[k] = A[k] + (int32_t)(((int64_t)span * mid) >> 12);
        }
        if (g.view.canSee(pt, 0x5000)) continue;
        const RoadMeta meta = g.roads.meta(from);
        if (RoadBlocks_PlaceStinger(g, pt, dir, meta.lanes, meta.halfWidth << 1)) return true;
    }
    return false;
}

// cStinger::OnCollision: any wheeled vehicle overlapping the stinger's OBB bursts both front (0) and rear (1) tyres
void RoadBlocks_ProcessStingers(Game& g) {
    if (gStingers.empty()) return;
    int32_t centre[3];
    g.focus(centre);
    for (auto it = gStingers.begin(); it != gStingers.end();) {
        const int64_t pdx = (int64_t)it->pos[0] - centre[0], pdy = (int64_t)it->pos[1] - centre[1];
        if (pdx * pdx + pdy * pdy > (int64_t)kStingerMaxDist * kStingerMaxDist) {
            it = gStingers.erase(it);
            continue;
        }
        for (Vehicle& car : g.cars) {
            if (car.dead()) continue;
            const int32_t dx = car.pos[0] - it->pos[0];
            const int32_t dy = car.pos[1] - it->pos[1];
            const int32_t dz = car.pos[2] - it->pos[2];
            if (std::abs(dz) > kStingerHalfZ + car.hz) continue;
            const int32_t localX = (int32_t)(((int64_t)dx * it->right[0] + (int64_t)dy * it->right[1]) >> 12);
            const int32_t localY = (int32_t)(((int64_t)dx * it->fwd[0] + (int64_t)dy * it->fwd[1]) >> 12);
            if (std::abs(localX) <= kStingerHalfX + car.hx && std::abs(localY) <= kStingerHalfY + car.hy) {
                if (car.burstTyre(0)) TheSound().burstTyre(car);
                if (car.burstTyre(1)) TheSound().burstTyre(car);
            }
        }
        ++it;
    }
}
