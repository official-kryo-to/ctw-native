// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// kena02::TrainingDummy -- the dojo training dummy's wobble spring and reactions (port/game/dummy.cpp).
// Constants re-derived from libGame.so (Android 4.4.243 ARM64):
//   reaction amplitudes  Punched +10.0 (0xA000, 0xabb6c4), Kicked +60.0 (0x3C000, 0xabb8f0),
//                        RoundHoused -30.0 (0xFFFE2000, 0xabb7d8), Shot +5.0 (0x5000, 0xabb5c4);
//   UpdateWobbler (0x00abb9a8): offset = (amplitude * fastsin((phase*0x3243)>>12)) >> 12; amplitude -= 2.0
//                        (0x2000) clamped >= 0; phase += 0x53c, wrapping to 0x26c when phase+0x2d0 > 0x59f.
// Synthetic state only; fastsin is injected (its table is an engine asset). No engine objects.
#include "dummy.h"
#include <cstdio>

using kena02::TrainingDummy;

static int failures;
static void check(bool ok, const char* why) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; } }

// Deterministic fastsin stubs. unitSin returns 1.0 (Q12) so offset == amplitude and the spring arithmetic is
// isolated. captureSin records its last angle argument so we can verify the (phase*0x3243)>>12 scaling.
static int32_t unitSin(int32_t) { return 0x1000; }
static int32_t g_lastAngle;
static int32_t captureSin(int32_t a) { g_lastAngle = a; return 0x1000; }

static constexpr int32_t ONE = 0x1000;  // 1.0 in Q20.12

int main() {
    // --- reactions apply the exact binary amplitudes (abs) and bump the counters ---
    {
        TrainingDummy d(unitSin);
        d.onPunch(ONE, 0);
        check(d.amplitude() == 0xA000, "punch amplitude = +10.0 (0xA000)");
        check(d.punchCount() == 1 && d.hitCount() == 1, "punch counted once");
        d.onKick(ONE, 0);
        check(d.amplitude() == 0x3C000, "kick amplitude = +60.0 (0x3C000)");
        d.onRoundhouse(ONE, 0);
        check(d.amplitude() == 0x1E000, "roundhouse amplitude = abs(-30.0) = 0x1E000");
        d.onShot(ONE, 0);
        check(d.amplitude() == 0x5000, "shot amplitude = +5.0 (0x5000)");
        check(d.kickCount() == 1 && d.roundhouseCount() == 1 && d.shotCount() == 1, "each reaction counted once");
        check(d.hitCount() == 4, "four hits total");
    }

    // --- StartWobble normalises the direction and resets the phase ---
    {
        TrainingDummy d(unitSin);
        d.onPunch(0x4000, 0);  // delta (4.0, 0) -> unit (1.0, 0)
        check(d.dirX() == 0x1000 && d.dirY() == 0, "direction normalised to the unit X axis");
        check(d.phase() == 0, "phase reset to 0 on a new wobble");
        check(d.wobbling(), "wobbling right after a hit");
    }

    // --- UpdateWobbler: offset = amplitude*sin>>12, then amplitude decays 2.0/tick clamped at 0 ---
    {
        TrainingDummy d(unitSin);
        d.onPunch(ONE, 0);  // amplitude 0xA000 = 40960 = 10.0; decays by 0x2000 (2.0) -> exactly 5 ticks to 0
        int32_t expected = 0xA000;
        for (int i = 0; i < 5; ++i) {
            int32_t off = d.updateWobbler();
            check(off == expected, "offset = amplitude * 1.0 this tick");          // unitSin => offset == amp
            check(d.rotX() == expected && d.rotY() == 0, "rotation = offset along unit X");
            expected -= TrainingDummy::kDecay;                                     // 0x2000
            check(d.amplitude() == expected, "amplitude decayed by 2.0");
        }
        check(d.amplitude() == 0, "amplitude reached 0 after 5 ticks (10.0 / 2.0)");
        int32_t off = d.updateWobbler();
        check(off == 0 && d.amplitude() == 0, "amplitude stays clamped at 0");
        check(!d.wobbling(), "not wobbling once amplitude and offset are 0");
    }

    // --- phase advance/wrap sequence: 0 -> 1340 -> 620 -> 1960 -> 620 -> 1960 ---
    {
        TrainingDummy d(unitSin);
        d.onKick(ONE, 0);  // large amplitude so it is still wobbling across the checks
        const int32_t want[] = {0x53c /*1340*/, 0x26c /*620*/, 0x7a8 /*1960*/, 0x26c /*620*/, 0x7a8 /*1960*/};
        for (int i = 0; i < 5; ++i) {
            d.updateWobbler();
            check(d.phase() == want[i], "phase follows the advance/wrap sequence");
        }
    }

    // --- the fastsin angle is (phase * 0x3243) >> 12 ---
    {
        TrainingDummy d(captureSin);
        d.onKick(ONE, 0);
        d.updateWobbler();  // phase was 0
        check(g_lastAngle == 0, "angle 0 at phase 0");
        d.updateWobbler();  // phase is now 1340
        const int32_t a = (int32_t)(((long long)0x53c * TrainingDummy::kSinScale) >> 12);  // 1340*12867>>12 = 4209
        check(g_lastAngle == a, "angle = (phase * 0x3243) >> 12 at phase 1340");
    }

    // --- offset follows the sign/scale of the direction on both axes ---
    {
        TrainingDummy d(unitSin);
        d.onKick(0, -0x4000);  // delta (0, -4.0) -> unit (0, -1.0)
        check(d.dirX() == 0 && d.dirY() == -0x1000, "direction normalised to the -Y axis");
        int32_t off = d.updateWobbler();
        check(d.rotX() == 0 && d.rotY() == -off, "rotation points along -Y with magnitude = offset");
    }

    if (failures == 0) std::printf("all training-dummy tests passed\n");
    return failures ? 1 : 0;
}
