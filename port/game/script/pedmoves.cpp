// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// What a script has a ped do besides going and killing: look about him, crouch, roll aside, see somebody; and what the
// ped's process tells the script at its end (he stands again, a car is about to hit him).
#include "../fire.h"
#include "../fixedmath.h"
#include "../game.h"
#include "../pedyoke.h"
#include "../random.h"
#include <algorithm>
#include <cstdlib>

namespace {
constexpr int16_t kFovCone = 2048;     // PLAYER_FOV_CONE: cSensorCone's constructor gives it to a ped's cone too
constexpr int32_t kPullback = 10240;   // AVERANGE_PULLBACK_VALUE

using Order = Pedestrians::Ped::Script::Order;

void order(Pedestrians::Ped& p, const Order& o) {   // cSimpleMover::AddOrder(task, 0, true)
    p.script.on = true;
    p.script.reactiveAttack = false;
    p.flee = {};
    p.script.pending = o;
}
int64_t squareLength(const int32_t v[3]) { return (int64_t)v[0] * v[0] + (int64_t)v[1] * v[1] + (int64_t)v[2] * v[2]; }
uint8_t lookTime(uint8_t time) { return time ? time : (uint8_t)(Rand16Critical(10) + 10); }   // cLookAround::SetStateLookTime
}  // namespace

// Ped::SetLookAround(range, flags, time): cLookAround(ped, range, flags | 0x41B, time), whose constructor takes the heading
// he has now and the frames of its first turn.
// Not ported: Ped::SetLookAround without the flag 0x40000000 (the task goes on the hub's thread 1 and counts its range
// down): such an order is not taken.
bool Pedestrians::setLookAround(Ped& p, int range, uint32_t flags, int time) {
    if (!(flags & 0x40000000u)) return false;
    Order o;
    o.kind = Order::LookAround;
    o.flags = flags | 0x41B;
    o.look.range = (uint16_t)range;
    o.look.heading = p.body.heading();
    o.look.time = (uint8_t)time;
    o.look.frames = lookTime(o.look.time);
    order(p, o);
    return true;
}

// Ped::SetCrouching: cCrouch(heading, 0x1000041B), or cIdle(heading) to stand up again. Both keep him where he is, turned
// the way he was.
// Not ported: cPed::HandleCrouching (yoke +0x78: the crouched ped drawn lower, the port's Player has no such pose)
void Pedestrians::setCrouching(Ped& p, bool crouch) {
    Order o;
    o.kind = crouch ? Order::Crouch : Order::Idle;
    o.flags = 0x1000041B;
    o.look.heading = p.body.heading();
    o.look.faces = true;
    order(p, o);
}

// Ped::SetDive on foot: a cAnimation of state 0xB along the direction for the hub's thread 1. Its constructor picks the
// quadrant and turns him at once; the roll begins when thread 0's task has had its last frame (scriptOrders).
void Pedestrians::setDive(Ped& p, const int32_t direction[3]) {
    if (!p.script.on) return;
    int32_t dir[3] = {direction[0], direction[1], direction[2]};
    Normalise3(dir);
    auto& dive = p.script.dive;
    dive = {};
    dive.rotation = aimRoll(p, dir, dive.way);
    dive.onFoot = true;
    dive.state = Ped::Script::Dive::Pending;
}

void Pedestrians::lookStep(Game& g, Ped& p) {
    Order& o = p.script.cur;
    Order::Look& t = o.look;
    int16_t heading = t.heading;
    bool turn = true;
    if (o.kind == Order::LookAround) {
        if (!t.range) o = {};   // the time is up: once more the way he looked at first, and the task is done
        else {
            // left by 0x222 a frame up to 45 degrees, then right, then back; each for its frames, and the frame a turn
            // ends in asks nothing of the ped
            if (t.state == 0) t.offset = (int16_t)std::max<int>((int16_t)(t.offset - 0x222), -0x2000);
            else if (t.state == 1) t.offset = (int16_t)std::min<int>((int16_t)(t.offset + 0x222), 0x2000);
            else if (t.offset < 0) t.offset = (int16_t)std::min<int>((int16_t)(t.offset + 0x222), 0);
            else t.offset = (int16_t)std::max<int>((int16_t)(t.offset - 0x222), 0);
            if (t.timer < t.frames) {
                heading = (int16_t)(t.heading + t.offset);
                ++t.timer;
            } else {
                t.timer = 0;
                t.frames = lookTime(t.time);
                t.state = t.state == 2 ? 0 : t.state + 1;
                turn = false;
            }
        }
    }
    Player::Input in;
    if (turn) {
        in.moving = true;
        in.heading = heading;
        in.maxLevel = 0;   // sVirtYoke::ConstrainWalkSpeed(0, 0)
    }
    p.body.act(in, &g.pedSprites);
    p.movementPrepared = true;
}

