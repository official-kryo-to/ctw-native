// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cPretendCop, cPForceCarBase, cPretendCopCar, cPretendCopForce and cPursuitMonitor (see pursuit.h).
#include "script/pursuit.h"
#include "game.h"
#include "random.h"
#include "sound.h"
#include <algorithm>

namespace script {

int RandomInt(int a, int b) { return (int)Rand32Critical((uint32_t)(std::max(a, b) - std::min(a, b))) + std::min(a, b); }

// cEntity's vicinity listeners: the distance on the ground against the radius, squared in whole units of Q12
static bool inVicinity(const int32_t a[3], const int32_t b[3], int32_t radius) {
    const int64_t dx = (int64_t)a[0] - b[0], dy = (int64_t)a[1] - b[1];
    return (((int64_t)radius * radius) >> 12) << 12 >= dx * dx + dy * dy;
}

void Process::listen(std::function<bool()> test, std::function<void()> fn, uint32_t priority) {
    listeners_.push_back({std::move(test), process_.call(std::move(fn), priority)});
}

void Process::poll() {
    for (const Listener& l : listeners_) if (l.test()) gEventManager().event(CallBackList(l.callback));
}

// ---- cPursuitMonitor

void PursuitMonitor::start(Game& g, uint32_t uid, bool isVehicle) {
    g_ = &g;
    target_ = uid;
    targetIsVehicle_ = isVehicle;
    setState([this] { stateInRange(); });
}

void PursuitMonitor::finish() {   // State_Finished: Stop and the target's Release
    setState([this] { stop(); target_ = 0; });
}

void PursuitMonitor::tick(Game& g) { g_ = &g; poll(); }

const int32_t* PursuitMonitor::targetPos(bool& alive) const {
    alive = false;
    if (!g_ || !target_) return nullptr;
    if (!targetIsVehicle_) {
        const Pedestrians::Ped* p = g_->peds.find(target_);
        if (p) alive = !p->body.dead;
        return p ? p->body.pos : nullptr;
    }
    for (const ::Vehicle& c : g_->cars) if (c.uid == target_) { alive = !c.dead(); return c.pos; }
    return nullptr;
}

// Entity::WhenDead on the player and on the target -> OnDeath, which is Stop. The event comes when one dies: none for one
// that is dead already.
void PursuitMonitor::listenDeaths() {
    if (!g_->player.dead) listen([this] { return g_->player.dead; }, [this] { stop(); }, 3);
    bool alive;
    if (targetPos(alive) && alive) listen([this] { bool a; return targetPos(a) && !a; }, [this] { stop(); }, 3);
}

bool PursuitMonitor::within() const {
    bool alive;
    const int32_t* at = targetPos(alive);
    return at && inVicinity(at, g_->player.pos, distance << 12);
}

void PursuitMonitor::stateInRange() {
    listenDeaths();
    listen([this] { bool a; return targetPos(a) && !within(); }, [this] { setState([this] { stateOutOfRange(); }); });
    if (onInRange) onInRange();
}

void PursuitMonitor::stateOutOfRange() {
    listenDeaths();
    listen([this] { return within(); }, [this] { setState([this] { stateInRange(); }); });
    wait(lostFrames, [this] {   // FlagTargetLost
        if (onLost) onLost();
        finish();
    });
    if (onOutOfRange) onOutOfRange();
}

// ---- cPretendCop

PretendCop::PretendCop() : fireChance(RandomInt(50, 100)) {}
PretendCop::~PretendCop() { release(); }

Pedestrians::Ped* PretendCop::ped() const { return g_ && ped_ ? g_->peds.find(ped_) : nullptr; }
bool PretendCop::alive() const { const Pedestrians::Ped* p = ped(); return p && !p->body.dead; }

static void giveBurst(Pedestrians::Ped& p, int frames) {   // cPed::SetBurstTime
    PedFire& fire = p.script.fire;
    fire.burstLength = (uint8_t)frames;
    if (fire.burst > fire.burstLength) fire.burst = fire.burstLength;
}

void PretendCop::setBurstTime(int frames) { burstTime = frames; if (alive()) giveBurst(*ped(), frames); }
void PretendCop::setFireChance(int chance) { fireChance = chance; if (alive()) g_->peds.setFireChance(*ped(), (unsigned)chance); }
void PretendCop::setWeapon(int type) { weapon = type; if (alive()) g_->peds.giveWeapon(*ped(), type, -1, false); }

// Not ported: Ped::SetDoDriveby (iAITask::HandleDriveBy: the port's people do not shoot from a car)
// Not ported: Entity::SetTargetPriority, Entity::SetTimeSlicing (nothing here reads either)
// Not ported: Ped::AddThreat, Ped::ClearThreats (the port's peds keep no list of whom they attack on sight)
// Not ported: HUDImpl::AddBlip, HUDImpl::ChangeBlipStyle (representation 4 in styles 2 and 3: off the radar, no shape in the world)
void PretendCop::arm(Pedestrians::Ped& p) {
    p.script.on = true;   // held by the script (the handle's reference)
    g_->peds.setMale(p, true);
    giveBurst(p, burstTime);
    g_->peds.setFireChance(p, (unsigned)fireChance);
    g_->peds.giveWeapon(p, weapon, -1, false);
}

bool PretendCop::useSpecificPed(Game& g, uint32_t uid) {
    g_ = &g;
    Pedestrians::Ped* p = g.peds.find(uid);
    if (!p || p->body.dead) return false;
    release();
    ped_ = uid;
    arm(*p);
    return true;
}

bool PretendCop::create(Game& g, int pedType, ::Vehicle& car, int seat) {   // WorldImpl::CreatePedInVehicle, then as above
    g_ = &g;
    ped_ = 0;
    const uint32_t uid = g.peds.createMissionPed(g, pedType, car.pos);
    if (!g.peds.warpIntoVehicle(g, *g.peds.find(uid), car, seat)) { g.peds.removeMissionPed(g, uid); return false; }
    ped_ = uid;
    arm(*g.peds.find(uid));
    inRange_ = true;
    return true;
}

void PretendCop::setDefaultCallbacks() {
    if (!alive()) return;
    listen([this] { return ped() && !alive(); }, [this] { stop(); cleanup(); }, 3);   // Event_Dead
    listen([this] { return ped() && inVicinity(ped()->body.pos, g_->player.pos, 0x41000); }, [this] { inRange_ = true; });
    listen([this] { return ped() && !inVicinity(ped()->body.pos, g_->player.pos, 0x50000); }, [this] { inRange_ = false; });
}

// Entity::Release: the script's hold goes. On foot he walks off as anybody does (Ped::SetWandering(0)); at the wheel he keeps
// the order his car has.
// Not ported: an exit he was ordered and has not begun goes on in the original for a passenger; here he stays in his seat.
void PretendCop::release() {
    if (Pedestrians::Ped* p = ped()) {
        p->script.pending = {};
        p->script.cur = {};
        p->script.exit = {};
        p->script.on = false;
    }
    ped_ = 0;
}

// Not ported: Ped::ClearConstraintArea (see exitCar), cPretendCop::Detach (see PretendCopCar::create)
void PretendCop::cleanup() { stop(); release(); }

// Not ported: cPretendCop::State_AttackOnFoot (once out he would attack the player, Ped::SetKill with flags 0x3000000, inside
// Ped::SetConstraintArea's circle of 0x1E000 around the place: a kill order on the player that seeks cover is not in the
// port), so he stands where he got out until his car's script lets him go
void PretendCop::exitCar() {
    Pedestrians::Ped* p = ped();
    if (!p || p->body.dead) return;
    if (!p->vehicle) { setState([this] { attackOnFoot(); }); return; }
    g_->peds.setExitVehicle(*p, true, true);
    giveBurst(*p, burstTime);
    g_->peds.setFireChance(*p, (unsigned)fireChance);
    listen([this] { return ped() && !ped()->vehicle; }, [this] { setState([this] { attackOnFoot(); }); });   // WhenExitsVehicle
}

// ---- cPForceCarBase

PForceCarBase::~PForceCarBase() { releaseVehicle(); }

::Vehicle* PForceCarBase::vehicle() const {
    if (g_ && vehicle_) for (::Vehicle& c : g_->cars) if (c.uid == vehicle_) return &c;
    return nullptr;
}

bool PForceCarBase::playerInIt() const {
    return vehicle_ && g_->playerCar >= 0 && g_->playerCar < (int)g_->cars.size() && g_->cars[g_->playerCar].uid == vehicle_;
}

void PForceCarBase::releaseVehicle() {   // Entity::Release (a car the player has driven stays his)
    ::Vehicle* car = vehicle();
    if (car && !playerUsed_ && !playerInIt()) car->keep = false;
    vehicle_ = 0;
    playerUsed_ = false;
}

// Not ported: cPForceCarBase::CreateFlashLight and DestroyFlashLight (prop 0x8F on the roof of a car asked for with a flashing
// light: the port attaches no dynamic prop to a car), Entity::SetTargetPriority (see PretendCop::arm)
void PForceCarBase::removeTeam() {
    for (PretendCop& cop : cops) cop.cleanup();
    ::Vehicle* car = vehicle();
    if (car && !car->dead() && !playerInIt()) g_->traffic.setWandering(*g_, *car, 0x21, 0x1000);
    releaseVehicle();
}

// ---- cPretendCopCar

void PretendCopCar::setAutoCreate(Game& g, int vehicleId, int pedType, int level, int respawnDelay, bool secondAttached,
                                  int extraDelay) {
    g_ = &g;
    if (!listening_) {
        listening_ = true;
        g.pretendTakeDowns.add(dataEvents_.call([this] { takenDown(); }));
    }
    stop();
    pedType_ = pedType;
    vehicleId_ = vehicleId;
    respawnDelay_ = respawnDelay;
    level_ = level;
    secondAttached_ = secondAttached;
    wait(RandomInt(1, 20) + extraDelay, [this] { autoCreate(); });
}

void PretendCopCar::end() {
    stop();
    if (!g_) return;
    clearPursuit();
    removeTeam();
}

void PretendCopCar::tick(Game& g) {
    g_ = &g;
    if (playerInIt()) playerUsed_ = true;
    poll();
    for (PretendCop& cop : cops) if (cop.g_) cop.poll();
}

void PretendCopCar::clearPursuit() { if (::Vehicle* car = vehicle()) if (!car->dead()) car->pursuitLevel = 0; }   // SetPursuitStatus(0)

void PretendCopCar::setDefaultCallbacks() {   // Event_Dead: SetState(State_Dead)
    const ::Vehicle* car = vehicle();
    if (!car || car->dead()) return;
    listen([this] { return vehicle() && vehicle()->dead(); }, [this] { setState([this] { stateDead(); }); }, 3);
    listen([this] { return vehicle() && vehicle()->inWater; }, [this] { setState([this] { stateDead(); }); });
}

// WorldImpl::CreateVehicleForPlayerPursuit, its driver as the first of the two and another in a free seat. The car then
// handles as vehicle 0x39 does, and its driver goes as fast as it will (SetSpeed(0x78)).
// Not ported: cProcessManager::HasVehiclesToCleanUp (after a failure it only asks for room in a pool the port does not have)
// Not ported: cPretendCop::CreateAttached (a second man holding on outside: the port attaches no ped to a car; he is left out)
bool PretendCopCar::create() {
    const int index = g_->traffic.createRandomMissionCar(*g_, pedType_, 0, vehicleId_, 0, level_);
    vehicle_ = 0;
    playerUsed_ = false;
    if (index < 0) return false;
    ::Vehicle& car = g_->cars[index];
    vehicle_ = car.uid;
    car.keep = true;   // the script's reference
    g_->traffic.setSpeedValue(car.uid, 0x78);
    // (SetHealth(0xFF): what a new vehicle has)
    if (!cops[0].useSpecificPed(*g_, (uint32_t)car.seatUser[0])) { releaseVehicle(); return false; }
    cops[0].setDefaultCallbacks();
    if (!secondAttached_) {
        int freeSeats = 0;
        for (int seat = 0; seat < 4 && seat < car.numSeats(); ++seat) freeSeats += car.seatUser[seat] == -1;
        if (freeSeats >= 1 && cops[1].create(*g_, pedType_, car, -1)) cops[1].setDefaultCallbacks();
    }
    if ((int)g_->vehicleInfos.size() > 0x39) car.setProperties(g_->vehicleInfos[0x39], 0x39);
    return true;
}

void PretendCopCar::autoCreate() {
    stop();
    clearPursuit();
    removeTeam();
    setState([this] { stateAutoCreate(); });
}

void PretendCopCar::stateAutoCreate() {
    if ((respawn[0] || respawn[1]) && create()) setState([this] { stateNull(); });
    else wait(5, [this] { stateAutoCreate(); });
}

void PretendCopCar::listenChase() {
    // Vehicle::WhenDespawn -> Event_WaitForRespawn: a car the player has not driven, out of sight 74 units away
    listen([this] {
        const ::Vehicle* car = vehicle();
        if (!car || playerUsed_ || g_->view.canSee(car->pos, 0x5000)) return false;
        int32_t focus[3];
        g_->focus(focus);
        const int64_t dx = (int64_t)focus[0] - car->pos[0], dy = (int64_t)focus[1] - car->pos[1];
        return dx * dx + dy * dy >= 0x1564000000LL;
    }, [this] { setState([this] { stateRespawn(); }); });
}

void PretendCopCar::stateNull() {
    ::Vehicle* car = vehicle();
    if (car && !car->dead()) {
        listenChase();
        car->whenPursuitOccupantsWouldExit(process().call([this] { setState([this] { pedsGetOut(); }); }));
        listen([this] { return g_->traffic.stuck(vehicle_); }, [this] { setState([this] { stateStuck(); }); });
    }
    updateNull();
}

void PretendCopCar::updateNull() {
    const ::Vehicle* car = vehicle();
    if (car && !car->dead() && playerInIt()) {   // State_PlayerInVehicle
        setState([this] { clearPursuit(); pedsGetOut(); });
        return;
    }
    wait(2, [this] { updateNull(); });
}

void PretendCopCar::stateStuck() {
    stuckFrame_ = g_->frame;
    ::Vehicle* car = vehicle();
    if (car && !car->dead()) {
        listenChase();
        car->whenPursuitOccupantsWouldExit(process().call([this] { setState([this] { pedsGetOut(); }); }));
    }
    updateStuckness();
}

void PretendCopCar::updateStuckness() {
    if (playerInIt()) setState([this] { clearPursuit(); pedsGetOut(); });
    else if (!g_->traffic.stuck(vehicle_)) setState([this] { stateNull(); });
    else if ((int32_t)g_->frame > (int32_t)(stuckFrame_ + 0xF0)) setState([this] { pedsGetOut(); });
    else wait(1, [this] { updateStuckness(); });
}

void PretendCopCar::pedsGetOut() {   // State_PedsGetOut; State_PlayerInVehicle's after its SetPursuitStatus(0)
    for (PretendCop& cop : cops) cop.wait(1, [&cop] { cop.exitCar(); });
    setState([this] { stateRespawn(); });
}

bool PretendCopCar::anyoneInRange() const {
    for (const PretendCop& cop : cops) if (cop.alive() && cop.inRange()) return true;
    return false;
}

void PretendCopCar::stateRespawn() {
    if (anyoneInRange()) { wait(5, [this] { stateRespawn(); }); return; }
    stop();
    clearPursuit();
    removeTeam();
    setState([this] { stateAutoCreate(); });
}

void PretendCopCar::stateDead() {
    stop();
    clearPursuit();
    removeTeam();
    wait(respawnDelay_, [this] { autoCreate(); });
}

// The event of any car with a pretend level reaches every one of these scripts that has a car: the original compares whether
// the two handles are valid, not whether they are the same car.
void PretendCopCar::takenDown() {
    if (!vehicle()) return;
    if (onTakeDown) onTakeDown();
    setState([this] { stateTakeDown(); });
}

void PretendCopCar::stateTakeDown() {
    if (const ::Vehicle* car = vehicle()) TheSound().scriptSfx(car->pos, 0x175, 0x7F, 0x3E8);
    for (PretendCop& cop : cops) cop.wait(1, [&cop] { cop.exitCar(); });
    wait(2, [this] { updateTakeDown(); });
}

void PretendCopCar::updateTakeDown() {
    if (anyoneInRange()) wait(5, [this] { updateTakeDown(); });
    else setState([this] { stateDead(); });
}

// ---- cPretendCopForce

void PretendCopForce::start(Game& g, int vehicleId, int pedType, int count, int level, int respawnDelay, bool secondAttached,
                            int extraDelay) {
    g_ = &g;
    cleanup();
    for (int i = 0; i < count && i < 4; ++i) {
        cars[i].respawn[0] = cars[i].respawn[1] = true;
        cars[i].setAutoCreate(g, vehicleId, pedType, level, respawnDelay, secondAttached, extraDelay);
    }
    update();
}

void PretendCopForce::setBurstTime(int a, int b) { for (PretendCopCar& car : cars) car.setBurstTime(b == -1 ? a : RandomInt(a, b)); }
void PretendCopForce::setFireChance(int a, int b) { for (PretendCopCar& car : cars) car.setFireChance(b == -1 ? a : RandomInt(a, b)); }

void PretendCopForce::cleanup() {
    stop();
    cleanAtPoint = false;
    for (PretendCopCar& car : cars) car.end();
}

void PretendCopForce::tick(Game& g) {
    g_ = &g;
    for (PretendCopCar& car : cars) car.tick(g);
}

// Not ported: WorldImpl::GetPosOfNearestUtilityGarage (+0xF48 ends the chase near the nearest respray: the port has no list
// of the utility garages)
bool PretendCopForce::checkAutoClean() const {
    if (g_->player.dead || radius < 1 || !cleanAtPoint) return false;
    const int64_t dx = (int64_t)point[0] - g_->player.pos[0], dy = (int64_t)point[1] - g_->player.pos[1];
    return (int64_t)(int32_t)(((int64_t)0x1000 * radius) >> 12) * radius >= dx * dx + dy * dy;
}

void PretendCopForce::update() {
    if (checkAutoClean()) cleanup();
    else wait(5, [this] { update(); });
}

}
