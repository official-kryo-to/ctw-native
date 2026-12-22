// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The right stick's aim holds from tick to tick. (Issue 12: it went off every other tick, so the upper body flipped
// between the stick and the way he faces.)
#define SDL_MAIN_HANDLED
#define private public
#include "game.h"
#undef private
#include "os/os.h"
#include <cmath>
#include <cstdio>

int main() {
    int failures = 0;
    auto check = [&](bool ok, const char* what) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; } };
    Game g;
    g.pcSettings.mouseAim = false;
    g.playerCar = -1;
    g.player.fwd[0] = 0; g.player.fwd[1] = 4096;
    HostPad pad;
    pad.connected = true;
    pad.rx = 1.f;
    Host_TestPad(&pad);
    g.updateCoreAim(0);
    check(g.aimOverride.on, "the stick aims");
    const int32_t x = g.aimOverride.target[0], y = g.aimOverride.target[1];
    for (int i = 0; i < 6; ++i) {
        g.updateCoreAim(0);
        check(g.aimOverride.on, "a held stick aims on every tick");
        check(g.aimOverride.target[0] == x && g.aimOverride.target[1] == y, "a held stick aims at one place");
    }
    for (int i = 0; i < 24; ++i) {   // spun round: on throughout, 8 units from him, never back to his facing
        pad.rx = std::cos(i * 0.5f); pad.ry = std::sin(i * 0.5f);
        Host_TestPad(&pad);
        g.updateCoreAim(0);
        check(g.aimOverride.on, "a spun stick aims on every tick");
        const float dx = (g.aimOverride.target[0] - g.player.pos[0]) / 4096.f, dy = (g.aimOverride.target[1] - g.player.pos[1]) / 4096.f;
        check(std::fabs(std::hypot(dx, dy) - 8.f) < 0.01f, "the aim point is 8 units off");
    }
    pad.rx = pad.ry = 0.f;
    Host_TestPad(&pad);
    g.updateCoreAim(0);
    check(!g.aimOverride.on, "a centred stick lets go");
    g.aimOverride.on = true;   // a mod's aim point is its own
    g.aimOverride.target[0] = 77;
    pad.rx = 1.f;
    Host_TestPad(&pad);
    g.updateCoreAim(0);
    check(g.aimOverride.on && g.aimOverride.target[0] == 77, "the stick leaves a mod's aim point alone");
    Host_TestPad(nullptr);
    return failures;
}