// Ped::SetGoTo's task with a flag that Pedestrians::scriptGoto does not know: the same goto, by onFootGoto
bool Pedestrians::heldGoto(Game& g, Ped& p) {
    PedYoke y;
    y.rates = {held(p) ? 2 : 3, 0, false};   // cPed +0x35C
    if (onFootGoto(g, p, p.script.go, p.script.cur.point, Target{}, y)) return true;
    Player::Input in;
    in.moving = y.turn;
    in.heading = y.heading;
    in.maxLevel = (uint8_t)y.rates.max;
    in.sprint = y.rates.sprint;
    p.body.act(in, &g.pedSprites);
    p.movementPrepared = true;
    if (y.turn && y.rates.max) p.wantsMovement = true;
    return false;
}

// Ped::HasSpottedEntity: cSensorCone::IsInSensorCone for a ped's own cone, which is cSensorCone::Validate being 1. The
// entity is alive and visible, no farther than cPed +0x367 (40 units) from a point two and a half units behind him, and
// within the cone about his facing from there. (Nothing asks for a line of sight.)
bool Pedestrians::hasSpotted(const Game& g, const Ped& p, const Target& who) const {
    int32_t at[3];
    if (who.kind == Target::OfPlayer) {
        if (g.player.dead || (g.player.hidden && g.playerCar < 0)) return false;
    } else if (who.kind == Target::OfPed) {
        const Ped* t = find(who.uid);
        if (!t || t->body.dead || (t->body.hidden && !t->vehicle)) return false;
    } else if (who.kind == Target::OfVehicle) {
        const auto car = std::find_if(g.cars.begin(), g.cars.end(), [&](const Vehicle& c) { return c.uid == who.uid; });
        if (car == g.cars.end() || car->dead()) return false;
    }
    if (!targetPos(g, who, at)) return false;
    int32_t d[3];
    for (int k = 0; k < 3; ++k)
        d[k] = (int32_t)((uint32_t)at[k] - (uint32_t)p.body.pos[k] + (uint32_t)(((int64_t)p.body.fwd[k] * kPullback) >> 12));
    const int64_t range = p.script.rangeOverride ? (int64_t)p.script.rangeOverride << 12 : 0x28000;
    const int64_t d2 = squareLength(d);
    if (!d2 || range * range < d2) return false;
    Normalise3(d);
    const int64_t dot = (int64_t)d[0] * p.body.fwd[0] + (int64_t)d[1] * p.body.fwd[1] + (int64_t)d[2] * p.body.fwd[2];
    return (int32_t)(uint32_t)((uint64_t)dot >> 12) >= kFovCone;
}

// The end of cPed::Process: whether he stands (yoke +0x98, which only a cAnimation that has not ended clears: a hit, a
// fall, a roll, a daze's), told when it becomes so; then cPed::DoImpactEarlyWarning, for a living ped on his feet with a
// callback for it: a vehicle that meets him within 30 frames (cLocalAreaKnowledge::GetIntercept), at 10 units a second or
// more and with him ahead of it.
void Pedestrians::signals(Game& g, Ped& p) {
    auto& h = p.handles;
    const bool animated = p.body.reacting() || p.deadFrames >= 0 || p.rollFrames >= 0 ||
                          (p.dazed.on && p.dazed.cur.sub == Ped::Dazed::Animation);
    if (!animated && !h.standing) gEventManager().event(h.whenStanding);
    h.standing = !animated;
    if (p.body.dead) return;
    h.whenCollisionImminent.processList(false);
    if (h.whenCollisionImminent.empty() || p.body.attached || p.vehicle) return;
    TrafficAvoidance::Intercept hit;
    if (!g.traffic.avoidance().interceptPed(g, p.uid, hit, true, true)) return;
    if (hit.time >= 0x1E000 || hit.pedestrian || hit.player) return;
    for (const Vehicle& car : g.cars) {
        if (car.uid != hit.uid) continue;
        if (squareLength(car.vel) < 0x64000001LL) return;
        int64_t ahead = 0;
        for (int k = 0; k < 3; ++k) ahead += (int64_t)car.fwd[k] * (int32_t)((uint32_t)p.body.pos[k] - (uint32_t)car.pos[k]);
        if (ahead >= 1) gEventManager().event(h.whenCollisionImminent);
        return;
    }
}

// cPed::SetAllEnemy: every record of the type in the ped's own list of enemies.
// Not ported: cAITaskHub::UpdateAmbientMonitor (asked for when cThreats::AnySet changes: the port's peds have no
// cAmbientMonitor to watch for these enemies)
void Pedestrians::antagonise(Ped& p, int type) const {
    ownThreats(p);
    const std::array<uint8_t, 7> friends = p.friends;
    p.friends.fill(0);
    befriend(p, type, -1);   // cThreats::SetAll is the same for either list
    for (size_t i = 0; i < p.enemies.size(); ++i) p.enemies[i] |= p.friends[i];
    p.friends = friends;
}
