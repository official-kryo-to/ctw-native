// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Bateaux C: a boat drives. cBoat::Act turns the yoke into control flags, cBoatEngine::Update spins the propeller up,
// cBoat::CalcForces pushes along the rudder at the stern and drags the hull through the water, UpdateSteering swings
// the rudder inside the speed's lock and HandleFreeze stops it once let go. Synthetic record, no game data, no window:
// with a null collision the boat is on the open sea (-7.5), as cBoat::GetGroundForBoat synthesises it.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "vehicle.h"
#include "boat.h"
#include "random.h"
#include <cstdio>
#include <cstring>
#include <cmath>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

struct BoatDriveTestAccess {
    static uint32_t flags(const Boat& b) { return b.flags_; }
    static int32_t steerLock(const Boat& b) { return b.steerLock_; }
    static void setCollidedPrev(Boat& b) { b.collidedPrev_ = true; b.collided_ = false; }
    static int32_t bobTimer(const Boat& b) { return b.bobTimer_; }
};

// A made-up boat record (resource 1994, 0x138 bytes) of the size of the game's small boats: a 4 x 15 x 8 hull of mass
// 2.0, a 6000 rpm engine reaching full revs in a second, quadratic drag 0.023 along and 0.25 across the bow.
static VehicleInfo makeBoatInfo() {
    VehicleInfo vi;
    std::memset(vi.raw, 0, sizeof vi.raw);
    auto s16 = [&](int off, int16_t v) { vi.raw[off] = (uint8_t)v; vi.raw[off + 1] = (uint8_t)(v >> 8); };
    auto s32 = [&](int off, int32_t v) { for (int i = 0; i < 4; ++i) vi.raw[off + i] = (uint8_t)(v >> (8 * i)); };
    s16(0x00, 2);                                        // type 2: a boat
    s16(0x28, 0x2000); s16(0x2A, 0x7800); s16(0x2C, 0x4000);   // width 2, length 7.5, height 4 (half extents)
    s32(0x50, 0x2000);                                   // mass 2.0
    s16(0x34, 0xC00); s16(0x36, 0x180);                  // BoatSpringStiffness 0.75, BoatSpringDamp 0.09
    s16(0x40, 0x60); s16(0x42, 0x400);                   // BoatFrontLong / Lat
    s16(0x44, 0x60); s16(0x46, 0x1D0);                   // BoatBackLong / Lat
    s16(0x3E, 8);                                        // BoatDrag
    s32(0x58, 0x10);                                     // BoatPropellerForce
    s32(0x6C, 0x1000);                                   // BoatTimeToGetToMaxRPM 1.0
    s32(0x70, 0x1770000);                                // max rpm 6000.0
    s32(0x60, 0x78000); s32(0x64, 0x1E000); s32(0x68, 0x800);   // steering lock 120 deg, 30 deg a frame, 0.5 deg/mph
    s16(0x38, 0x4000); s32(0x54, 0x4000); s32(0x5C, 0x4000); s16(0x48, 0x4000);   // the hand-brake factors: 4.0
    return vi;
}

static const int32_t kSea = (int32_t)0xFFFF8800;   // -7.5

static Boat makeBoat(const VehicleInfo& vi, int16_t heading, int32_t z = kSea - 0x1000) {
    Boat b;
    int32_t p[3] = {0, 0, z};
    b.init(vi, 0x25, p, heading);
    return b;
}

static void drive(Boat& b, int frames, int32_t throttle, int32_t steer, bool handbrake = false) {
    Boat::Controls c;
    c.throttle = throttle; c.steer = steer; c.handbrake = handbrake;
    for (int i = 0; i < frames; ++i) { b.act(nullptr, c); b.process(nullptr); }
}

static double flatSpeed(const Boat& b) { return std::hypot(b.vel[0] / 4096.0, b.vel[1] / 4096.0); }
static int headingDelta(int16_t a, int16_t b) { return (int16_t)(uint16_t)((uint16_t)a - (uint16_t)b); }

