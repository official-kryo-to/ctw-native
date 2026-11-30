// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// kena02::cDummy -- the dojo TRAINING DUMMY. Ported here: the Q20.12 wobble spring and the four reaction entry
// points, with the real reaction amplitudes read from libGame.so (Android 4.4.243, ARM64). cDummy is a
// mission-local prop with no in-game caller yet, so this component is standalone and exercised by
// tests/dummy_test.cpp. Addresses are libGame.so file offsets.
//
// ============================================================================================================
// WHAT IS PORTED (self-contained logic, verified against the binary)
//   cDummy::StartWobble   @0x00abbad0 : amplitude = abs(mag); direction = Normalise2(dummyPos - playerPos);
//                                       phase reset to 0. (Position reads + quadrant orientation are hooks.)
//   cDummy::UpdateWobbler @0x00abb9a8 : offset = (amplitude * fastsin((phase*0x3243)>>12)) >> 12;
//                                       amplitude -= 0x2000 (2.0), clamped >= 0; phase advances by 0x53c with a
//                                       wrap to 0x26c when (phase+0x2d0) > 0x59f; rotation = (offset*dir) per axis.
//   cDummy::Punched/Kicked/RoundHoused/Shot @0x00abb668/0x00abb894/0x00abb77c/0x00abb594 : the reaction
//                                       amplitudes +10.0 / +60.0 / -30.0 / +5.0 and the shrapnel counts 1/3/2/2.
//
// HOOKS the mission/engine must provide (DESCRIBED, not implemented here -- cDummy is not reachable in-game yet):
//   1. HIT ATTRIBUTION -> onX(). The binary does not poll; the engine's damage system drives the reactions:
//      - Punched/Kicked/RoundHoused each test  Entity::GetLastDamageBy()==<player entity> (0xabb690/0xabb6a4) AND
//        Entity::GetDamagedInLastFrame() (0xabb6b8) on the dummy's prop entity (this+0x1f8). The port's melee
//        classifier (port/game/meleeactions.h) already turns a fists swing into punch/kick/roundhouse; a
//        kena02.cpp would map that + "the struck ped is the dummy" to onPunch/onKick/onRoundhouse.
//      - Shot tests  Entity::GetLastDamageType()==1  (bullet; 0xabb5b8/0xabb5bc). In the port a bullet hit is
//        sDamageInfo type 1 (g.peds.bulletHit(..., 1), per meleeactions.h); the mission maps that to onShot.
//      The oriented XY delta (dummyPos - playerPos) passed to onX() comes from the two entities' positions
//      (Entity::GetPosition, 0xabbb08/0xabbb18) and GetWhichQuadrantPointIsIn (0xabbba8), which sign-flips the
//      normalised direction per quadrant -- an engine routine not ported here.
//   2. TICK. UpdateWobbler reschedules itself every frame via cScriptProcessBase::Call + TimerImpl::Wait(1,...)
//      (0xabba5c/0xabba70); each reaction waits 2 (0xabb708). The port's mission/script loop must call
//      updateWobbler() once per frame while wobbling() and feed the result into the prop entity's rotation.
//   3. fastsin. The engine sine lookup (PLT 0xd32310) -- injected, see dummy.h.
//   4. SHRAPNEL  (cDummy::MakeShrapnel @0x00abbc70): DynamicProp::SetHealth(this+0x1f8, 0x7f) then
//      FXImpl::CreateShrapnel(pos this+0x228, vel, fxType 0x21, count n) with RandomFloat velocities in Q12
//      ranges x:[1.5,2.5] (0x1800..0x2800 @+0x230), y/z:[-0.8,0.8] (-0xccc..0xccc @+0x24c/+0x250),
//      extra:[0.1,0.3] (0x199..0x4cc @+0x254). Pure engine FX/prop calls -- BLOCKED (no portable logic).
//   5. BLIP  (cDummy::GiveBlip @0x00ac5710): HUDImpl::AddBlip(entity, repr 4, range 1) + Marker::SetZOffs(2.5,
//      0x2800). Pure HUD -- BLOCKED.
// ============================================================================================================

