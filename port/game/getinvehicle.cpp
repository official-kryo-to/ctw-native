// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cNewGetInVehicle for a ped a script holds: Ped::SetEnterVehicle's order. A plan of the vehicle's (cVehicle::GetPlan) says
// by which door he goes in and over which seats; he walks to the door, opens it, slides into its seat and moves on to the
// one he wants. The player's own way in is Game::startEnter and Game::tickTask.
//
// Not ported: a seat somebody else sits in. cNewGetInVehicle::HandleVictimReaction (AddJackSeat, HandleJackCrime,
// HandleFinaliseJacking), cNewGetInVehicle::HandleVictimDriveOff and, for a plan that puts him straight in,
// cSeats::HelperWarpOutOf get the other one out; here the order ends at the door instead, as it does where a victim is not
// to be touched. States 4 and 5 (the jacking and its tries at a locked door, with cPed::OnJackFailed) go with it, and so does
// Ped::SetJackVehicle.
// Not ported: iAITask::FindVehicle, another vehicle for one that is gone before he has begun: the order ends
// Not ported: cSeats' plan for the police (for the arrest of a player in his car, which the port does without this task)
// Not ported: cVehicle::SetPropertiesFromVehicleInfoForThis (see script::Vehicle::SetProperties), and the boats' animations
// (0x9E, 0x9F) with their ways in: the port has no boats
#include "fire.h"
#include "fixedmath.h"
#include "game.h"
#include "gfx/pedsprites.h"
#include "lookups.h"
#include "peds.h"
#include "sound.h"
#include <algorithm>

namespace {
using Ped = Pedestrians::Ped;
constexpr int kWarp = 0x64;   // eOp: straight into the seat he wants

Vehicle* carOf(Game& g, uint32_t uid) {
    if (uid) for (Vehicle& c : g.cars) if (c.uid == uid) return &c;
    return nullptr;
}

int64_t apart2(const int32_t a[3], const int32_t b[3]) {
    int64_t sum = 0;
    for (int k = 0; k < 3; ++k) {
        const int64_t d = (int32_t)((uint32_t)a[k] - (uint32_t)b[k]);
        sum += d * d;
    }
    return sum;
}

int seatOf(int op) {   // cNewGetInVehicle::GetSeatFromOp
    if (op < 1 || op > 10) return 4;
    return op > 8 ? 0 : (op - 1) & 3;
}

// cNewGetInVehicle::GetSeatDoorOffsetFromOp: the door he stands at, in the vehicle's space. The far side of a bike is door
// 1; doors at the back of the vehicle serve the seats 2 and 3 from its middle (+0x73).
void doorOf(const Vehicle& car, int op, bool& rear, int32_t out[3]) {
    const int door = op == 10 ? 1 : seatOf(op);
    car.doorSpawnPoint(door, out);
    if ((door & 6) == 2 && car.hasRearDoors()) {
        out[0] = 0;
        rear = true;
    }
}

void place(const Vehicle& car, Ped& p) {   // cAttachedManager: he goes with the vehicle, turned as he was attached
    const auto& t = p.script.getIn;
    car.localToWorld(t.off, p.body.pos);
    p.body.setHeading((int16_t)(car.heading() + t.heading));
    std::copy(car.vel, car.vel + 3, p.body.vel);
}

void detach(Game& g, Ped& p) {   // cPed::Detach: not below the ground
    p.body.attached = false;
    if (!g.collision.ok()) return;
    const int32_t* at = p.body.pos;
    const int32_t ground = (int32_t)(g.collision.ground(at[0] / 4096.f, at[1] / 4096.f, (float)(at[2] + 0x3C00) / 4096.f).z * 4096.f);
    if (at[2] < ground) p.body.pos[2] = ground;
}

void unbook(Vehicle& car, int seat) { if (seat >= 0 && seat < 4) car.seatBooked[seat] = 0; }   // cSeats::UnBookSeat
}   // namespace

