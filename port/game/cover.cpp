// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The cover round vehicles that stand still, and cFindCover, the task that takes a ped to it and fights from it.
#include "cover.h"
#include "events.h"
#include "fixedmath.h"
#include "game.h"
#include "peds.h"
#include "pedyoke.h"
#include "weapons.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr int32_t kPedWidth = 0x1000, kHalfPedWidth = 0x800;   // PED_WIDTH, HALF_PED_WIDTH
constexpr int32_t kSlotSpacing = 0x1800;                       // one and a half PED_WIDTH
constexpr int32_t kRangeScales[4] = {0x1000, 0x1400, 0x1800, 0xA000};   // cFindCover's mWeaponRangeScales, by its state
constexpr uint16_t kChange = 0x5A;                             // frames between cCoverFireQueue's and cCrouchAndFire's turns

int64_t dot(const int32_t a[3], const int32_t b[3]) { return (int64_t)a[0] * b[0] + (int64_t)a[1] * b[1] + (int64_t)a[2] * b[2]; }
void between(const int32_t from[3], const int32_t to[3], int32_t out[3]) {
    for (int k = 0; k < 3; ++k) out[k] = (int32_t)((uint32_t)to[k] - (uint32_t)from[k]);
}
int64_t divide(int64_t a, int64_t b) { return b ? a / b : 0; }   // SDIV

// cVehicle::IsExplosionRisk of the vehicle
bool explosionRisk(const Vehicle& car) { return (uint8_t)(car.health() - 1) < 0x27; }
const Vehicle* vehicle(const Game& g, uint32_t uid) {
    for (const Vehicle& car : g.cars) if (car.uid == uid) return &car;
    return nullptr;
}

// cLongFrameSchedule on gGameFrameCounter's low half
void wait(uint16_t& start) { start = (uint16_t)gEventManager().frameCounter; }
bool fired(uint16_t start) {
    const int32_t passed = (int32_t)(uint16_t)gEventManager().frameCounter - start;
    return (passed < -0x7FFF ? passed + 0x10000 : passed) >= kChange;
}

// sSide::ComputeDerived of sAICoverMetaData: along `dir` from the node towards `other`, `across` the vehicle's side,
// `corner` the way out of the vehicle at the node; as many places as half the side has room for, four at most
void computeSide(const int32_t dir[3], const int32_t across[3], const int32_t corner[3], const int32_t node[3],
                 const int32_t other[3], unsigned booked, bool previous, CoverNodes::Side& s) {
    std::copy(dir, dir + 3, s.dir);
    s.normal[0] = -across[1];
    s.normal[1] = across[0];
    s.normal[2] = 0;
    int32_t n[3] = {corner[0], corner[1], corner[2]};
    Normalise3(n);
    const int32_t k = (int32_t)(divide((int64_t)kHalfPedWidth << 32, dot(n, dir)) >> 8);
    for (int i = 0; i < 3; ++i)
        s.base[i] = node[i] + (int32_t)(((int64_t)k * n[i]) >> 12) + (int32_t)(((int64_t)kHalfPedWidth * dir[i]) >> 12);
    int32_t way[3];
    between(node, other, way);
    const int32_t length = (int32_t)(uint32_t)std::sqrt((double)dot(way, way)) - 2 * kPedWidth;
    if (length < 0) { s.slots = (int8_t)(previous ? 0xFE : 0xFF); return; }
    const int32_t places = (int32_t)(((int64_t)(length / 2) << 32) / kSlotSpacing >> 20) >> 12;
    s.slots = (int8_t)((0xFFFFFFFFu << (places & 31)) | booked | 0xF0u);
}
}  // namespace

// sSide::SlotPos
void CoverNodes::Side::slotPos(unsigned slot, int32_t out[3]) const {
    for (int k = 0; k < 3; ++k) out[k] = base[k] + (int32_t)(((int64_t)kSlotSpacing * (int32_t)((uint32_t)dir[k] * slot)) >> 12);
}

CoverNodes::CoverNodes() { for (int i = 16; i-- > 0;) free_.push_back(i); }

