// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// kena02::cGroundThug - cover/lookout melee enemy FSM. Ported from the Android 4.4.243 ARM64 libGame.so.
// All addresses below are file offsets into that binary, verified with tools/inspect_so.py --disasm and the
// .data.rel.ro relocations that name each cScriptProcessBase::SetState / Call member-function target.
//
// The state graph (observation, from the SetState/Call relocation targets and the members each routine
// reads/writes):
//
//   WaitForPlayer --[player enters trigger area, melee only]--> GetOutOfCover
//        (patrol loop, started by the mission via beginLookoutPatrol/beginCoverPatrol:)
//   GetToLookoutPoint --[within 3.0 of lookout]--> LookoutForPlayer --[30..60 ticks]--> GetToCoverPoint
//   GetToCoverPoint   --[within 3.0 of cover ]--> StayInCover      --[30..120 ticks]--> GetToLookoutPoint
//   GetOutOfCover --[within 3.0 of lookout]--> AttackPlayer ; [else] re-poll every 10 ticks
//   any --[WhenDamaged, melee only]--> AttackPlayer ;  any --[WhenDead]--> Dead
//
// Faithful re-expression (assumption): the original is callback-driven (TimerImpl::Wait,
// WhenEntersVicinityOf); here the same timers/distances/conditions are evaluated in a polled update() so the
// decision logic is testable and the caller actuates the emitted Action values. The constants, thresholds and
// transition targets are observations from the binary; the polling shape is the adaptation.

#include "groundthug.h"
#include <cmath>

