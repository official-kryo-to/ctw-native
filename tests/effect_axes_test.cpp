// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The axes the effect sprites are drawn with, on synthetic data (no game data): the quad each one's
// immsprite3d::RenderWorldScaleCamAligned call spans.
#define SDL_MAIN_HANDLED
#include "particles.h"
#include "vehicle.h"
#include <cmath>
#include <cstdio>

static int failures;
static void check(bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); ++failures; }
}
static bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

static void contrail() {
    // cContrail::ManagedRender: the identity matrix's rows (world x and y), width 1.0, height 6.0
    const int32_t at[3] = {100 * 4096, 200 * 4096, 13 * 4096 + 0x800}, south[3] = {0, -0x1000, 0};
    Contrail c(at, south);
    float p[3], ax[3], ay[3], size[2], q[4][3];
    c.spriteFrame(p, ax, ay, size);
    SheetSpriteCorners(p, ax, ay, size[0], size[1], q);
    bool flat = true;
    for (int i = 0; i < 4; ++i) flat = flat && near(q[i][2], 13.5f);
    check(flat, "the contrail's glow lies flat at the engine's height");
    check(near(q[0][0], 101) && near(q[0][1], 194), "its (left, top) at pos + 1 x world x - 6 x world y");
    check(near(q[1][0], 101) && near(q[1][1], 206), "its (left, bottom) at pos + 1 x world x + 6 x world y");
    check(near(q[2][0], 99) && near(q[2][1], 194), "its (right, top) at pos - 1 x world x - 6 x world y");
    check(near(q[3][0], 99) && near(q[3][1], 206), "its (right, bottom) at pos - 1 x world x + 6 x world y");
}

static void headlightPools() {
    // HELPERGetRayCollision's rows from the hit's normal: flat ground gives row 0 world x and row 1 -y
    int32_t r0[3], r1[3];
    const int16_t flat[3] = {0, 0, 0x1000};
    HeadlightPoolMatrix(flat, r0, r1);
    check(r0[0] == 0x1000 && r0[1] == 0 && r0[2] == 0 && r1[0] == 0 && r1[1] == -0x1000 && r1[2] == 0,
          "on flat ground the pool lies along world x and -y");
    // a slope of 30 degrees along x (n = (0x800, 0, 0xDDB)): nx^2 + ny^2 past 0x199000, so row 0 = (ny, -nx, 0)
    const int16_t slope[3] = {0x800, 0, 0xDDB};
    HeadlightPoolMatrix(slope, r0, r1);
    check(r0[0] == 0 && r0[1] == -0x800 && r0[2] == 0, "on a slope row 0 is n x (0, 0, 1)");
    check(r1[0] == (int32_t)((-0x800LL * 0xDDB) >> 12) && r1[1] == 0 && r1[2] == 0x400,
          "and row 1 is row 0 x n, with the listing's products and shifts");
    // a normal shorter than 0x199001 squared is taken as straight up
    const int16_t tiny[3] = {0x100, 0, 0x100};
    HeadlightPoolMatrix(tiny, r0, r1);
    check(r0[0] == 0x1000 && r0[1] == 0 && r1[1] == -0x1000, "a degenerate normal is taken as flat");
    float lift[3], ax[3], ay[3];
    const float up[3] = {0, 0, 1};
    HeadlightPoolAxes(up, lift, ax, ay);
    check(near(lift[0], 0) && near(lift[1], 0) && near(lift[2], 0.25f) && near(ax[0], 1) && near(ay[1], -1),
          "the pool is lifted a quarter unit along the normal, its axes the rows normalised");
}

int main() {
    contrail();
    headlightPools();
    if (failures) std::fprintf(stderr, "effect axes test: %d failures\n", failures);
    else std::printf("effect axes: all checks passed\n");
    return failures ? 1 : 0;
}