// cVehicle::TurnDynamicNodesOn, for a vehicle that has none: cDynamicNodeData::Add gives it four while there are any
// (64 in all), cDynamicNodeData::Update puts them half a ped's width off its corners, in steps of an eighth of a unit
// (half a unit in height), in the order front left, front right, back right, back left.
void CoverNodes::turnOn(const Vehicle& car) {
    for (const Group& group : groups_) if (group.serial && group.car == car.uid) return;
    if (free_.empty()) return;
    Group& group = groups_[free_.back()];
    free_.pop_back();
    group.car = car.uid;
    group.serial = ++serial_;
    std::copy(car.pos, car.pos + 3, group.pos);
    const int32_t across = (2 * car.hx + kPedWidth) / 2, along = (2 * car.hy + kPedWidth) / 2;
    const int32_t rx = (int32_t)(((int64_t)car.right[0] * across) >> 12), ry = (int32_t)(((int64_t)car.right[1] * across) >> 12);
    const int32_t fx = (int32_t)(((int64_t)car.fwd[0] * along) >> 12), fy = (int32_t)(((int64_t)car.fwd[1] * along) >> 12);
    const int32_t x[4] = {fx - rx, fx + rx, rx - fx, -fx - rx}, y[4] = {fy - ry, fy + ry, ry - fy, -fy - ry};
    for (int i = 0; i < 4; ++i)
        group.nodes[i] = {(int16_t)((car.pos[0] + x[i]) >> 9), (int16_t)((car.pos[1] + y[i]) >> 9), (int8_t)(car.pos[2] >> 11), 0};
}

// cVehicle::SetPos marks a vehicle that moves and the end of its process then takes its nodes away
// (cDynamicNodeData::Remove), as its destruction does.
void CoverNodes::update(const Game& g) {
    for (int i = 0; i < 16; ++i) {
        Group& group = groups_[i];
        if (!group.serial) continue;
        const Vehicle* car = vehicle(g, group.car);
        if (car && std::equal(car->pos, car->pos + 3, group.pos)) continue;
        group = {};
        free_.push_back(i);
    }
}

void CoverNodes::position(int node, int32_t out[3]) const {
    const Node& n = at(node);
    out[0] = n.x * 512;
    out[1] = n.y * 512;
    out[2] = n.z * 2048;
}

// cNodeId::GetCoverMetaData for a vehicle's node, then the half cFindCover::GetCoverInfo asks for: the row towards the
// previous node or the next, and the normal of the other row.
void CoverNodes::side(int node, bool previous, Side& out, int32_t otherNormal[3]) const {
    int32_t pos[3], before[3], after[3], a[3], b[3];
    position(node, pos);
    position((node & ~3) | ((node + 3) & 3), before);
    position((node & ~3) | ((node + 1) & 3), after);
    between(before, pos, a);
    between(pos, after, b);
    if (dot(a, a) > 0x199000) {
        Normalise3(a);
        if (dot(b, b) > 0x199000) Normalise3(b);
        else std::copy(a, a + 3, b);
    } else {
        Normalise3(b);
        std::copy(b, b + 3, a);
    }
    const int32_t back[3] = {-a[0], -a[1], -a[2]};
    const int32_t outBack[3] = {back[0] - b[0], back[1] - b[1], back[2] - b[2]}, outOn[3] = {a[0] + b[0], a[1] + b[1], a[2] + b[2]};
    Side rows[2];
    computeSide(back, a, outBack, pos, before, at(node).booked >> 4, true, rows[0]);
    computeSide(b, b, outOn, pos, after, at(node).booked & 0xF, false, rows[1]);
    out = rows[previous ? 0 : 1];
    std::copy(rows[previous ? 1 : 0].normal, rows[previous ? 1 : 0].normal + 3, otherNormal);
}

CoverPlace::CoverPlace(std::shared_ptr<CoverNodes> n, int node, bool previous, unsigned slot)
    : nodes(std::move(n)), node(node), serial(nodes->serial(node)), previous(previous), slot(slot) {
    nodes->book(node, previous, slot);
}
CoverPlace::~CoverPlace() { if (valid()) nodes->unbook(node, previous, slot); }
void CoverPlace::stepBack() {
    nodes->unbook(node, previous, slot);
    nodes->book(node, previous, --slot);
}

