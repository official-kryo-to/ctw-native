// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Bateaux D: the player drives a boat. cNewGetInVehicle walks him to the door's spawn point (1.5 beyond the hull side)
// and slides him into the seat; cPlayer::FillInDrivingYoke's yoke drives cBoat::Act; cExitCar puts him out by the
// first exit op of the seat's plan that is clear (in the water at once, whatever the speed); cFollowBoatCam follows.
// Synthetic record, no game data, no window: without collision the boat is on the open sea (-7.5).
#define SDL_MAIN_HANDLED
#include "game.h"
#include "vehicle.h"
#include "boat.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

// A made-up two-seat boat record: a 4 x 15 x 8 hull, the doors 1.75 either side, the seats 0.55 either side.
static VehicleInfo makeBoatInfo(int seats = 2, bool openTop = false) {
    VehicleInfo vi;
    std::memset(vi.raw, 0, sizeof vi.raw);
    auto s16 = [&](int off, int16_t v) { vi.raw[off] = (uint8_t)v; vi.raw[off + 1] = (uint8_t)(v >> 8); };
    auto s32 = [&](int off, int32_t v) { for (int i = 0; i < 4; ++i) vi.raw[off + i] = (uint8_t)(v >> (8 * i)); };
    s16(0x00, seats == 1 ? 3 : 2);                       // type 2 a boat (3 the jet ski)
    s16(0x28, 0x2000); s16(0x2A, 0x7800); s16(0x2C, 0x4000);   // half extents 2, 7.5, 4
    s32(0x50, 0x2000);                                   // mass 2.0
    s16(0x34, 0xC00); s16(0x36, 0x180);                  // BoatSpringStiffness / Damp
    s16(0x40, 0x60); s16(0x42, 0x400); s16(0x44, 0x60); s16(0x46, 0x1D0);   // BoatFront / BackLong / Lat
    s16(0x3E, 8);                                        // BoatDrag
    s32(0x58, 0x10);                                     // BoatPropellerForce
    s32(0x6C, 0x1000); s32(0x70, 0x1770000);             // 1 s to 6000 rpm
    s32(0x60, 0x78000); s32(0x64, 0x1E000); s32(0x68, 0x800);
    s16(0x38, 0x4000); s32(0x54, 0x4000); s32(0x5C, 0x4000); s16(0x48, 0x4000);
    s16(0x8E, openTop ? 4 : 0);                          // bit 2: open-topped
    s32(0x10C, seats);
    s32(0x98, -0x1C00); s32(0x9C, 0x1BE);                // door 0 (the driver's, left)
    s32(0xA0, 0x1C00); s32(0xA4, 0x1BE);                 // door 1
    s32(0xDC, -0x8CD); s32(0xE0, 0x1C8); s32(0xE4, 0x1260);   // seat 0
    s32(0xE8, 0x8CD); s32(0xEC, 0x1C8); s32(0xF0, 0x1260);    // seat 1
    return vi;
}

static const int32_t kSea = (int32_t)0xFFFF8800;   // -7.5

static Boat& addBoat(Game& g, const VehicleInfo& vi, int32_t x, int32_t y, int16_t heading = 0) {
    g.boats.emplace_back();
    const int32_t p[3] = {x, y, kSea - 0x1000};
    g.boats.back().init(vi, 0x25, p, heading);
    return g.boats.back();
}

static int64_t dist2(const int32_t a[3], const int32_t b[3]) {
    int64_t d = 0;
    for (int k = 0; k < 3; ++k) d += (int64_t)(a[k] - b[k]) * (a[k] - b[k]);
    return d;
}

static void doorWorld(const Boat& b, int seat, int32_t out[3]) {
    int32_t l[3]; b.doorSpawnPoint(seat, l); b.localToWorld(l, out);
}