// ---- the seats

// cSeats::GetPedWhoBooked: who is in the seat or on his way to it (kPlayerTarget: the player), 0 for nobody. A seat is in
// use (cSeats::IsSeatInUse) while there is one. The player's bookings are those of his CarTask: the seat he wants from the
// start, and the one he slides into.
uint32_t Pedestrians::seatHolder(const Game& g, const Vehicle& car, int seat) const {
    if (seat < 0 || seat >= 4) return 0;
    if (car.seatUser[seat] != -1) return car.seatUser[seat] < 0 ? kPlayerTarget : (uint32_t)car.seatUser[seat];
    const auto& task = g.task;
    const bool his = !task.boat && task.car >= 0 && task.car < (int)g.cars.size() && &g.cars[task.car] == &car;
    using Task = Game::CarTask;
    if (his && task.op == Task::SlideIn && task.seat == seat) return kPlayerTarget;
    if (car.seatBooked[seat] && find(car.seatBooked[seat])) return car.seatBooked[seat];
    const bool under = task.op == Task::GotoDoor || task.op == Task::OpenDoor || task.op == Task::SlideIn;
    return his && under && (task.shuffle ? 0 : task.seat) == seat ? kPlayerTarget : 0;
}

// cSeats +0x20 bits 12 to 15 (cSeats::SetSeatAccessBlocked): somebody is in the seat, or sliding into it
bool Pedestrians::seatBlocked(const Game& g, const Vehicle& car, int seat) const {
    if (seat < 0 || seat >= 4) return false;
    if (car.seatUser[seat] != -1) return true;
    const uint32_t uid = seatHolder(g, car, seat);
    if (uid == kPlayerTarget) return g.task.op == Game::CarTask::SlideIn && g.task.seat == seat;
    const Ped* p = uid ? find(uid) : nullptr;
    return p && p->script.getIn.on && p->script.getIn.state == 8 && p->script.getIn.sub && p->script.getIn.seat == seat &&
           p->script.getIn.vehicle == car.uid;
}