#include "dummy.h"

#include "fixedmath.h"  // Normalise2 (the original's 2D Q12 Normalise, bit-for-bit)

#include <cstdlib>

namespace kena02 {

void TrainingDummy::startWobble(int32_t magQ12, int32_t dirX, int32_t dirY) {
    // 0xabbb70: the magnitude's sign is discarded (cneg -> abs).
    amplitude_ = std::abs(magQ12);
    // 0xabbb50: Normalise(dir) on the XY delta. Caller supplies (dummyPos - playerPos), already quadrant-oriented.
    int32_t v[2] = {dirX, dirY};
    Normalise2(v);
    dirX_ = v[0];
    dirY_ = v[1];
    // 0xabbb54: phase accumulator (+0x25c) reset to 0.
    phase_ = 0;
    offset_ = 0;
    rotX_ = 0;
    rotY_ = 0;
}

int32_t TrainingDummy::updateWobbler() {
    // 0xabb9cc..0xabb9d8: angle = (phase * 0x3243) >> 12; s = fastsin(angle).
    const int32_t angle = (int32_t)(((int64_t)phase_ * kSinScale) >> 12);
    const int32_t s = fastSin_ ? fastSin_(angle) : 0;

    // 0xabb9ec/0xabba10: offset = (amplitude * s) >> 12  (field +0x258; the rotation uses the signed value).
    offset_ = (int32_t)(((int64_t)amplitude_ * s) >> 12);

    // 0xabba24..0xabba44: rotation XY = (offset * dir) >> 12 (Z base is an entity field -- renderer's concern).
    rotX_ = (int32_t)(((int64_t)offset_ * dirX_) >> 12);
    rotY_ = (int32_t)(((int64_t)offset_ * dirY_) >> 12);

    // 0xabba08..0xabba1c: amplitude decays by 2.0 per tick, clamped at 0 (the damping).
    amplitude_ = amplitude_ > 0 ? amplitude_ - kDecay : 0;

    // 0xabb9f0..0xabba04 / 0xabba34: phase += 0x53c, but wrap to 0x26c once (phase + 0x2d0) > 0x59f. This makes
    // the phase oscillate (0 -> 1340 -> 620 -> 1960 -> 620 -> 1960 ...), driving the alternating sine sign.
    phase_ = (phase_ + kPhaseWrapAdd > kPhaseWrapLimit) ? kPhaseWrapTo : (phase_ + kPhaseStep);

    return offset_;
}

// --- Reactions. amplitude from the binary; counters are a component addition (see dummy.h). ---

void TrainingDummy::onPunch(int32_t dirX, int32_t dirY) {
    ++hitCount_;
    ++punchCount_;
    startWobble(kPunchMag, dirX, dirY);  // 0xabb6c4: StartWobble(0xA000 = +10.0); MakeShrapnel(1) is a hook.
}

void TrainingDummy::onKick(int32_t dirX, int32_t dirY) {
    ++hitCount_;
    ++kickCount_;
    startWobble(kKickMag, dirX, dirY);  // 0xabb8f0: StartWobble(0x3C000 = +60.0); MakeShrapnel(3) is a hook.
}

void TrainingDummy::onRoundhouse(int32_t dirX, int32_t dirY) {
    ++hitCount_;
    ++roundhouseCount_;
    startWobble(kRoundhouseMag, dirX, dirY);  // 0xabb7d8: StartWobble(0xFFFE2000 = -30.0); MakeShrapnel(2) hook.
}

void TrainingDummy::onShot(int32_t dirX, int32_t dirY) {
    ++hitCount_;
    ++shotCount_;
    startWobble(kShotMag, dirX, dirY);  // 0xabb5c4: StartWobble(0x5000 = +5.0); MakeShrapnel(2) is a hook.
}

}  // namespace kena02