// cFindCover::IsCoverNodeGood without conditions (cKill's 0): the target within the scaled range of the weapon and on
// the far side of the vehicle, round neither side of a vehicle more than a unit high, and the vehicle not about to
// blow up
bool Pedestrians::coverGood(const Game& g, const Ped& p, const int32_t target[3], int32_t scale, int node, bool previous) const {
    CoverNodes::Side side;
    int32_t otherNormal[3], first[3], v[3];
    cover->side(node, previous, side, otherNormal);
    side.slotPos(0, first);
    between(first, target, v);
    const int32_t range = (int32_t)(((int64_t)scale * Weapons_Info(p.script.weapons->current()->type).range) >> 12);
    const int64_t reach2 = ((int64_t)((uint64_t)((int64_t)range * range) << 20) >> 20) & ~(int64_t)0xFFF;
    if (reach2 < dot(v, v) || dot(side.normal, v) >= 0) return false;
    const Vehicle* car = vehicle(g, cover->car(node));
    if (!car) return false;
    if (2 * car->hz > 0x1000) {
        int32_t pos[3];
        cover->position(node, pos);
        between(pos, target, v);
        if (dot(otherNormal, v) < 0) return false;
    }
    return !explosionRisk(*car);
}

// cFindCover::FindAndBook on cFindCover::FindNearestFreeCoverNode: of the first free places within 3 units, the one
// most nearly on the way to the target (its last argument, which would make that 64, is not set by cKill)
// Not ported: cPed::OnEnteringCover and cPed::OnLeavingCover (the events of a script's listeners on the ped: the port's
// peds have no such lists).
void Pedestrians::findCover(const Game& g, Ped& p, const int32_t target[3]) {
    auto& c = p.script.kill.cover;
    c.state = 3;
    int32_t way[3];
    between(p.body.pos, target, way);
    if ((int32_t)(uint32_t)std::sqrt((double)dot(way, way)) < 0x29) return;
    Normalise3(way);
    int32_t best = -0x1000;
    int found = -1;
    bool foundPrevious = false;
    unsigned foundSlot = 0;
    for (int node = 0; node < 64; ++node) {
        if (!cover->used(node)) continue;
        for (bool previous : {true, false}) {
            if (!coverGood(g, p, target, 0x1000, node, previous)) continue;
            CoverNodes::Side side;
            int32_t otherNormal[3], at[3], to[3];
            cover->side(node, previous, side, otherNormal);
            unsigned slot = 0;
            while (slot < 4 && (side.slots >> slot & 1)) ++slot;
            if (slot == 4) continue;
            side.slotPos(slot, at);
            between(p.body.pos, at, to);
            if (dot(to, to) >= 0x9000000) continue;
            Normalise3(to);
            const int32_t along = (int32_t)(dot(to, way) >> 12);
            if (best >= along) continue;
            best = along;
            found = node;
            foundPrevious = previous;
            foundSlot = slot;
        }
    }
    if (found < 0) return;
    c.place = std::make_shared<CoverPlace>(cover, found, foundPrevious, foundSlot);
    c.state = 1;
}

// cFindCover::Process as cKill's sub-task: true when it is done. State 0 looks for a place (none: 3, which fails), 1 goes
// to within a unit of it, 2 fights from it. A place that is no longer good (its vehicle moved, blew up, or the target
// is out of 1.25 or 1.5 times the range or has come round) is let go for another. In place the ped's own shots pass the
// vehicle (cWeaponManager::Fire's gpHACK_DONT_HIT_ENITY). The flag 0x80000 has it crouch there and not shoot past it.
// Not ported: cPed::HandleCrouching (yoke +0x78: a crouching ped is drawn lower and moves at half speed: Player has no
// such pose; it stands), the yoke's aim along the side (+0x22, +0xB0), which cKill's own target replaces.
bool Pedestrians::coverStep(Game& g, Ped& p, const int32_t target[3], PedYoke& y) {
    auto& c = p.script.kill.cover;
    const uint32_t flags = p.script.cur.flags;
    using Cover = Ped::Script::KillTask::Cover;
    CoverNodes::Side side{};
    int32_t otherNormal[3];
    auto good = [&] {
        if (!c.place || !c.place->valid()) return false;
        cover->side(c.place->node, c.place->previous, side, otherNormal);
        return coverGood(g, p, target, kRangeScales[c.state], c.place->node, c.place->previous);
    };
    const bool had = c.sub != Cover::NoSub;
    if (had) {
        bool done = c.state == 0 || c.state == 3;   // (a stop request: the sub-task has this frame still)
        if (c.sub == Cover::Walk) done |= onFootGoto(g, p, c.go, c.go.at, {}, y);
        else if (c.sub == Cover::Queue) done |= !good() || (coverQueue(g, p, target, side, y), false);
        else crouchStep(p, target, c.sub == Cover::CrouchFire, y);
        if (done) c.sub = Cover::NoSub;
    }
    auto clear = [&] { c.place.reset(); c.state = 0; };   // cFindCover::ClearCover
    switch (c.state) {
        case 0:
            if (!had) findCover(g, p, target);
            break;
        case 1:
            if (!good()) clear();
            else if (!had) {   // cFindCover::AddGoto
                c.sub = Cover::Walk;
                c.go = {};
                c.go.flags = flags & 0xBFFFFFFFu;
                c.go.radius = kPedWidth;
                side.slotPos(c.place->slot, c.go.at);
                c.go.at[2] = 0;   // (a tv2d)
            } else if (c.sub == Cover::NoSub) c.state = 2;
            break;
        case 2:
            if (!good()) clear();
            else if (!had) {   // cFindCover::AddAtCoverSubTask
                const Vehicle* car = vehicle(g, cover->car(c.place->node));
                c.heading = padAngle(side.normal[0], side.normal[1]);
                c.change = false;
                c.standing = true;
                c.turn = Cover::NoTurn;
                c.op = c.place->slot == 0 ? 1 : 0;
                wait(c.since);
                c.sub = flags & 0x80000u ? Cover::Crouch : car && 2 * car->hz <= 0x1000 ? Cover::CrouchFire : Cover::Queue;
            } else if (c.sub == Cover::NoSub) {
                clear();
                return true;
            } else if (!(flags & 0x80000u)) y.cover = cover->car(c.place->node);
            break;
        default: return true;
    }
    return false;
}

