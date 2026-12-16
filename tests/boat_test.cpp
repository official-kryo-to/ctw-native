// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Bateaux B: a boat placed on the water settles at the surface (it neither sinks nor flies off) and stays upright,
// driven by cBoat's flotation model (buoyancy spring + damper at the hull-box corners vs gravity). Synthetic inputs
// only: no game data, no window. With a null collision the boat floats on the open-sea surface (-7.5), exactly as
// cBoat::GetGroundForBoat synthesises it when there is no ground mesh.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "vehicle.h"
#include "boat.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cmath>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

struct BoatTestAccess {
    static int32_t stiffness(const Boat& b) { return b.springStiffness_; }
    static int32_t damp(const Boat& b) { return b.springDamp_; }
    static int32_t mass(const Boat& b) { return b.mass_; }
    static int32_t hx(const Boat& b) { return b.hx; }
    static int32_t hy(const Boat& b) { return b.hy; }
    // Roll the hull ~16 deg about its forward (Y) axis to prove the buoyancy torque levels it again. The integrator
    // drives the entity matrix from the quaternion, so set q_ and rebuild the matrix.
    static void rollLeft(Boat& b) {
        const double half = 16.0 * 3.14159265358979 / 180.0 * 0.5;
        b.q_[0] = 0; b.q_[1] = (float)std::sin(half); b.q_[2] = 0; b.q_[3] = (float)std::cos(half);
        b.syncFromIntegrator();
    }
};

// A synthetic boat record (resource 1994, 0x138 bytes): type 2, a 2 x 6 x 3 hull, 40-unit mass. The buoyancy spring
// carries the weight ~1.6 below the keel line, so the tall hull floats with its deck ~1.4 above the surface, and the
// damper settles it without ringing. (The ×30, four-corner buoyancy sum makes the effective spring strong, so a heavy
// hull with a moderate stiffness is the stable regime for the 30 Hz integrator.)
static const double kHullHeight = 3.0;   // 2 * hz, with hz = 1.5
static VehicleInfo makeBoatInfo() {
    VehicleInfo vi;
    std::memset(vi.raw, 0, sizeof vi.raw);
    auto s16 = [&](int off, int16_t v) { vi.raw[off] = (uint8_t)v; vi.raw[off + 1] = (uint8_t)(v >> 8); };
    auto s32 = [&](int off, int32_t v) { for (int i = 0; i < 4; ++i) vi.raw[off + i] = (uint8_t)(v >> (8 * i)); };
    s16(0x00, 2);          // type = 2 (boat)
    s16(0x02, 1);          // model id (unused here)
    s16(0x28, 0x1000);     // width  -> hx 1.0
    s16(0x2A, 0x3000);     // length -> hy 3.0
    s16(0x2C, 0x1800);     // height -> hz 1.5
    s16(0x2E, 0); s16(0x30, 0); s16(0x32, 0);   // centre of gravity
    s32(0x50, 0x28000);    // mass 40.0
    s16(0x34, 0x6000);     // BoatSpringStiffness (6.0)
    s16(0x36, 0x6000);     // BoatSpringDamp (6.0)
    return vi;
}

static void settle(Boat& b, int frames) { for (int i = 0; i < frames; ++i) { b.act(nullptr); b.process(nullptr); } }

// Settled, the hull rides the swell (cBoat::GetWaterHeight's wave, 1.0 high, on each corner's phase): over two wave
// periods its height stays inside a band narrower than the wave and it never runs off up or down.
static bool ridesTheSwell(Boat& b, double& mid) {
    double lo = 1e9, hi = -1e9, vmax = 0;
    for (int i = 0; i < 102; ++i) {
        settle(b, 1);
        lo = std::min(lo, b.pos[2] / 4096.0); hi = std::max(hi, b.pos[2] / 4096.0);
        vmax = std::max(vmax, std::fabs(b.vel[2] / 4096.0));
    }
    mid = (lo + hi) / 2;
    std::fprintf(stderr, "swell: z %.3f .. %.3f, |vz| <= %.3f\n", lo, hi, vmax);
    return hi - lo < 1.0 && vmax < 2.0;
}

