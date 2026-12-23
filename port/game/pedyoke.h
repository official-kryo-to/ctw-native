// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// What a ped's tasks ask of its body in a frame (sVirtYoke): shared by the script orders (peds.cpp) and cKill (killtask.cpp).
#pragma once
#include <cmath>
#include <cstdint>

inline int16_t padAngle(int64_t x, int64_t y) { return (int16_t)(atan2f((float)x, (float)y) * 10430.f); }
inline int fastsinq(int a) { return (int)(sinf((float)a * 9.587378e-05f) * 4096.f); }   // fastsin

// sVirtYoke::ConstrainWalkSpeed(min, max) on the yoke's rate limits: +0xAE is the least rate, +0xAD the most (the port's
// Player::Input.maxLevel; its level_ is the ePedMoveRate itself: 0 standing, 1 walk, 2 run, 3 sprint, as wander's walk
// at 1 and a jogger's run at 2 have it). A least rate of 3 asks for the sprint (+0x6B).
// Not ported: +0xAE as a floor (the on-foot controller has no least rate: it matters only to a ped told to move).
struct YokeRates { int max, min; bool sprint; };
inline void constrainWalkSpeed(YokeRates& y, int least, int most) {
    if ((least | most) == 0) { y.max = y.min = 0; return; }
    const int oldMin = y.min, oldMax = y.max;
    int now = oldMin;
    if (oldMin < least && oldMax >= least) {
        y.min = now = least;
        if (least == 3) y.sprint = true;
    }
    if (oldMax > most && now <= most) y.max = most;
}

struct PedYoke {
    YokeRates rates{3, 0, false};
    bool turn = false;           // +0xAF: +0x20 is the way to go or to face
    int16_t heading = 0;         // +0x20
    bool aimed = false;          // +0x58: the task's target is the one to aim at
    bool crouch = false;         // +0x78: the ped crouches
    uint32_t cover = 0;          // +0: the vehicle the ped is behind (its uid), which its shots pass
};
