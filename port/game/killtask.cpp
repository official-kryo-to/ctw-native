// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cKill, the task of a ped that is to kill another (Ped::SetKill, a gang ped's Attack reaction), and what cPed::Act makes
// of the yoke it leaves.
#include "peds.h"
#include "fixedmath.h"
#include "game.h"
#include "pedyoke.h"
#include "random.h"
#include "sound.h"
#include "weapons.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr int32_t kPedWidth = 0x1000;                // PED_WIDTH
constexpr int32_t kUnhealthyCarClearance = 0xA000;   // UNHEALTHY_CAR_CLEARANCE

int64_t squareLength(const int32_t v[3]) { return (int64_t)v[0] * v[0] + (int64_t)v[1] * v[1] + (int64_t)v[2] * v[2]; }
void between(const int32_t from[3], const int32_t to[3], int32_t out[3]) {
    for (int k = 0; k < 3; ++k) out[k] = (int32_t)((uint32_t)to[k] - (uint32_t)from[k]);
}
// cStandStillAndFire's and cPed::HandleAimAtExplicitTarget's Rand16Critical(0xFFFF) heading on the very spot of the target
int16_t anyHeading() { return (int16_t)Rand16Critical(0xFFFF); }
}  // namespace

// cGotoTargetOnFootStraightLine's process for a task's own goto (`t` its fields; `target` where its cTarget is now, a
// thing of `entity` when it is one). Its detour (+0x42) comes first: a goto told to begin with one (+0x44), or whose
// shots are blocked (iAITask::IsTargetBlocked), heads for a point 10 units away in a Rand32Critical direction for 60
// frames, an entity stuck in place (cEntity +0x70 bit 3) for 10; the detour ends within 2 units of it. The flag 0x800000
// has only the one it begins with. Without a detour, cTarget::WillComplete on the target ends the task, or, when it is to
// hold its place (task flag 0x40000000), leaves the ped there turned to +0x40 (SetFacing's mode 1). Otherwise the
// ped's way there, round what is in its path (pedAvoidance), and the rates of scriptGoto.
// Not ported: of cGotoTargetOnFootStraightLine, the detour along a contact's normal after nine frames of touching
// something (+0x45; cPedCollisionData's +0x31C, which the port's contacts do not keep), the wall jump and the jump (task
// flags 0x2000000 and 0x1000000), the stop at a drop (0x4000000: setKill refuses such an order) and the fire while running
// of the task flag 0x40000 (yoke +0x62: it needs the target of the ped's own cAISensorCone).
bool Pedestrians::onFootGoto(Game& g, Ped& p, Ped::Script::OnFootGoto& t, const int32_t target[3], const Target& entity,
                             PedYoke& y) {
    const auto& s = p.script;
    bool fresh = false;
    auto begin = [&](uint8_t frames) { t.detour = frames; fresh = true; };
    if ((t.flags & 0x800000u) && !t.begin) t.detour = 0;
    else if (t.detour) {
        if (!--t.detour && !(t.flags & 0x800000u) && p.stuck.stuck) begin(10);
    } else if (t.begin || targetBlocked(p, t.flags)) {
        t.begin = false;
        begin(60);
    } else if (!(t.flags & 0x800000u) && p.stuck.stuck) begin(10);
    if (fresh) {
        const int16_t way = (int16_t)(Rand32Critical(0xFFFFu) - 0x7FFF);
        t.to[0] = (int32_t)((uint32_t)p.body.pos[0] + (uint32_t)(int32_t)(((int64_t)fastsinq(way) * 0xA000) >> 12));
        t.to[1] = (int32_t)((uint32_t)p.body.pos[1] + (uint32_t)(int32_t)(((int64_t)fastsinq(way + 0x4000) * 0xA000) >> 12));
        t.to[2] = 0;   // (a tv2d)
    }
    const bool detour = t.detour != 0;
    const int32_t* goal = detour ? t.to : target;
    // cTarget::WillComplete: the radius and half the ped's speed over a thirtieth of a second, one unit at least
    const uint32_t speed = (uint32_t)std::sqrt((double)squareLength(p.body.vel));
    const int32_t reach = std::max((detour ? 2 * kPedWidth : t.radius) +
                                   (int32_t)(((int64_t)((int32_t)speed >> 1) * 0x88) >> 12), 0x1000);
    int32_t d[3];
    between(p.body.pos, goal, d);
    if ((int64_t)d[0] * d[0] + (int64_t)d[1] * d[1] <= ((int64_t)reach * reach & ~(int64_t)0xFFF)) {
        if (detour) t.detour = 0;   // (this frame still goes for it)
        else if (t.flags & 0x40000000u) {
            y.turn = true;
            y.heading = t.facing;
            constrainWalkSpeed(y.rates, 0, 0);
            return false;
        } else return true;
    }
    int32_t aim[3] = {goal[0], goal[1], goal[2]};
    if (t.flags & 0x20000000u) constrainWalkSpeed(y.rates, 2, 3);   // iAITask::ProcessSubTask, before the goto
    pedAvoidance(g, p, aim, detour ? Target{} : entity);
    if (keptInArea(p)) constrainWalkSpeed(y.rates, 0, 0);
    if (!held(p)) constrainWalkSpeed(y.rates, y.rates.min, 2);
    between(p.body.pos, aim, d);
    const int32_t distance = (int32_t)(uint32_t)std::sqrt((double)squareLength(d));
    auto unit = [&](int32_t v) { return distance ? (int32_t)((((int64_t)v << 32) / distance) >> 20) : 0; };
    y.turn = true;
    y.heading = padAngle(unit(d[0]), unit(d[1]));
    if (s.moveRate) {   // cPed +0x35B
        if (s.moveRate == 3 || s.moveRate == 4) constrainWalkSpeed(y.rates, 2, 3);
        else constrainWalkSpeed(y.rates, s.moveRate - 1, s.moveRate - 1);
    }
    if (distance && (uint32_t)((int64_t)t.radius * 100 / distance) > 0x32) constrainWalkSpeed(y.rates, y.rates.min, 1);
    return false;
}