int main() {
    const int32_t sea = (int32_t)0xFFFF8800;   // -7.5, the open-sea surface cBoat::GetGroundForBoat synthesises
    const double surf = sea / 4096.0;
    const VehicleInfo vi = makeBoatInfo();

    // The record is read into the boat's physical properties (cBoat::SetPropertiesFromVehicleInfo).
    {
        Boat b;
        int32_t p[3] = {0, 0, sea};
        b.init(vi, 0x25, p, 0);
        check(BoatTestAccess::stiffness(b) == 0x6000, "BoatSpringStiffness read from record +0x34");
        check(BoatTestAccess::damp(b) == 0x6000, "BoatSpringDamp read from record +0x36");
        check(BoatTestAccess::mass(b) == 0x28000, "mass read from record +0x50");
        check(BoatTestAccess::hx(b) == 0x1000 && BoatTestAccess::hy(b) == 0x3000, "hull half extents from the box");
    }

    // Placed in the water (as Game::spawnBoat does, the hull dipped below the surface): it settles at a steady
    // waterline with the deck above water and stays there - it does not sink and it does not fly off.
    double restZ = 0;
    {
        Boat b;
        int32_t p[3] = {0, 0, sea - 0x1000};   // keel 1 unit below the surface
        b.init(vi, 0x25, p, 0);
        settle(b, 2500);
        restZ = b.pos[2] / 4096.0;
        std::fprintf(stderr, "float: z=%.3f waterline=%.3f deck=%.3f vel=%.5f up.z=%d\n",
                     restZ, surf - restZ, restZ + kHullHeight - surf, b.vel[2] / 4096.0, b.up[2]);
        check(restZ < surf, "the keel settles below the surface (the hull floats in the water)");
        check(restZ + kHullHeight > surf + 0.3, "the deck stays above the water (it does not sink away)");
        check(ridesTheSwell(b, restZ), "the boat rides the swell at its waterline");
        check(b.up[2] > 0x0F00, "the boat stays upright");
        check(b.inWater, "a floating boat is in the water");
    }

    // Started deeper under the surface: buoyancy lifts it back to the same waterline (it does not sink).
    {
        Boat b;
        int32_t p[3] = {0, 0, sea - 0x3000};   // 3 units under the surface
        b.init(vi, 0x25, p, 0);
        settle(b, 2500);
        double z = b.pos[2] / 4096.0;
        std::fprintf(stderr, "rise:  z=%.3f vel=%.5f\n", z, b.vel[2] / 4096.0);
        check(z + kHullHeight > surf + 0.3, "a submerged boat rises back so its deck clears the water");
        check(ridesTheSwell(b, z), "it settles into riding the swell");
        check(std::abs(z - restZ) < 0.3, "both starts settle at the same waterline (one stable equilibrium)");
    }

    // Rolled ~16 deg, the off-centre buoyancy torque levels the hull again.
    {
        Boat b;
        int32_t p[3] = {0, 0, sea - 0x1000};
        b.init(vi, 0x25, p, 0);
        BoatTestAccess::rollLeft(b);
        const int32_t rolledUpZ = b.up[2];
        settle(b, 3000);
        std::fprintf(stderr, "roll:  rolled up.z=%d -> settled up.z=%d angVel=%d %d %d\n",
                     rolledUpZ, b.up[2], b.angVel[0], b.angVel[1], b.angVel[2]);
        check(rolledUpZ < 0x0FC0, "the hull really started rolled");
        check(b.up[2] > rolledUpZ + 0x20, "the boat self-levels after being rolled");
    }

    if (failures == 0) std::fprintf(stderr, "boat flotation: all checks passed\n");
    return failures;
}