// cCoverFireQueue::Process for a ped: it waits in its place turned away from the vehicle (operation 0; 1 in the first
// place, next to the corner) and moves up as the places before it come free. Every 90 frames the first in the row steps
// out to the corner (2), stands there and fires (3), and 90 frames later goes back (1).
void Pedestrians::coverQueue(Game& g, Ped& p, const int32_t target[3], const CoverNodes::Side& row, PedYoke& y) {
    auto& c = p.script.kill.cover;
    using Cover = Ped::Script::KillTask::Cover;
    if (fired(c.since) || c.change) { c.change = true; wait(c.since); }
    const bool stop = c.change;
    if (c.op == 0) {
        bool moved = c.place->slot == 0;
        if (moved) c.op = 1;
        else if (!(row.slots >> (c.place->slot - 1) & 1)) { c.place->stepBack(); moved = true; }
        if (moved && c.turn != Cover::NoTurn) row.slotPos(c.place->slot, c.go.at);
    }
    if (c.turn != Cover::NoTurn) {
        bool done = false;
        if (c.turn == Cover::Go) done = onFootGoto(g, p, c.go, c.go.at, {}, y);
        else standAndFire(p, target, y);
        if (done || stop) c.turn = Cover::NoTurn;
        if (done) c.op = c.op == 2 ? 3 : c.op;
        return;
    }
    if (c.change) {
        c.change = false;
        c.op = c.op == 1 ? 2 : c.op == 3 ? 1 : c.op;
    }
    if (c.op == 3) { c.turn = Cover::Stand; return; }
    c.turn = Cover::Go;
    c.go = {};
    c.go.flags = 0x41B;
    if (c.op == 2) cover->position(c.place->node, c.go.at);   // cCoverFireQueue::AddPopOut
    else {                                                     // cCoverFireQueue::AddGoto
        c.go.flags = 0x4000041B;
        c.go.facing = c.heading;
        row.slotPos(c.place->slot, c.go.at);
    }
}

// cCrouch::Process (turned along the side, still), or cCrouchAndFire::Process behind a vehicle a unit high or less: it
// stands and fires, and crouches, by turns of 90 frames
void Pedestrians::crouchStep(Ped& p, const int32_t target[3], bool andFire, PedYoke& y) {
    auto& c = p.script.kill.cover;
    using Cover = Ped::Script::KillTask::Cover;
    if (andFire) {
        if (fired(c.since) || c.change) { c.change = true; wait(c.since); }
        if (c.turn == Cover::NoTurn) {
            if (c.change) { c.change = false; c.standing = !c.standing; }
            c.turn = c.standing ? Cover::Stand : Cover::Go;
            return;
        }
        const bool stand = c.turn == Cover::Stand;
        if (c.change) c.turn = Cover::NoTurn;
        if (stand) { standAndFire(p, target, y); return; }
    }
    y.turn = true;
    y.heading = c.heading;
    constrainWalkSpeed(y.rates, 0, 0);
}