namespace kena02 {

// |ped - target| < 3.0, computed as the original does: sum the Q12 component deltas squared as int64, take the
// integer sqrt (a Q12 distance), compare to 3<<12. cGroundThug::GetOutOfCover 0x00abac48-0x00abac8c.
bool GroundThug::arrivedAt(const Vec3& p, const Vec3& t) const {
    const int64_t dx = p.x - t.x, dy = p.y - t.y, dz = p.z - t.z;
    const int64_t sq = dx * dx + dy * dy + dz * dz;
    const uint32_t d = (uint32_t)std::sqrt((double)sq);
    return d < (uint32_t)kArriveDist;
}

// cGroundThug::ThugDied (0x00abaa6c): Stop(), delete the blip marker if present, Entity::Release the ped.
// cGroundThug::ThugDamaged (0x00abaaa4): set the +0x119 damaged flag; a melee (unarmed) thug that is hit
// Stop()s and SetState->AttackPlayer immediately; an armed thug only records the flag.
bool GroundThug::handleDeathOrDamage(const WorldInputs& in, std::vector<Action>& out) {
    if (in.died) {
        out.push_back({ActionKind::Cleanup, {}, false});
        state_ = State::Dead;
        return true;
    }
    if (in.damaged) {
        wasDamaged_ = true;
        if (!armed_ && state_ != State::AttackPlayer && state_ != State::Dead) {
            state_ = State::AttackPlayer;
            out.push_back({ActionKind::Attack, {}, /*ranged=*/false});
        }
        return true;
    }
    return false;
}

// cGroundThug::MakeGroundThug (0x00ac079c): store position (+0x158), heading (+0x11c), lookout point (arg3,
// +0x170), cover point (arg4, +0x164) and the armed flag (+0x11a); initial SetState is WaitForPlayer
// (relocation ddb+0x180). The ped setup (CreatePed, SetMale, weapon 5 / accuracy 3641 / damage mult 180 when
// armed, the three trigger Areas) is a ped-infra hook, reported, not actuated here.
void GroundThug::make(const Vec3& pos, int heading, const Vec3& lookoutPoint, const Vec3& coverPoint,
                      bool armed, RandomIntFn rng) {
    spawnPos_ = pos;
    heading_ = heading;
    lookout_ = lookoutPoint;
    cover_ = coverPoint;
    armed_ = armed;
    wasDamaged_ = false;
    state_ = State::WaitForPlayer;
    lookoutTimer_ = coverTimer_ = pollTimer_ = 0;
    rng_ = rng ? std::move(rng) : [](int lo, int hi) { return (lo + hi) / 2; };
}

// cGroundThug::SetStateGetToLookoutPoint (0x00ac1204): Ped::SetGoTo(lookout, 0); SetState->GetToLookoutPoint.
std::vector<Action> GroundThug::beginLookoutPatrol() {
    state_ = State::GetToLookoutPoint;
    return {{ActionKind::GoTo, lookout_, false}};
}

// cGroundThug::SetStateGetToCoverPoint (0x00ac13f4): Ped::SetGoTo(cover, 0); SetState->GetToCoverPoint.
std::vector<Action> GroundThug::beginCoverPatrol() {
    state_ = State::GetToCoverPoint;
    return {{ActionKind::GoTo, cover_, false}};
}

// cGroundThug::PlayerCloseToGroundPeds (0x00abaaec): Stop(); Ped::SetGoTo(lookout, 0); SetState->GetOutOfCover.
std::vector<Action> GroundThug::engagePlayer() {
    state_ = State::GetOutOfCover;
    pollTimer_ = 0;
    return {{ActionKind::GoTo, lookout_, false}};
}

std::vector<Action> GroundThug::update(const WorldInputs& in) {
    std::vector<Action> out;

    // WhenDead / WhenDamaged are evaluated every tick, as the engine callbacks could fire in any state.
    if (handleDeathOrDamage(in, out))
        return out;

    switch (state_) {
    case State::WaitForPlayer:
        // cGroundThug::WaitForPlayer (0x00ac09b4): Ped::SetIdle(0,0). The melee trigger area
        // (SetDefaultCallbacks 0x00aba9b4, armed==0 only) -> cGroundThug::PlayerCloseToGroundPeds (0x00abaaec):
        // Stop(); SetGoTo(lookout); SetState->GetOutOfCover.
        if (in.playerInTriggerArea && !armed_) {
            out = engagePlayer();
        } else {
            out.push_back({ActionKind::Idle, {}, false});
        }
        break;

    case State::GetToLookoutPoint:
        // cGroundThug::GetToLookoutPoint (0x00ac1258): WhenEntersVicinityOf(lookout, 0x3000) -> GotToLookoutPos
        // (0x00ac1310): Stop(); +0x120 = RandomInt(30,60); SetState->LookoutForPlayer.
        if (arrivedAt(in.pedPos, lookout_)) {
            lookoutTimer_ = rng_(kLookoutWaitMin, kLookoutWaitMax);
            state_ = State::LookoutForPlayer;
        }
        break;

    case State::LookoutForPlayer:
        // cGroundThug::LookoutForPlayer (0x00ac1354): TimerImpl::Wait(+0x120, ->SetStateGetToCoverPoint).
        lookoutTimer_ -= in.dtTicks;
        if (lookoutTimer_ <= 0) {
            auto a = beginCoverPatrol(); // SetGoTo(cover); -> GetToCoverPoint
            out.insert(out.end(), a.begin(), a.end());
        }
        break;

    case State::GetToCoverPoint:
        // cGroundThug::GetToCoverPoint (0x00ac1448): WhenEntersVicinityOf(cover, 0x3000) -> GotToCover
        // (0x00ac1500): Stop(); Ped::SetIdle(0,0); +0x124 = RandomInt(30,120); SetState->StayInCover.
        if (arrivedAt(in.pedPos, cover_)) {
            out.push_back({ActionKind::Idle, {}, false});
            coverTimer_ = rng_(kCoverWaitMin, kCoverWaitMax);
            state_ = State::StayInCover;
        }
        break;

    case State::StayInCover:
        // cGroundThug::StayInCover (0x00ac1554): TimerImpl::Wait(+0x124, ->SetStateGetToLookoutPoint).
        coverTimer_ -= in.dtTicks;
        if (coverTimer_ <= 0) {
            auto a = beginLookoutPatrol(); // SetGoTo(lookout); -> GetToLookoutPoint
            out.insert(out.end(), a.begin(), a.end());
        }
        break;

    case State::GetOutOfCover:
        // cGroundThug::GetOutOfCover (0x00abac1c): if |ped-lookout| < 3.0: Stop(); Entity::TurnTo(player);
        // Ped::SetIdle(0,0); SetState->AttackPlayer. Else TimerImpl::Wait(10, ->GetOutOfCover) and keep
        // closing (the ped already has the SetGoTo(lookout) from WaitForPlayer/PlayerCloseToGroundPeds).
        if (arrivedAt(in.pedPos, lookout_)) {
            out.push_back({ActionKind::TurnToPlayer, {}, false});
            out.push_back({ActionKind::Idle, {}, false});
            state_ = State::AttackPlayer;
            out.push_back({ActionKind::Attack, {}, /*ranged=*/armed_});
        } else {
            pollTimer_ -= in.dtTicks;
            if (pollTimer_ <= 0) {
                pollTimer_ = kGetOutPollTicks;
                out.push_back({ActionKind::GoTo, lookout_, false});
            }
        }
        break;

    case State::AttackPlayer:
        // cGroundThug::AttackPlayer (0x00abab44): Ped::SetKill(player, armed ? 0x10000000 : 0). The kill is a
        // one-shot command issued on entry (see GetOutOfCover / ThugDamaged); nothing further per tick.
        break;

    case State::Dead:
        break;
    }
    return out;
}

// cGroundThug::AttackRelease (0x00abd948): delete the blip marker if valid, then (if the ped is valid)
// Ped::SetKill(player, 0) to drop the attack and Entity::Release the ped.
std::vector<Action> GroundThug::release() {
    state_ = State::Dead;
    return {{ActionKind::Cleanup, {}, false}};
}

} // namespace kena02