// iAITask::IsTargetBlocked: something stopped the ped's last shot before its target (cWeaponManager +3), and the task does
// not leave it out (its flag 0x400000)
bool Pedestrians::targetBlocked(const Ped& p, uint32_t flags) {
    return p.script.weapons && p.script.weapons->shotBlocked && !(flags & 0x400000u);
}

// cStandStillAndFire's process: turned to the target, or on its very spot off anywhere
void Pedestrians::standAndFire(const Ped& p, const int32_t target[3], PedYoke& y) {
    int32_t d[3];
    between(p.body.pos, target, d);
    const bool there = !squareLength(d);
    y.aimed = y.turn = true;
    y.heading = there ? anyHeading() : padAngle(d[0], d[1]);
    constrainWalkSpeed(y.rates, there ? 3 : 0, there ? 3 : 0);
}

// cKill::Process once the ped is out of any vehicle (killOver has made its tests of the target), then what cPed::Act
// makes of the yoke it leaves (cPed::HandleAiming).
// In the water the ped puts its weapon away (cWeaponManager::SetUseWeapon(0, false)). A state without a sub-task makes
// one, which takes the frame:
//  2 out of the weapon's range (cKill::OutOfRange) it makes for 0.8 of the range from the target (cKill::CreateGoto);
//    as soon as it is within the range, it is 1, or 4 for a ped that may not move or take cover (flag 0x100000); 6 while attached;
//  1 takes cover (coverStep); 3 goes round what stopped its shots, beginning with a detour; 4 stands and fires
//    (cStandStillAndFire); 6 the same while attached, else 2; 5 (Ped::SetKillStrafe) comes with its goto, to a point of its
//    own at a run, and once there does nothing more until another order.
// With one, the sub-task goes first and then says how to go on (below). Shots that are blocked are state 3, unless the
// ped went round something within the last 120 frames (+0x3C). A state that changed drops the sub-task
// (iAITask::HandleStdTaskRequests). A ped may move (cKill::IsAllowedToMove) unless it is attached, the task has the flag
// 0x10000000, or 0x200000 and it is in cover. Its position is secure (cKill::SecurePosition) when it may take cover and
// the nearest vehicle is not about to blow up within 10 units; it is under fire (cKill::IsUnderFire) for two frames from
// a hit by its target.
// The aim (cPed::HandleAimAtExplicitTarget, while a sub-task or the state has the yoke's target set): the fire direction
// is the normalised way to the target (on its very spot a second Rand16Critical(0xFFFF) heading), and the fire is held
// while the target is within cSensorCone::WeaponRangeForTargetDetection (40 units, or cPed +0x367) and the weapon has
// ammunition.
// Not ported: iAITask::StandardSlice, state 0 (cNewGetInVehicle: a ped with a hand weapon gets into its target's vehicle;
// it goes on here as for a target on foot), the yoke's +0xA6 (cEntity::HandleAvoidanceSettings), +0xB6 and
// cKill::OutOfRange's +0xBA, the special sensor cone (cPed +0x348 bit 8, Ped::SetSpecialSensorCone), and cPed::HandleAiming's
// sensor cone when the yoke has no target (the fire direction is then the facing, as its last branch has it).
bool Pedestrians::killStep(Game& g, Ped& p) {
    using Kill = Ped::Script::KillTask;
    auto& s = p.script;
    auto& k = s.kill;
    const uint32_t flags = s.cur.flags;
    const Target who{s.cur.target == kPlayerTarget ? Target::OfPlayer : Target::OfPed,
                     s.cur.target == kPlayerTarget ? 0 : s.cur.target};
    int32_t targetPos[3];
    if (who.kind == Target::OfPlayer) {
        if (g.player.dead || g.arrested()) return false;
        g.focus(targetPos);
    } else {
        const Ped* t = find(s.cur.target);
        if (!t) return false;
        std::copy(t->body.pos, t->body.pos + 3, targetPos);
    }
    if (!s.weapons) return false;
    if (p.body.inWater) s.weapons->setUse(0, false);
    if (k.blockedTimer) --k.blockedTimer;
    int32_t d[3];
    between(p.body.pos, targetPos, d);
    const int64_t d2 = squareLength(d);
    const int32_t range = Weapons_Info(s.weapons->current()->type).range;   // cPed::PrimaryWeaponRange
    const bool outOfRange = (int64_t)range * range < d2;
    const bool noCover = (flags & 0x100000u) != 0;
    auto mayMove = [&] {
        if ((flags & 0x200000u) && k.state == 1) return false;
        return !(flags & 0x10000000u) && !p.body.attached;
    };
    auto secure = [&] {
        if (noCover) return false;
        const Vehicle* car = g.traffic.avoidance().closestVehicle(g, {TrafficAvoidance::Kind::Pedestrian, p.uid});
        if (!car || (uint8_t)(car->health() - 1) >= 0x27) return true;   // cVehicle::IsExplosionRisk
        int32_t away[3];
        between(p.body.pos, car->pos, away);
        return (int64_t)kUnhealthyCarClearance * kUnhealthyCarClearance < squareLength(away) || !mayMove();
    };
    auto safe = [&] { return secure() && !(p.handles.damagedBy == who && p.handles.damagedFrames); };
    auto go = [&](int32_t radius, bool begin) {   // cKill::CreateGoto
        k.sub = Kill::Goto;
        k.go = {};
        k.go.radius = radius;
        k.go.begin = begin;
        k.go.flags = flags & 0xBFFFFFFFu;
    };
    PedYoke y;
    y.rates = {held(p) ? 2 : 3, 0, false};   // cPed +0x35C
    if (k.sub == Kill::NoSub) {
        switch (k.state) {
            case 1: k.sub = Kill::TakeCover; k.cover = {}; break;
            case 2:
                if (p.body.attached) k.state = 6;
                else if (outOfRange && mayMove()) go((int32_t)(((int64_t)range * 0xCCC) >> 12), false);
                else k.state = outOfRange || !mayMove() || noCover ? 4 : 1;
                break;
            case 3:
                if (mayMove()) go(range, true);
                else k.state = 2;
                break;
            case 4: k.sub = Kill::Stand; break;
            case 6:
                if (p.body.attached) k.sub = Kill::Stand;
                else k.state = 2;
                break;
            default: break;
        }
    } else {
        bool done = false;
        if (k.sub == Kill::Goto) done = k.state == 5 ? onFootGoto(g, p, k.go, k.go.at, Target{}, y) : onFootGoto(g, p, k.go, targetPos, who, y);
        else if (k.sub == Kill::TakeCover) done = coverStep(g, p, targetPos, y);
        else standAndFire(p, targetPos, y);
        int next = k.state;
        switch (k.state) {
            case 1:
                if (done) { next = 4; break; }
                next = !(!safe() && mayMove()) && outOfRange && mayMove() ? 2 : 1;
                y.aimed = true;
                break;
            case 2:
                if (done) next = noCover ? 4 : 1;
                else if (!(outOfRange && mayMove())) next = !mayMove() || noCover ? 4 : 1;
                break;
            case 3:
                if (done) { k.blockedTimer = 0x78; next = 2; }
                break;
            case 4:
                TheSound().addPedComment(g, p.uid, 3, 100, 0x258);
                if (!safe() && mayMove() && !noCover) next = 1;
                else if (outOfRange && mayMove()) next = 2;
                y.aimed = true;
                break;
            case 5:
                y.aimed = true;
                if (done) k.sub = Kill::NoSub;   // cTargetHarness is done, and iAITask::HandleStdTaskRequests drops it
                break;
            case 6:
                if (!p.body.attached) k.state = 2;   // (and so the sub-task goes)
                break;
            default: break;
        }
        if (targetBlocked(p, flags) && !p.body.attached && !k.blockedTimer) next = 3;
        if (k.state != next) {
            k.state = next;
            k.sub = Kill::NoSub;
            k.cover = {};
        }
    }
    s.fire.yoke.cover = y.cover;
    bool fire = false;
    if (y.aimed) {
        if (d2 == 0) {
            const int16_t aim = anyHeading();
            p.body.fireDir[0] = (int16_t)fastsinq(aim);
            p.body.fireDir[1] = (int16_t)fastsinq(aim + 0x4000);
            p.body.fireDir[2] = 0;
        } else {
            Normalise3(d);
            for (int i = 0; i < 3; ++i) p.body.fireDir[i] = (int16_t)d[i];
        }
        const int32_t reach = s.rangeOverride ? (int32_t)((uint32_t)s.rangeOverride << 12) : 0x28000;
        const int64_t r2 = ((int64_t)((uint64_t)((int64_t)reach * reach) << 20) >> 20) & ~(int64_t)0xFFF;
        fire = r2 >= d2 && s.weapons->current()->ammoCount() != 0;
        s.fire.yoke.target = s.cur.target;
    } else {
        for (int i = 0; i < 3; ++i) p.body.fireDir[i] = (int16_t)p.body.fwd[i];
    }
    Player::Input in;
    if (y.turn) {
        in.moving = true;
        in.heading = y.heading;
        in.maxLevel = (uint8_t)y.rates.max;
        in.sprint = y.rates.sprint;
    }
    in.crouch = y.crouch;
    p.body.act(in, &g.pedSprites);
    p.movementPrepared = true;
    if (y.turn && y.rates.max) p.wantsMovement = true;
    return fire;
}