namespace {
bool friendOf(const Pedestrians& peds, const Ped& p, uint32_t uid) {   // cPed::IsFriendOf; the player is nobody's friend
    const Ped* o = uid == Pedestrians::kPlayerTarget ? nullptr : peds.find(uid);
    return o && peds.isFriend(p, o->type, o->subtype);
}

// cVehicle::IsDoorValid. `jack`: a seat in use will do, a friend's never.
// Not ported: cPed +0x348 bit 3 (Ped::SetJackable) here and below: nothing in the port clears it, every occupant can be taken
bool doorValid(Game& g, const Ped& p, const Vehicle& car, int seat, bool jack) {
    if (seat >= car.numSeats()) return false;
    const uint32_t holder = g.peds.seatHolder(g, car, seat);
    if (holder && !jack && holder != p.uid) return false;
    if (holder && (car.seatUser[seat] != -1 || holder != p.uid) && friendOf(g.peds, p, holder)) return false;
    return g.doorClear(car, seat);
}

bool doorValidForBike(const Ped& p, const Game& g, const Vehicle& car, bool jack) {   // cVehicle::IsDoorValidForBike, seat 0
    if ((!car.isBike() && car.numSeats() > 1) || car.numSeats() <= 0) return false;
    if (car.seatUser[0] == -1) return true;
    return jack && !friendOf(g.peds, p, g.peds.seatHolder(g, car, 0));
}

bool usableForPlan(const Game& g, const Ped& p, const Vehicle& car, int seat, bool jack) {   // cVehicle::CanBeUsedForPlan
    if (g.peds.seatHolder(g, car, seat) && !jack) return false;   // (his own booking counts)
    if (car.seatUser[seat] == -1) return true;
    const Ped* o = g.peds.find(g.peds.seatHolder(g, car, seat));
    return !o || !g.peds.isFriend(*o, p.type, p.subtype);
}

// cVehicle::CheckSeatValidity: 1 to 4 by the seat's own door, 5 to 8 the same through an empty seat, 9 and 10 onto a bike.
// Only the first step of a man on foot needs the door.
bool stepValid(Game& g, const Ped& p, const Vehicle& car, int op, bool first, bool jack) {
    if (op == kWarp) return !car.doorsLocked;
    if (op == 9 || op == 10) return doorValidForBike(p, g, car, jack);
    if (op < 1 || op > 8) return false;
    const int seat = seatOf(op);
    if (car.numSeats() < (seat < 2 ? 1 : 2)) return false;
    jack = jack && op < 5;
    return first ? doorValid(g, p, car, seat, jack) : usableForPlan(g, p, car, seat, jack);
}

bool driversSide(const Ped& p, const Vehicle& car) {   // cVehicle::GetPedFacingToVehicleSide
    if (p.vehicle == car.uid) return true;
    int32_t local[3], at[2][3];
    for (int door = 0; door < 2; ++door) {
        car.doorSpawnPoint(door, local);
        car.localToWorld(local, at[door]);
    }
    return apart2(at[1], p.body.pos) >= apart2(at[0], p.body.pos);
}

const int32_t* planFor(Game& g, const Ped& p, const Vehicle& car, int seat, bool jack) {   // cVehicle::GetPlan
    const auto& plans = TheSeatTables().plans[driversSide(p, car) ? 0 : 1][seat];
    for (const auto& plan : plans) {
        if (!plan[0]) return nullptr;   // sPlanSequence::GetPlan: the end of them
        bool good = true;
        for (int i = 0; good && i < 4 && plan[i]; ++i) good = stepValid(g, p, car, plan[i], i == 0 && !p.vehicle, jack);
        if (good) return plan;
    }
    return nullptr;
}

// cVehicle::GetFreeSeat: the driver's, else the nearest of the others that no friend has; 4 for none
int freeSeat(const Game& g, const Ped& p, const Vehicle& car) {
    if (!g.peds.seatHolder(g, car, 0)) return 0;
    int best = 4;
    int64_t nearest = 0;
    for (int seat = 1; seat < car.numSeats() && seat < 4; ++seat) {
        const uint32_t holder = g.peds.seatHolder(g, car, seat);
        if (holder && friendOf(g.peds, p, holder)) continue;
        int32_t local[3], at[3];
        car.seatOffset(seat, local);
        car.localToWorld(local, at);
        const int64_t d = apart2(at, p.body.pos);
        if (best == 4 || nearest >= d) { best = seat; nearest = d; }
    }
    return best;
}
}   // namespace

// ---- the order

// Ped::SetEnterVehicle(vehicle, seat, run, a, jack, overPlayer) for AddOrder(task, 0, true). Seat -1 is the vehicle's choice
// (freeSeat), -2 the first one not in use; true without an order when he is in the seat, or for those two in any of them or
// on his way to one. The task's constructor books the seat if it is free.
// Not ported: a seat past the fourth (the original reads past its tables)
bool Pedestrians::setEnterVehicle(Game& g, Ped& p, Vehicle& car, int seat, bool run, bool a, bool jack, bool overPlayer) {
    if (p.body.dead) return false;   // (his hub runs no task)
    if (p.vehicle == car.uid && p.seat == seat) return true;
    if (seat == -1 || seat == -2) {
        for (int s = 0; s < 4; ++s) if (seatHolder(g, car, s) == p.uid) return true;
        if (seat == -1) seat = freeSeat(g, p, car);
        else for (seat = 0; seat < 4 && (seat >= car.numSeats() || seatHolder(g, car, seat)); ++seat) {}
    }
    if (seat < 0 || seat > 3) return false;
    Ped::Script::Order o;
    o.kind = Ped::Script::Order::EnterVehicle;
    o.flags = 0x41Bu | (run ? 0x20000000u : 0u) | (a ? 0x40000000u : 0u);
    auto& t = o.getIn;
    t.on = true;
    t.vehicle = car.uid;
    t.from = p.vehicle;
    t.seat = t.wanted = seat;
    t.jack = jack;
    t.overPlayer = overPlayer;
    if (seat < car.numSeats() && !seatHolder(g, car, seat)) {
        car.seatBooked[seat] = p.uid;
        t.booked = true;
    }
    p.script.on = true;
    p.script.reactiveAttack = false;
    p.flee = {};
    p.script.pending = o;
    return true;
}