int main() {
    const VehicleInfo vi = makeBoatInfo();

    // cBoatEngine::Update: ahead, the revs climb from the idle speed (300.0, the global the static initializer sets)
    // by maxRpm / time * 17 / 512 a frame up to the top; let go, they fall back to idle; flag 2 shifts gear.
    {
        BoatEngine e;
        e.maxRpm = 0x1770000; e.timeToMaxRpm = 0x1000;
        e.update(1);
        check(e.rpm == 0x12C000 + 816000, "the first throttle frame starts from idle plus one step (816000)");
        for (int i = 0; i < 40; ++i) e.update(1);
        check(e.rpm == 0x1770000, "the revs stop at the top speed");
        check(e.inGear(), "above 1000.0 rpm the engine is in gear");
        e.update(0);
        check(e.rpm == 0x1770000 - 816000, "let go, the revs fall a step a frame");
        for (int i = 0; i < 40; ++i) e.update(0);
        check(e.rpm == kBoatIdleRpm && !e.inGear(), "and settle at idle, out of gear");
        e.update(2);
        check(e.gear == -1 && e.rpm == kBoatIdleRpm, "flag 2 shifts into reverse at idle");
        BoatEngine z;   // (an engine with no spin-up time: the binary's sdiv by zero gives 0, no step)
        z.maxRpm = 0x1770000; z.update(1);
        check(z.rpm == kBoatIdleRpm, "a zero spin-up time never leaves idle");
    }

    // cBoat::Act: the yoke's signs become the control flags.
    {
        Boat b = makeBoat(vi, 0);
        Boat::Controls c;
        c.throttle = 1; c.steer = -1; c.handbrake = true;
        b.act(nullptr, c);
        check(BoatDriveTestAccess::flags(b) == (1u | 4u | 0x10u), "throttle ahead, steer left, hand-brake: 1|4|0x10");
        c = Boat::Controls{}; c.steer = 1;
        b.act(nullptr, c);
        check(BoatDriveTestAccess::flags(b) == 8u, "steer right alone: 8");
    }

    // Full throttle ahead: the boat gets going along its heading, the hull drag holds it at a top speed.
    double cruise = 0;
    {
        Boat b = makeBoat(vi, 0);
        drive(b, 30, 0, 0);   // settle on the water first
        const int32_t x0 = b.pos[0], y0 = b.pos[1];
        drive(b, 150, 1, 0);
        const double dx = (b.pos[0] - x0) / 4096.0, dy = (b.pos[1] - y0) / 4096.0;
        cruise = flatSpeed(b);
        std::fprintf(stderr, "ahead:   moved %.2f, %.2f  speed %.2f  rpm %.0f  heading %d\n", dx, dy, cruise,
                     b.engine().rpm / 4096.0, b.heading());
        check(b.engine().rpm == 0x1770000, "the engine is at full revs");
        check(dy > 40.0, "full throttle drives the boat forward (+y at heading 0)");
        check(std::fabs(dx) < 0.05 * dy, "straight ahead: hardly any sideways drift");
        check(cruise > 10.0 && cruise < 40.0, "it reaches a top speed the water drag holds");
        drive(b, 60, 1, 0);
        check(std::fabs(flatSpeed(b) - cruise) < 0.1 * cruise, "and keeps it (the drag balances the thrust)");
    }

    // The same at heading 90 degrees: it goes where its bow points.
    {
        Boat b = makeBoat(vi, 0x4000);
        drive(b, 30, 0, 0);
        const int32_t x0 = b.pos[0], y0 = b.pos[1];
        drive(b, 120, 1, 0);
        const double dx = (b.pos[0] - x0) / 4096.0, dy = (b.pos[1] - y0) / 4096.0;
        const double along = dx * b.fwd[0] / 4096.0 + dy * b.fwd[1] / 4096.0;
        std::fprintf(stderr, "turned:  moved %.2f, %.2f  along the bow %.2f\n", dx, dy, along);
        check(along > 30.0, "a boat facing 90 degrees drives along its own forward axis");
        check(std::hypot(dx, dy) - along < 0.05 * along, "and not sideways");
    }

    // The rudder turns it: right steering swings the bow right (forward gains +x, the heading grows), left the other
    // way, and the steering lock shrinks as the boat speeds up.
    {
        Boat r = makeBoat(vi, 0), l = makeBoat(vi, 0);
        drive(r, 30, 0, 0); drive(l, 30, 0, 0);
        const int32_t lockAtRest = r.steeringLockForCurrentSpeed(Boat::Controls{});
        drive(r, 90, 1, 0); drive(l, 90, 1, 0);
        const int32_t lockAtSpeed = r.steeringLockForCurrentSpeed(Boat::Controls{});
        Boat::Controls full; full.fullLock = true;
        const int16_t h0 = r.heading();
        drive(r, 45, 1, 1); drive(l, 45, 1, -1);
        std::fprintf(stderr, "steer:   right dh %d fwd.x %d, left dh %d fwd.x %d, rudder %d, lock rest %d speed %d\n",
                     headingDelta(r.heading(), h0), r.fwd[0], headingDelta(l.heading(), h0), l.fwd[0], r.steering(),
                     lockAtRest, lockAtSpeed);
        const int32_t half = BoatDriveTestAccess::steerLock(r) >> 1;
        check(BoatDriveTestAccess::steerLock(r) == (int32_t)(0x78000LL * 0x3244 / 737280), "the lock: 120 degrees in radians");
        check(lockAtRest <= half && lockAtRest > half - 0x40, "nearly at rest (bobbing) the lock is about half the full lock");
        check(lockAtSpeed < lockAtRest - 0x400, "the lock shrinks with speed (BoatSteeringReduction per mph)");
        check(r.steeringLockForCurrentSpeed(full) == half, "+0x99 keeps the full half-lock at any speed");
        check(std::abs(r.steering() - r.steeringLockForCurrentSpeed(Boat::Controls{})) < 0x40,
              "held right, the rudder sits at the lock for the speed");
        check(headingDelta(r.heading(), h0) > 0x1000 && r.fwd[0] > 0x400, "right steering turns the boat right");
        check(headingDelta(l.heading(), h0) < -0x1000 && l.fwd[0] < -0x400, "left steering turns it left");
        // let go of the rudder: it straightens and HandleFreeze holds the new heading
        drive(r, 60, 1, 0);
        const int16_t h1 = r.heading();
        drive(r, 60, 1, 0);
        std::fprintf(stderr, "hold:    rudder %d  heading drift %d\n", r.steering(), headingDelta(r.heading(), h1));
        check(r.steering() == 0, "let go, the rudder straightens");
        check(std::abs(headingDelta(r.heading(), h1)) < 0x80, "and the boat holds its heading");
    }

    // Throttle released: the revs drop, the drag slows the hull and below 7 mph HandleFreeze stops it.
    {
        Boat b = makeBoat(vi, 0);
        drive(b, 30, 0, 0);
        drive(b, 150, 1, 0);
        const double v0 = flatSpeed(b);
        drive(b, 30, 0, 0);
        const double v1 = flatSpeed(b);
        drive(b, 400, 0, 0);
        const double v2 = flatSpeed(b);
        std::fprintf(stderr, "release: %.2f -> %.2f -> %.4f  rpm %.0f\n", v0, v1, v2, b.engine().rpm / 4096.0);
        check(b.engine().rpm == kBoatIdleRpm, "the engine falls back to idle");
        check(v1 < 0.9 * v0, "let go, the boat slows down (the revs take ~25 frames to drop under 1000)");
        check(v2 < 0.05, "and comes to a stop");
    }

    // Coasting with the rudder over (the engine under 1000 rpm): the stern is pushed across, so the hull turns more
    // than with the rudder straight. The hand-brake factors make the water drag stronger.
    {
        Boat a = makeBoat(vi, 0);
        drive(a, 30, 0, 0);
        drive(a, 150, 1, 0);
        Boat s = a, h = a;
        const int16_t start = a.heading();
        drive(a, 40, 0, 0);
        drive(s, 40, 0, 1);
        drive(h, 40, 0, 0, true);
        std::fprintf(stderr, "coast:   straight dh %d, rudder dh %d (start %d), speed %.2f vs hand-brake %.2f\n",
                     headingDelta(a.heading(), start), headingDelta(s.heading(), start), start, flatSpeed(a), flatSpeed(h));
        check(std::abs(headingDelta(s.heading(), a.heading())) > 0x400, "coasting, the rudder still turns the hull");
        check(flatSpeed(h) < 0.9 * flatSpeed(a), "the hand-brake drags the hull to a stop sooner");
    }

    // Astern: a negative throttle shifts into reverse (flag 2), then opens the engine backwards (half the push).
    {
        Boat b = makeBoat(vi, 0);
        drive(b, 30, 0, 0);
        const int32_t y0 = b.pos[1];
        drive(b, 1, -1, 0);
        check(b.engine().gear == -1, "the first frame astern shifts into reverse");
        drive(b, 120, -1, 0);
        const double dy = (b.pos[1] - y0) / 4096.0;
        std::fprintf(stderr, "astern:  moved %.2f  gear %d\n", dy, b.engine().gear);
        check(dy < -10.0, "astern the boat backs away from its bow");
    }

    // Dropped onto the water from 60 units up, it splashes once (Explosion::AddExplosion type 8), as it hits the sea.
    // (The propeller counts as in the water a wave height, 1.0, over the surface, so the hull must come down more than
    // that in one frame - from 20 units up it falls 1.1 a frame and the propeller marks it in the water first.)
    {
        Boat b = makeBoat(vi, 0, kSea + 0x3C000);
        int splashes = 0, frame = -1;
        for (int i = 0; i < 120; ++i) {
            b.act(nullptr);
            if (b.waterSplashed) { ++splashes; frame = i; b.waterSplashed = false; }
            b.process(nullptr);
        }
        std::fprintf(stderr, "drop:    %d splash(es) at frame %d, in water %d\n", splashes, frame, (int)b.inWater);
        check(splashes == 1 && frame > 0, "a boat dropped into the sea splashes once");
        check(b.inWater, "and is in the water");
    }

    // At rest it rides the swell: the wave (height 1.0, the static initializer's) lifts each corner on its own phase.
    {
        Boat b = makeBoat(vi, 0);
        drive(b, 300, 0, 0);
        double lo = 1e9, hi = -1e9;
        for (int i = 0; i < 120; ++i) { drive(b, 1, 0, 0); lo = std::min(lo, b.pos[2] / 4096.0); hi = std::max(hi, b.pos[2] / 4096.0); }
        std::fprintf(stderr, "swell:   z %.3f .. %.3f\n", lo, hi);
        check(hi - lo > 0.05 && hi - lo < 1.0, "a boat at rest bobs on the waves, less than the wave height");
        check(BoatDriveTestAccess::bobTimer(b) >= 0 && BoatDriveTestAccess::bobTimer(b) <= 10,
              "the bob's random pick counts down from 10 (Rand32Critical(4) each 11 frames)");
    }

    // The frame after a collision ends, the spin is damped: a tenth of it, plus its part about the right axis less 0.1.
    {
        Boat b = makeBoat(vi, 0);
        b.angVel[0] = 0; b.angVel[1] = 0; b.angVel[2] = 0x2000;   // spinning about up (in the port's sign)
        BoatDriveTestAccess::setCollidedPrev(b);
        Boat::Controls c; c.steer = 1;   // (steering keeps HandleFreeze off the spin)
        b.act(nullptr, c);
        std::fprintf(stderr, "damp:    angVel %d %d %d\n", b.angVel[0], b.angVel[1], b.angVel[2]);
        check(b.angVel[2] == (0x2000 * 0x199 >> 12), "the spin about up keeps a tenth");
        check(b.angVel[0] == -(-0x199 * 4096 >> 12), "about the right axis it takes the -0.1 (in the game's sign)");
    }

    if (failures == 0) std::fprintf(stderr, "boat propulsion: all checks passed\n");
    return failures;
}
