// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// kena02::cForceCam (forcecam.h), checked against libGame.so. Synthetic positions are driven through the
// enter / inside / leave transitions; every asserted number is re-derived from the binary:
//   offset capture (X, 0, Z)      cForceCam::PlayerEnteredArea   0x00abcdac  (+0x138 zeroed)
//   eye/target + look offset       cForceCam::ForceCamera         0x00abcefc  (0x47f918 -> (20070,0,0))
//   FOV easing [20,30], init 30    ForceCamera branches           0x00abcf5c / 0x00abcf78 ; +0x130 = 0x1e
//   leave edge                     cForceCam::PlayerLeftArea      0x00abcea0
//   rectangular trigger area       Area::SetToRectangularArea     0x00ac4aec
//   circular zoom area             Area::SetToCircularArea        0x00ac4b18
#include "forcecam.h"
#include <cstdio>

static int failures;
static void check(bool ok, const char* why) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; } }

int main() {
    // A synthetic box centred at the origin, half size 10x8 units (20.12). Zoom circle of radius 4 units at the
    // box centre, zoom enabled (as kena02 sets +0x108 = 1).
    const int32_t U = 4096;                       // 1.0 unit in 20.12
    const int32_t centre[3] = {0, 0, 0};
    const int32_t half[2]   = {10 * U, 8 * U};
    ForceCamVolume vol;
    vol.setArea(centre, half);
    vol.setZoomArea(centre, 4 * U);
    vol.setZoomEnabled(true);

    // Enum ids are used as raw integers by callers switching on the edge.
    check((int)ForceCamVolume::None == 0 && (int)ForceCamVolume::Entered == 1 && (int)ForceCamVolume::Left == 2,
          "Edge ids 0/1/2");
    check(ForceCamVolume::kFovWide == 30 && ForceCamVolume::kFovZoom == 20 && ForceCamVolume::kLookOffsetX == 20070,
          "kena02 constants: fov [20,30], look offset 20070 (0x47f918)");

    // --- outside: no edge, no params, camera not forced ---
    {
        const int32_t player[3] = {20 * U, 0, 0};   // well outside the box in X
        const int32_t cam[3]    = {20 * U, 0, 7 * U};
        auto r = vol.update(player, cam);
        check(r.edge == ForceCamVolume::None && !r.inside && !r.hasParams, "outside: idle, no params");
        check(!vol.active() && !vol.captured() && vol.fov() == 30, "outside: inactive, fov stays 30");
    }

    // --- enter: capture the offset once (X and vertical Z kept, Y zeroed) and emit the Entered edge ---
    int32_t capturedOffset[3];
    {
        const int32_t player[3] = {1 * U, 2 * U, 3 * U};
        const int32_t cam[3]    = {4 * U, 9 * U, 11 * U};   // camY (9) must be discarded
        auto r = vol.update(player, cam);
        check(r.edge == ForceCamVolume::Entered && r.inside && r.hasParams, "enter: Entered edge + params");
        check(vol.captured() && vol.active(), "enter: captured + active");
        vol.offset(capturedOffset);
        check(capturedOffset[0] == 3 * U && capturedOffset[1] == 0 && capturedOffset[2] == 8 * U,
              "offset = (camX-pX, 0, camZ-pZ) = (3,0,8); Y zeroed");
        // eye = player + offset; target = player + (20070,0,0); same frame the player is inside the zoom circle,
        // so the fov eases one step from 30 towards 20 -> 29.
        check(r.params.eye[0] == 4 * U && r.params.eye[1] == 2 * U && r.params.eye[2] == 11 * U,
              "eye = player + offset");
        check(r.params.target[0] == 1 * U + 20070 && r.params.target[1] == 2 * U && r.params.target[2] == 3 * U,
              "target = player + look offset (20070,0,0)");
        check(r.params.fov == 29, "inside zoom circle: fov eases 30 -> 29");
    }

    // --- inside the zoom circle: fov keeps easing down and settles at 20 ---
    {
        const int32_t player[3] = {0, 0, 0};   // box/zoom centre
        for (int i = 0; i < 40; ++i) vol.update(player, player);   // cameraPos unread while already inside
        check(vol.fov() == 20, "zoom circle: fov settles at 20 (floor)");
        auto r = vol.update(player, player);
        check(r.edge == ForceCamVolume::None && r.inside && r.params.fov == 20, "zoom: stays forced at fov 20");
    }

    // --- inside but outside the zoom circle: fov eases back up and settles at 30 ---
    {
        const int32_t player[3] = {9 * U, 0, 0};   // inside the box (|9|<=10) but outside the 4u circle
        check(vol.active(), "still inside the box");
        for (int i = 0; i < 40; ++i) vol.update(player, player);
        check(vol.fov() == 30, "outside zoom circle: fov settles at 30 (ceiling)");
        // The captured offset must not change on this re-tested frame (capture is one-shot, +0x12c).
        int32_t off[3];
        vol.offset(off);
        check(off[0] == 3 * U && off[1] == 0 && off[2] == 8 * U, "offset unchanged (capture is one-shot)");
    }

    // --- leave: emit the Left edge, stop forcing ---
    {
        const int32_t player[3] = {30 * U, 0, 0};   // back outside the box
        auto r = vol.update(player, player);
        check(r.edge == ForceCamVolume::Left && !r.inside && !r.hasParams, "leave: Left edge, no params");
        check(!vol.active(), "leave: inactive");
    }

    // --- re-enter: the offset captured on the FIRST enter is reused (+0x12c is never cleared) ---
    {
        const int32_t player[3] = {0, 0, 0};
        const int32_t cam[3]    = {99 * U, 99 * U, 99 * U};   // would give a different offset if re-captured
        auto r = vol.update(player, cam);
        check(r.edge == ForceCamVolume::Entered, "re-enter: Entered edge");
        int32_t off[3];
        vol.offset(off);
        check(off[0] == 3 * U && off[1] == 0 && off[2] == 8 * U, "re-enter keeps the first-captured offset");
        check(r.params.eye[0] == 3 * U, "re-enter: eye uses the original offset, not the new camera");
    }

    if (failures) { std::fprintf(stderr, "%d check(s) failed\n", failures); return 1; }
    std::printf("forcecam: all checks passed\n");
    return 0;
}