namespace {
// What OnDelete and Reset give back: the seats he booked and is not in
void giveUpSeats(const Pedestrians& peds, Ped& p, Vehicle& car, bool all) {
    const auto& t = p.script.getIn;
    for (int seat = 0; seat < 4; ++seat) {
        if (car.seatBooked[seat] != p.uid || !peds.find(p.uid)) continue;
        if ((t.booked && (seat == t.seat || seat == t.wanted)) || (all && seat < car.numSeats())) unbook(car, seat);
    }
}
}   // namespace

// cNewGetInVehicle::OnDelete: the order is over, or another takes its place. Sliding in, he is left beside the seat
// (cVehicle::GetOffsetForJacking).
void Pedestrians::getInOver(Game& g, Ped& p) {
    auto& t = p.script.getIn;
    Vehicle* car = carOf(g, t.vehicle);
    if (p.body.attached && !p.vehicle) {
        if (t.state == 8 && car) {
            car->seatOffset(t.seat, t.off);
            t.off[0] += t.seat & 1 ? 0x1800 : -0x1800;
            place(*car, p);
        }
        detach(g, p);
    }
    if (car) giveUpSeats(*this, p, *car, p.vehicle != car->uid);
    t = {};
}

// cNewGetInVehicle::Reset: thread 0 sleeps, and the task begins again (its state 7) when it wakes. It then has the order's
// place among the pending ones (scriptSleep).
void Pedestrians::getInSleep(Game& g, Ped& p) {
    auto& s = p.script;
    if (!s.getIn.on || s.pending.kind != Ped::Script::Order::None) return;   // (another order waits: OnDelete)
    getInReset(g, p);
    s.cur.getIn = s.getIn;
    s.getIn = {};
}

void Pedestrians::getInReset(Game& g, Ped& p) {
    auto& t = p.script.getIn;
    Vehicle* car = carOf(g, t.vehicle);
    if (p.body.attached && !p.vehicle) detach(g, p);
    if (car) {
        if (t.state == 8) unbook(*car, t.seat);
        giveUpSeats(*this, p, *car, false);
    }
    t.booked = t.sub = false;
    t.state = 7;
}

// ---- the task