int main() {
    const VehicleInfo vi = makeBoatInfo();

    // cVehicle::GetDoorSpawnPointLocalPosition's boat branch: inside 1.5 of the hull side, out to 1.5 beyond it
    {
        Game g;
        Boat& b = addBoat(g, vi, 0, 0);
        int32_t l[3];
        b.doorSpawnPoint(0, l);
        check(l[0] == -0x1800 - b.hx && l[2] == 0, "the driver's door spawn point is 1.5 beyond the left of the hull");
        b.doorSpawnPoint(1, l);
        check(l[0] == b.hx + 0x1800, "the passenger's door spawn point is 1.5 beyond the right of the hull");
    }

    // Getting in: the nearest boat within 10 units, the driver's door, walk there, slide in; the yoke then drives it
    {
        Game g;
        Boat& b0 = addBoat(g, vi, 0, 0);
        g.player.pos[0] = -0x7000; g.player.pos[1] = 0; g.player.pos[2] = kSea;
        g.enterOrExit();
        check(g.task.op == Game::CarTask::GotoDoor && g.task.boat && g.task.car == 0 && g.task.door == 0 && g.task.seat == 0,
              "the enter button goes for the boat's driver's door");
        int32_t door[3]; g.carDoorTarget(door);
        int32_t want[3]; doorWorld(b0, 0, want);
        check(dist2(door, want) == 0, "the player is walked to the door's spawn point");
        check(!g.tickTask(false, 0) && g.task.op == Game::CarTask::GotoDoor, "away from the door the on-foot update walks");
        std::copy(want, want + 3, g.player.pos);
        check(g.tickTask(false, 0) && g.task.op == Game::CarTask::SlideIn && g.player.attached, "at the door: the slide in");
        for (int i = 0; i < 4 && g.task.op != Game::CarTask::None; ++i) g.tickTask(false, 0);
        check(g.playerBoat == 0 && g.player.hidden && g.boats[0].seatUser[0] == -2 && g.task.op == Game::CarTask::None,
              "in the driver's seat");

        // cPlayer::FillInDrivingYoke: accelerate ahead, the boat moves along its bow and the camera follows behind
        g.scriptedInput = true; g.scriptedDrive = 1; g.scriptedSteer = 0;
        Boat& b = g.boats[0];
        const Boat::Controls c = g.boatControls();
        check(c.throttle == 0x1000 && c.steer == 0 && !c.handbrake, "the scripted stick is the yoke");
        const int32_t y0 = b.pos[1];
        for (int i = 0; i < 180; ++i) { b.yoke = g.boatControls(); g.stepBoat(b); g.boatCam.update(b, &g.collision); }
        check(b.pos[1] - y0 > 0x10000, "accelerating for 3 seconds drives the boat more than 16 units ahead");
        g.boatCam.position(want);
        const int64_t behind = (int64_t)(want[0] - b.pos[0]) * b.fwd[0] + (int64_t)(want[1] - b.pos[1]) * b.fwd[1];
        check(behind < 0, "the boat camera is behind the boat");
        g.scriptedSteer = 1;
        const int16_t h0 = b.heading();
        for (int i = 0; i < 60; ++i) { b.yoke = g.boatControls(); g.stepBoat(b); }
        check(b.heading() != h0, "steering turns the boat");

        // Getting out in the water: at once, whatever the speed; out by the driver's door into the water
        check(b.speed() > 21951, "still under way");
        g.enterOrExit();
        check(g.task.op == Game::CarTask::LeaveBoat && g.task.exitState == 1, "the exit button starts cExitCar");
        for (int i = 0; i < 5 && g.task.exitState != 8; ++i) g.tickTask(false, 0);
        check(g.task.exitState == 8 && g.task.exitOp == 1 && !g.player.hidden && g.player.attached,
              "in the water: states 1, 2, 3, 7 without braking, then the get-out animation by the driver's side");
        int32_t exitL[3]; b.doorSpawnPoint(0, exitL); exitL[1] -= 0x800;
        int32_t exitW[3]; b.localToWorld(exitL, exitW);
        check(g.task.end[0] == exitW[0] && g.task.end[1] == exitW[1], "the animation heads for the driver's exit point");
        check(b.seatUser[0] == -1 && b.yoke.throttle == 0 && b.yoke.steer == 0, "the seat is free, nobody drives the boat");
        for (int i = 0; i < 4 && g.task.op != Game::CarTask::None; ++i) g.tickTask(false, 0);
        check(g.task.op == Game::CarTask::None && g.playerBoat < 0 && !g.player.hidden && !g.player.attached,
              "off the boat: the player is on foot again");
    }

    // cExitCar::GetExitOffset: the seat's plan {1, 2, 3, 4, 1001, 1002}, the first op whose exit is clear
    {
        Game g;
        Boat& b = addBoat(g, vi, 0, 0);
        check(g.boatExitOp(b) == 1, "open water: out by the driver's side");
        int32_t l[3], w[3];
        b.doorSpawnPoint(0, l); b.localToWorld(l, w);
        addBoat(g, vi, w[0] - 0x2000, w[1]);
        check(g.boatExitOp(g.boats[0]) == 2, "a boat alongside the driver's side: out by the passenger's side");
        g.boats[0].doorSpawnPoint(1, l); g.boats[0].localToWorld(l, w);
        addBoat(g, vi, w[0] + 0x2000, w[1]);
        check(g.boatExitOp(g.boats[0]) == 1001, "both sides blocked (no seats 3 and 4): over the bow");
        const VehicleInfo ski = makeBoatInfo(1, true);
        Game s;
        Boat& j = addBoat(s, ski, 0, 0);
        check(s.boatExitOp(j) == 1, "a single seat's plan {1, 10, 1001, 1002} starts with the driver's side");
        j.doorSpawnPoint(0, l); j.localToWorld(l, w);
        addBoat(s, vi, w[0] - 0x2000, w[1]);
        check(s.boatExitOp(s.boats[0]) == 10, "a single seat blocked on the left: op 10, the mirrored side");
    }

    // Getting in: both seats' spheres blocked, plan {100}: warped in
    {
        Game g;
        addBoat(g, vi, 0, 0);
        addBoat(g, vi, 0, 0x1000);   // a boat lying on top of the seats
        g.player.pos[0] = -0x5000; g.player.pos[1] = 0; g.player.pos[2] = kSea;
        g.startEnter();
        check(g.playerBoat == 0 || g.playerBoat == 1, "no door clear: the player is warped into the seat");
        check(g.player.hidden && g.task.op == Game::CarTask::None, "warped in: no walk, no animation");
    }

    // cNewGetInVehicle::Process: more than 20 units from the boat the entry fails; the stick turned away cancels it
    {
        Game g;
        addBoat(g, vi, 0, 0);
        g.player.pos[0] = -0x5000; g.player.pos[1] = 0; g.player.pos[2] = kSea;
        g.startEnter();
        g.player.pos[0] = -0x15000;
        check(!g.tickTask(false, 0) && g.task.op == Game::CarTask::None, "21 units away the entry is dropped");
        g.player.pos[0] = -0x5000;
        g.startEnter();
        g.player.fwd[0] = 0x1000; g.player.fwd[1] = 0;
        check(!g.tickTask(true, (int16_t)0xC000) && g.task.op == Game::CarTask::None, "the stick away cancels the walk");
    }

    // cFollowBoatCam: behind the boat (28 up, 6 behind), settling 1.5 + 0.75 behind; astern it swings to the bow
    {
        Game g;
        Boat& b = addBoat(g, vi, 0, 0);
        FollowBoatCam cam;
        cam.setBehind(b);
        int32_t p[3]; cam.position(p);
        check(p[0] == b.pos[0] - b.fwd[0] * 6 && p[2] == b.pos[2] + 0x1C000 - b.fwd[2] * 6 && cam.pitch() == 0xCF90,
              "SetCameraBehindTarget: 6 behind, 28 up, pitch 0xCF90");
        for (int i = 0; i < 400; ++i) cam.update(b, nullptr);
        cam.position(p);
        // at rest 7.5 below the sea line's top: the term is its 3.0 floor, height 25 + 3, 6 - 3/8 back
        const int32_t want[3] = {b.pos[0] - (int32_t)(((int64_t)0x5A00 * b.fwd[0]) >> 12),
                                 b.pos[1] - (int32_t)(((int64_t)0x5A00 * b.fwd[1]) >> 12), b.pos[2] + 0x1C000};
        check(std::abs(p[0] - want[0]) < 0x100 && std::abs(p[1] - want[1]) < 0x100 && std::abs(p[2] - want[2]) < 0x400,
              "at rest it settles 5.6 behind and 28 above the boat");
        check(cam.state() == 0, "going ahead (or not at all) it does not swing");
        b.vel[0] = -(int32_t)(((int64_t)0x9000 * b.fwd[0]) >> 12); b.vel[1] = -(int32_t)(((int64_t)0x9000 * b.fwd[1]) >> 12);
        b.vel[2] = 0;
        cam.update(b, nullptr);
        check(cam.state() == 1, "faster than 8 units a second astern it starts swinging round");
        for (int i = 0; i < 200; ++i) cam.update(b, nullptr);
        cam.position(p);
        const int64_t ahead = (int64_t)(p[0] - b.pos[0]) * b.fwd[0] + (int64_t)(p[1] - b.pos[1]) * b.fwd[1];
        check(ahead > 0, "going astern the camera ends up off the bow, looking back along the way it goes");
    }

    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("boat player: ok");
    return 0;
}
