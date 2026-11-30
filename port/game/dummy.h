// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// TRAINING DUMMY (kena02::cDummy) -- the dojo training dummy from the kena02 mission: a prop that wobbles when the
// player strikes or shoots it and spits out shrapnel. This component ports the SELF-CONTAINED part of cDummy: the
// Q20.12 wobble spring (StartWobble / UpdateWobbler) and the four reaction entry points (Punched / Kicked /
// RoundHoused / Shot), each applying the real reaction amplitude read from libGame.so. cDummy has no in-game caller
// yet (a future kena02.cpp mission would spawn it), so this is exercised by tests/dummy_test.cpp and reports the
// engine/mission HOOKS it still needs (see the block comment in dummy.cpp). Addresses are libGame.so (Android
// 4.4.243 ARM64) file offsets; everything below is an OBSERVATION from the disassembly unless marked ASSUMPTION.
//
// Fixed point: raw int32_t in cFixed<20,12> (Q20.12), 0x1000 == 1.0, matching port/game/fixedmath.h and the rest
// of port/game.
#pragma once
#include <cstdint>

namespace kena02 {

// The engine's fastsin primitive (libGame.so `fastsin`, reached through PLT 0xd32310 from UpdateWobbler at
// 0x00abb9d8). It is a lookup-table routine; its table is an extracted asset we must not ship, so the real table
// is supplied by the engine at runtime and this component takes it as an injectable dependency. Contract observed
// at the call site: input is the Q12-scaled phase `(phase * 0x3243) >> 12` (0x3243 == 12867 ~= pi in Q12), output
// is a Q12 sine (nominally -0x1000..0x1000). Tests inject deterministic stubs.
using FastSinFn = int32_t (*)(int32_t);

class TrainingDummy {
public:
    explicit TrainingDummy(FastSinFn fastSin = nullptr) : fastSin_(fastSin) {}

    void setFastSin(FastSinFn fastSin) { fastSin_ = fastSin; }

    // cDummy::StartWobble(cFixed) @ 0x00abbad0. Begins a wobble of magnitude |magQ12|, oriented along the XY
    // delta (dirX, dirY) = (dummyPos - playerPos). The delta is normalised bit-for-bit via Normalise2
    // (port/game/fixedmath.h; the original calls Normalise at 0xabbb50) and the phase accumulator is reset to 0.
    // The original reads both positions from entities and then flips the direction's signs by
    // GetWhichQuadrantPointIsIn (0xabbba8); that quadrant orientation is an engine hook (see dummy.cpp) and is
    // left to the caller -- pass the already-oriented delta. amplitude = abs(magQ12) (the original's cneg at
    // 0xabbb70 discards the sign; RoundHoused's negative magnitude therefore only affects nothing here).
    void startWobble(int32_t magQ12, int32_t dirX, int32_t dirY);

    // The four reactions. Each attributes a hit (the guard -- who/what hit the dummy -- is an engine hook, see
    // dummy.cpp), bumps the counters, and starts a wobble with the magnitude the binary passes to StartWobble.
    // The original also calls MakeShrapnel(n) and a reaction script callback (both hooks).
    void onPunch(int32_t dirX, int32_t dirY);       // cDummy::Punched    @0x00abb668  StartWobble(+10.0), shrapnel 1
    void onKick(int32_t dirX, int32_t dirY);        // cDummy::Kicked     @0x00abb894  StartWobble(+60.0), shrapnel 3
    void onRoundhouse(int32_t dirX, int32_t dirY);  // cDummy::RoundHoused@0x00abb77c  StartWobble(-30.0), shrapnel 2
    void onShot(int32_t dirX, int32_t dirY);        // cDummy::Shot       @0x00abb594  StartWobble(+5.0),  shrapnel 2

    // cDummy::UpdateWobbler @ 0x00abb9a8. One wobble tick (the original reschedules itself every frame via
    // TimerImpl::Wait, an engine hook): computes the scalar offset = (amplitude * fastsin(phase)) >> 12, decays
    // the amplitude by 2.0, and advances the phase with wrap. Returns the scalar offset (field +0x258). Requires a
    // fastsin to have been injected.
    int32_t updateWobbler();

    // Queries for a renderer. The original feeds these into Entity::SetRotation at 0xabba48 as
    // (offset*dir.x >> 12, offset*dir.y >> 12, baseZ << 12).
    int32_t amplitude() const { return amplitude_; }   // +0xe8
    int32_t phase() const { return phase_; }           // +0x25c
    int32_t wobbleOffset() const { return offset_; }   // +0x258  (scalar, what a renderer scales by)
    int32_t rotX() const { return rotX_; }             // offset * dir.x >> 12
    int32_t rotY() const { return rotY_; }             // offset * dir.y >> 12
    int32_t dirX() const { return dirX_; }
    int32_t dirY() const { return dirY_; }
    bool wobbling() const { return amplitude_ > 0 || offset_ != 0; }

    // Hit counters. ASSUMPTION/addition: the binary cDummy keeps no such counter; these are a component
    // convenience so a mission/UI can query how the dummy has been struck. They do not change the ported physics.
    int hitCount() const { return hitCount_; }
    int punchCount() const { return punchCount_; }
    int kickCount() const { return kickCount_; }
    int roundhouseCount() const { return roundhouseCount_; }
    int shotCount() const { return shotCount_; }

    // Reaction magnitudes, Q20.12 (the exact StartWobble arguments in the binary). Public for the test.
    static constexpr int32_t kPunchMag = 0x0000A000;       // +10.0   (Punched, 0xabb6c4)
    static constexpr int32_t kKickMag = 0x0003C000;        // +60.0   (Kicked, 0xabb8f0/0xabb8f4)
    static constexpr int32_t kRoundhouseMag = -0x0001E000;  // -30.0   (RoundHoused, 0xabb7d8..0xabb7e4: 0xFFFE2000)
    static constexpr int32_t kShotMag = 0x00005000;        // +5.0    (Shot, 0xabb5c4)

    // Wobble spring constants (UpdateWobbler).
    static constexpr int32_t kSinScale = 0x3243;   // phase -> fastsin angle: (phase * 0x3243) >> 12  (~pi, 0xabb9bc)
    static constexpr int32_t kDecay = 0x2000;      // amplitude -= 2.0 per tick, clamped >= 0        (0xabba0c)
    static constexpr int32_t kPhaseStep = 0x53c;   // phase += 1340 ...                               (0xabb9f4)
    static constexpr int32_t kPhaseWrapTo = 0x26c; // ... unless (phase + 0x2d0) > 0x59f, then = 620  (0xabba04)
    static constexpr int32_t kPhaseWrapAdd = 0x2d0;   // 720                                          (0xabb9f0)
    static constexpr int32_t kPhaseWrapLimit = 0x59f; // 1439                                         (0xabb9f8)

private:
    FastSinFn fastSin_ = nullptr;
    int32_t amplitude_ = 0;  // +0xe8
    int32_t dirX_ = 0;       // +0xec (normalised)
    int32_t dirY_ = 0;       // +0xf0 (normalised)
    int32_t phase_ = 0;      // +0x25c
    int32_t offset_ = 0;     // +0x258
    int32_t rotX_ = 0;
    int32_t rotY_ = 0;
    int hitCount_ = 0;
    int punchCount_ = 0;
    int kickCount_ = 0;
    int roundhouseCount_ = 0;
    int shotCount_ = 0;
};

}  // namespace kena02