namespace {
// cSeats::WarpToSeat and, in the seat he wants, cPed::OnEnteredVehicle
// Not ported: the vehicle's cEntity +0x70 bit 3, which he takes over (cEntity::SetStuck: the port's vehicles have none), and
// his own flames gone from sight inside (cEntity::SetVisible)
void intoSeat(Game& g, Ped& p, Vehicle& car, int seat, bool final) {
    unbook(car, seat);   // (he is in it: seatUser)
    g.peds.takeSeat(g, p, car, seat);
    if (seat == 0) {   // cAITaskHub::RemoveAll: whatever the vehicle was doing
        g.traffic.forget(car.uid);
        g.clearCarOrders(car);
    }
    if (!final) return;
    car.carGenerated = false;   // cVehicle::ClearIsGeneratedCar
    if (Fires_PedOnFire(g, p.uid) && !car.openTop() && !car.isBike()) Fires_SetVehicleOnFire(g, car, false);
    gEventManager().event(p.handles.whenEntersVehicle);
}

bool warp(Game& g, Ped& p, Vehicle& car, int seat) {   // cNewGetInVehicle::HandleWarp
    if (car.seatUser[seat] != -1 || car.doorsLocked || g.peds.seatBlocked(g, car, seat)) return false;
    intoSeat(g, p, car, seat, true);
    return true;
}

// The one-shot animation of a sub-task, on the ped held to the vehicle at `t.off`
void animate(Game& g, Ped& p, const Vehicle& car, int upper, int legs, bool flip, const int32_t* way) {
    auto& t = p.script.getIn;
    p.body.attached = true;
    p.body.playOneShot(upper, legs, flip);
    std::fill(t.vel, t.vel + 3, (int16_t)0);
    if (way) constantVelocity(g.pedSprites, upper + p.body.bodySet * 0x113, way, t.vel);
    t.sub = true;
    place(car, p);
}

void toDoor(const Vehicle& car, Ped& p, int op) {   // iAITask::Attach at the door, less the vehicle's scale (VehicleScale)
    auto& t = p.script.getIn;
    doorOf(car, op, t.rear, t.off);
    const int32_t scale = car.isBike() ? 0x14CC : 0x1199;
    for (int32_t& k : t.off) k = (int32_t)(uint32_t)((uint64_t)(((int64_t)k * ((int64_t)1 << 32)) / scale) >> 20);
}

// cNewGetInVehicle::AddOpenDoorAnimation, its door opened (cVehicle::OpenDoor), facing the vehicle
void openDoor(Game& g, Ped& p, Vehicle& car, int op) {
    auto& t = p.script.getIn;
    toDoor(car, p, op);
    const bool right = t.seat & 1;
    t.heading = right ? -0x4000 : 0x4000;
    car.openDoor(t.seat);
    if (t.rear) animate(g, p, car, 0x94, 0x95, right, nullptr);
    else if (right) animate(g, p, car, 8, 9, true, nullptr);
    else animate(g, p, car, 6, 7, false, nullptr);
}

// cNewGetInVehicle::AddSlideIntoSeatAnim: from the door to the seat, up onto a bike, down into a car with a roof
void slideIn(Game& g, Ped& p, Vehicle& car, int op) {
    auto& t = p.script.getIn;
    int32_t was[3], seat[3];
    std::copy(p.body.pos, p.body.pos + 3, was);
    toDoor(car, p, op);
    t.heading = 0;
    car.seatOffset(t.seat, seat);
    int32_t way[3];
    for (int k = 0; k < 3; ++k) way[k] = (int32_t)((uint32_t)seat[k] - (uint32_t)t.off[k]);
    if (car.isBike()) way[2] += 0x1000;
    else if (!car.openTop()) way[2] = -0xCCC;
    int64_t side = 0;
    for (int k = 0; k < 3; ++k) side += (int64_t)car.right[k] * (int32_t)((uint32_t)was[k] - (uint32_t)car.pos[k]);
    if (car.isBike()) animate(g, p, car, 0x5A, 0x5B, side >= 1, way);
    else if (t.rear) animate(g, p, car, 0x92, 0x93, side >= 1, way);
    else animate(g, p, car, 0xC, 0xD, side >= 1, way);
}

// cNewGetInVehicle::HandleLockedDoor: he tries the door, and that is the end of it (state 6)
// Not ported: what a cop says to the player inside (cAudioManager::PlayCopWantsToArrestPlayer's event 0x9B): only the door
void lockedDoor(Game& g, Ped& p, Vehicle& car, int seat) {
    auto& t = p.script.getIn;
    car.doorSpawnPoint(seat, t.off);
    if ((seat & ~1) == 2 && car.hasRearDoors()) {
        t.off[0] = 0;
        t.rear = true;
    } else if (seat == 0 && !driversSide(p, car)) t.off[0] = -t.off[0];
    t.heading = 0;
    const bool right = t.seat & 1;
    if (car.isBike()) {
        car.bikeMounted = 0;
        animate(g, p, car, 0xD8, 0xD9, right, nullptr);
    } else {
        animate(g, p, car, 0xA, 0xB, right, nullptr);
        const bool his = g.playerCar >= 0 && g.playerCar < (int)g.cars.size() && &g.cars[g.playerCar] == &car;
        TheSound().pedEvent(p.uid, p.body.pos, 0x3E, p.type == 10 && his ? 0x46 : 0x7F, 0xC8);
    }
    t.state = 6;
}

bool readPlan(Game& g, Ped& p, Vehicle& car);

// cNewGetInVehicle::RunPreEnterSeat: a locked door stops him, unless he is inside; else the seat is his
bool preEnter(Game& g, Ped& p, Vehicle& car, bool inside) {
    auto& t = p.script.getIn;
    if (car.doorsLocked && !inside) {
        lockedDoor(g, p, car, seatOf(t.ops[t.step]));
        return false;
    }
    car.seatBooked[t.seat] = p.uid;
    return true;
}

// cNewGetInVehicle::RunPostEnterSeat: in the seat, the door shut behind him; false: it is the one he wants
// Not ported: cNewGetInVehicle::HandleRoofLights, cNewGetInVehicle::HandleStealCopCar, the camera and the bonnet, here and
// above: they are the player's alone (Game::finishEnter)
bool postEnter(Game& g, Ped& p, Vehicle& car) {
    auto& t = p.script.getIn;
    if (car.seatUser[t.seat] != -1) return false;   // (the player's slide, which does not wait for a ped's)
    const bool final = t.seat == t.wanted;
    intoSeat(g, p, car, t.seat, final);
    if (car.doorOpen(t.seat)) car.closeDoor(t.seat);
    if (final) return false;
    ++t.step;
    return readPlan(g, p, car);
}

// cNewGetInVehicle::RunReadPlan: the plan's next step. False: the task is done
bool readPlan(Game& g, Ped& p, Vehicle& car) {
    auto& t = p.script.getIn;
    if (p.vehicle && p.seat == t.wanted) return false;
    const int op = t.step < 4 ? t.ops[t.step] : 0;
    if (op == kWarp) return warp(g, p, car, t.wanted);   // (done on the next frame, by the line above)
    if (op) t.seat = seatOf(op);
    if (!op || car.seatUser[t.seat] != -1) {   // the end of the plan, or somebody in the way
        if (car.doorOpen(t.seat)) car.closeDoor(t.seat);
        return false;
    }
    const uint32_t holder = g.peds.seatHolder(g, car, t.seat);
    if (holder && holder != p.uid) {
        if (g.peds.seatBlocked(g, car, t.seat)) {   // he waits while the other one slides in
            t.state = 1;
            return true;
        }
        unbook(car, t.seat);
    }
    if (p.vehicle != car.uid) {
        if (preEnter(g, p, car, false)) t.state = 8;
        return true;
    }
    preEnter(g, p, car, true);   // cNewGetInVehicle::RunEnterSeat, from another of its seats: at once
    return postEnter(g, p, car);
}
}   // namespace

// cNewGetInVehicle::Process, a step a frame: 0 the plan, 2 the way to the door, 3 opening it, 1 and 8 into the seat, 6 a
// locked door tried, 7 again from the start. True: the body has had its frame (it walked, or the vehicle carries it).
// Not ported: the yoke's +0xA6 (its avoidance settings) and +0xAA, cPed +0x2F0, and cLocalAreaKnowledge::ReFlagAvoidance (the
// vehicle, back among what is walked round: here a goto passes over its own target only)
bool Pedestrians::getInStep(Game& g, Ped& p) {
    auto& s = p.script;
    auto& t = s.getIn;
    Vehicle* car = carOf(g, t.vehicle);
    const auto finish = [&] {
        s.cur = {};
        s.exit = {};
        getInOver(g, p);
    };
    if (!car) { finish(); return false; }
    const int op = t.step < 4 ? t.ops[t.step] : 0;

    if (!t.sub) {
        switch (t.state) {
        case 0: {
            const int32_t* plan = planFor(g, p, *car, t.wanted, t.jack);
            if (!plan) { finish(); return false; }
            std::copy(plan, plan + 4, t.ops);
            if (!seatHolder(g, *car, t.wanted) && !car->doorsLocked) {
                t.booked = true;
                car->seatBooked[t.wanted] = p.uid;
            }
            t.step = 0;
            t.state = 2;
            t.seat = t.ops[0] == kWarp ? t.wanted : seatOf(t.ops[0]);
            break;
        }
        case 1:
            if (!readPlan(g, p, *car)) finish();
            break;
        case 2:
            if (!p.vehicle || p.vehicle == t.from) {   // cNewGetInVehicle::AddMoveToDoor
                t.sub = true;
                t.from = 0;
            } else if (p.vehicle == car->uid && !readPlan(g, p, *car)) finish();
            break;
        case 3:
            t.rear = false;
            if (car->doorOpen(t.seat) || car->isBike() || car->openTop()) t.state = 1;
            else openDoor(g, p, *car, op);
            break;
        case 7: t.state = 0; break;
        case 8: slideIn(g, p, *car, op); break;
        default: break;
        }
        return p.body.attached;
    }

    bool acted = false, over = false;
    if (t.state == 2) {
        bool there = false;
        if (!p.vehicle) {   // (else ClearedVehicle's cExitCar has him: scriptOrders)
            int32_t to[3] = {car->pos[0], car->pos[1], car->pos[2]};
            if (op != kWarp) {
                int32_t door[3];
                doorOf(*car, op, t.rear, door);
                car->localToWorld(door, to);
            }
            there = scriptGoto(g, p, to, op == kWarp ? 0 : 0x2000, 2, 2, {Target::OfVehicle, car->uid});
            acted = !there;
        }
        if (car->inWater) { finish(); return acted; }
        const int64_t away2 = apart2(p.body.pos, car->pos);
        const int32_t still[3] = {0, 0, 0};
        if (apart2(car->vel, still) < 0xE1000001LL &&
            ((t.jack && !doorValid(g, p, *car, t.seat, true)) ||
             (!t.overPlayer && t.seat < car->numSeats() && car->seatUser[t.seat] == -2))) {   // another way in
            getInReset(g, p);
            t.state = 0;
            return acted;
        }
        if (!there) {
            if (p.stuck.stuck && t.near) {   // against the vehicle: straight in, if it is near
                if (away2 <= 0x64000000) warp(g, p, *car, t.wanted);
                finish();
                return acted;
            }
        } else {
            if (!t.near && away2 < 0x2400001) t.near = true;
            t.sub = false;
            if (op == kWarp) {
                if (t.near) warp(g, p, *car, t.wanted);
                finish();
                return acted;
            }
            if (car->doorsLocked) over = true;
            else t.state = 3;
        }
    } else {
        const bool done = p.body.stepOneShot(&g.pedSprites);
        if (!done) for (int k = 0; k < 3; ++k) t.off[k] += t.vel[k];
        place(*car, p);
        acted = true;
        if (done) {
            detach(g, p);
            t.sub = acted = false;
            if (t.state == 6) {
                if (car->isBike()) car->bikeMounted = 1;
                over = true;
            } else if (t.state == 3) t.state = 1;
            else {
                over = !postEnter(g, p, *car);
                acted = p.vehicle != 0;
            }
        }
    }
    // somebody else is sliding into his seat
    const uint32_t holder = seatHolder(g, *car, t.seat);
    if (seatBlocked(g, *car, t.seat) && holder != p.uid && car->seatUser[t.seat] == -1) over = true;
    if (!over) return acted;
    if ((t.state & ~1) == 2 && car->doorsLocked && !t.sub) {
        lockedDoor(g, p, *car, seatOf(op));
        return true;
    }
    finish();
    return acted;
}
