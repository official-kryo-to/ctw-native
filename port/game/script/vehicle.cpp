// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "script/vehicle.h"
#include "damage.h"
#include "game.h"
#include "gamepools.h"
#include <algorithm>
#include <cmath>

namespace script {

// ---- VehicleType ----------------------------------------------------------------------------------------------------
void VehicleType::Load(Game& g, int id) {   // VehicleType::Load: the vehicle requested, its model held
    id_ = id;
    info_ = id >= 0 && id < (int)g.vehicleInfos.size() ? &g.vehicleInfos[id] : nullptr;
    if (info_) g.carModel(id);
}
int VehicleType::GetType() const { return info_ ? info_->type() : 0; }                // VehicleType::GetType
int VehicleType::GetNumOfSeats() const { return info_ ? info_->s32(0x10C) : 0; }      // VehicleType::GetNumOfSeats

// ---- the handle -----------------------------------------------------------------------------------------------------
::Vehicle* Vehicle::get() const {
    if (!uid_) return nullptr;
    for (::Vehicle& c : g_->cars) if (c.uid == uid_) return &c;
    return nullptr;
}

void Vehicle::hold() {   // cEntity::OnReferenced with the first one: the entity holds its sector
    ::Vehicle* c = get();
    if (!c) return;
    if (!c->scriptRefs++ && !c->keep) c->keep = c->scriptKeeps = true;
}

// The handle let go of. The last one: the listener is deleted, and the car is a random one from now on, or it is destroyed
// (cVehicle::Destroy).
// Not ported: a destroyed car's occupants that another script holds stay in the world (the port takes them with the car);
// and the car the player is in, or getting into, is let go instead (the port cannot take it from under him).
void Vehicle::drop(bool random) {
    ::Vehicle* c = get();
    Game* g = g_;
    g_ = nullptr;
    uid_ = 0;
    if (!c || --c->scriptRefs) return;
    c->clearCallbacks();
    if (c->scriptKeeps) c->keep = c->scriptKeeps = false;
    if (random) return;
    const int index = (int)(c - g->cars.data());
    if (index == g->playerCar || g->task.onCar(index)) return;
    for (int user : c->seatUser) if (user == -2) return;
    g->peds.discardOccupants(*c);
    g->removeCar(index);
}

Vehicle::Vehicle(Game& g, ::Vehicle& car) : g_(&g), uid_(car.uid) { hold(); }
Vehicle::Vehicle(const Vehicle& o) : g_(o.g_), uid_(o.uid_) { hold(); }
Vehicle& Vehicle::operator=(const Vehicle& o) {
    if (this == &o) return *this;
    Vehicle was(*this);   // (the new one is held before the old one goes: they may be the same car)
    drop(false);
    g_ = o.g_;
    uid_ = o.uid_;
    hold();
    return *this;
}

// ---- Entity ---------------------------------------------------------------------------------------------------------
bool Vehicle::IsAlive() const { const auto* c = get(); return c && !c->dead(); }

bool Vehicle::Release() {   // Entity::Release: the only handle makes it random first
    const auto* c = get();
    const bool last = c && c->scriptRefs == 1;
    drop(true);
    return last;
}

// Entity::Delete. Not ported: +0x948 bit 6 on a dead one let go (nothing in the port reads it)
bool Vehicle::Delete(bool letGo) {
    if (letGo) Release();
    else drop(false);
    return true;
}

// From Entity::Attach, Entity::IsAttached, Entity::Detach
void Vehicle::Attach(const Vehicle& to, const int32_t offset[3]) const {
    auto* c = get();
    const auto* other = to.get();
    if (c && other) c->attach(*other, offset);
}
bool Vehicle::IsAttached() const { const auto* c = get(); return c && c->attached(); }
void Vehicle::Detach() const {
    auto* c = get();
    if (!c) return;
    const ::Vehicle* from = nullptr;
    for (const ::Vehicle& o : g_->cars) if (o.uid == c->attachedTo()) from = &o;
    c->detach(from);
}

void Vehicle::GetPosition(int32_t out[3]) const {
    const auto* c = get();
    for (int k = 0; k < 3; ++k) out[k] = c ? c->pos[k] : 0;
}

bool Vehicle::SetPosition(const int32_t pos[3], bool, bool upright) const {   // (`safe` only picks cWorld::IsPositionSafe's test)
    auto* c = get();
    if (c) c->setPosition(pos, upright);
    return c != nullptr;
}

void Vehicle::SetProofs(bool a1, bool a2, bool a3, bool a4, bool a5, bool a6, bool a7, bool a8, bool a9) const {   // Entity::SetProofs
    auto* c = get();
    if (!c) return;
    const bool on[9] = {a1, a2, a3, a4, a5, a6, a7, a8, a9};
    static constexpr uint16_t bit[9] = {0x1, 0x400, 0x2, 0x8, 0x40, 0x100, 0x2000, 0x800, 0x8000};
    for (int i = 0; i < 9; ++i) c->proofs = on[i] ? (uint16_t)(c->proofs | bit[i]) : (uint16_t)(c->proofs & ~bit[i]);
}

void Vehicle::SetPlayerDamageStatus(int status) const {   // Entity::SetPlayerDamageStatus: +0x6E bits 4 and 5
    auto* c = get();
    if (!c || status < 0 || status > 2) return;
    c->playerDamageOnly = status == 1;
    c->proofs = status == 2 ? (uint16_t)(c->proofs | 0x20) : (uint16_t)(c->proofs & ~0x20);
}

bool Vehicle::IsInWater() const { const auto* c = get(); return c && c->inWater; }

void Vehicle::WhenDead(const CallBack& cb) const {   // Entity::WhenDead: priority 3
    auto* c = get();
    if (!c || c->dead()) return;
    CallBack top = cb;
    top.priority = 3;
    c->deadCallbacks.add(top);
}
void Vehicle::WhenDamaged(const CallBack& cb) const {   // Entity::WhenDamaged: priority 1
    auto* c = get();
    if (!c) return;
    CallBack first = cb;
    first.priority = 1;
    c->damagedCallbacks.add(first);
}
void Vehicle::WhenInWater(const CallBack& cb) const { if (auto* c = get()) c->inWaterCallbacks.add(cb); }         // Entity::WhenInWater
void Vehicle::WhenOutOfWater(const CallBack& cb) const { if (auto* c = get()) c->outOfWaterCallbacks.add(cb); }   // Entity::WhenOutOfWater

// ---- SimpleMover, Physical ------------------------------------------------------------------------------------------
int Vehicle::GetHeading() const {   // SimpleMover::GetHeading
    const auto* c = get();
    return c ? (int)((((uint16_t)c->heading() >> 1) & 0x7FFFu) * 0x2D03u >> 20) : 0;
}
bool Vehicle::SetHeading(int degrees) const {   // SimpleMover::SetHeading
    auto* c = get();
    if (c) c->setHeading((int16_t)(degrees * 0xB6));
    return c != nullptr;
}
bool Vehicle::TurnTo(const int32_t point[3]) const {   // Entity::TurnTo: at once
    auto* c = get();
    if (!c) return false;
    const float away = (float)(int32_t)((uint32_t)c->pos[0] - (uint32_t)point[0]);
    const float ahead = (float)(int32_t)((uint32_t)point[1] - (uint32_t)c->pos[1]);
    c->setHeading((int16_t)-(int16_t)std::clamp((int)(atan2f(away, ahead) * 10430.f), -0x8000, 0x7FFF));
    return true;
}
void Vehicle::GetForward(int32_t out[3]) const {   // SimpleMover::GetForward
    const auto* c = get();
    for (int k = 0; k < 3; ++k) out[k] = c ? c->fwd[k] : 0;
}
void Vehicle::GetRight(int32_t out[3]) const {   // SimpleMover::GetRight
    const auto* c = get();
    for (int k = 0; k < 3; ++k) out[k] = c ? c->right[k] : 0;
}
void Vehicle::SetVelocity(const int32_t v[3]) const { if (auto* c = get()) c->setVelocity(v); }
int32_t Vehicle::GetMass() const { const auto* c = get(); return c ? c->mass() : 0; }   // Vehicle::GetMass

// ---- what it is -----------------------------------------------------------------------------------------------------
int Vehicle::GetId() const { const auto* c = get(); return c ? c->infoId : 0; }   // Vehicle::GetId
int Vehicle::GetType() const {                                                    // Vehicle::GetType
    const auto* c = get();
    return c && (size_t)c->infoId < g_->vehicleInfos.size() ? g_->vehicleInfos[c->infoId].type() : 0;
}
int Vehicle::GetColour() const { const auto* c = get(); return c ? c->palette : 0; }   // Vehicle::GetColour

// Vehicle::SetColour (cVehicleModelInstance::SetColour): the colour if the model has parts for it (cModelInstance::HasVariance:
// a batch whose mask has the bit), else a random one of the vehicle's, else the first of the 26 the model has.
// Not ported: cVehicleInfoManager::MarkColourJustUsed (the port's random colour keeps no history)
void Vehicle::SetColour(int palette) const {
    auto* c = get();
    if (!c || (size_t)c->infoId >= g_->vehicleInfos.size()) return;
    const Model* model = g_->carModel(c->infoId);
    const auto has = [model](int p) {
        if (model) for (const ModelBatch& b : model->batches) if (b.mask >> (p & 31) & 1) return true;
        return false;
    };
    if (!has(palette)) {
        palette = g_->randomPalette(g_->vehicleInfos[c->infoId]);
        if (!has(palette))
            for (int p = 0; p < 0x1A; ++p) if (has(p)) { palette = p; break; }
    }
    c->palette = palette;
}

// Vehicle::SetProperties. (A driver getting in then gives the vehicle its own handling back in the original,
// cSeats::WarpToSeat; not ported: cVehicle::SetPropertiesFromVehicleInfoForThis, whose AIInfo::Remap table the port lacks.)
void Vehicle::SetProperties(int id) const {
    auto* c = get();
    if (c && id >= 0 && id < (int)g_->vehicleInfos.size()) c->setProperties(g_->vehicleInfos[id], id);
}

int32_t Vehicle::GetSpeed() const { const auto* c = get(); return c ? c->speed() : 0; }   // Vehicle::GetSpeed
void Vehicle::SetSpeed(int speed) const {                                                 // Vehicle::SetSpeed: +0x955
    auto* c = get();
    if (!c) return;
    c->scriptSpeed = (uint8_t)speed;
    g_->traffic.setSpeed(uid_, speed);
}
bool Vehicle::IsOnRoof() const { const auto* c = get(); return c && c->isOnRoof(&g_->collision); }                 // Vehicle::IsOnRoof
bool Vehicle::IsSensibleForAIToUse() const { const auto* c = get(); return c && c->usableByAI(&g_->collision); }   // Vehicle::IsSensibleForAIToUse
void Vehicle::SetAutoLevel(bool on) const { if (auto* c = get()) c->autoLevel = on; }                              // Vehicle::SetAutoLevel
void Vehicle::SetFatForAvoidancePurposes(int fat) const { if (auto* c = get()) c->avoidanceFat = (int8_t)fat; }    // Vehicle::SetFatForAvoidancePurposes

// ---- damage ---------------------------------------------------------------------------------------------------------
int Vehicle::GetHealth() const { const auto* c = get(); return c ? c->health() : 0; }                         // Vehicle::GetHealth
void Vehicle::SetHealth(int health) const { if (auto* c = get()) c->setHealth((unsigned)health, true); }      // Vehicle::SetHealth
int Vehicle::GetLastDamageType() const { const auto* c = get(); return c ? c->lastDamageType : 0; }           // Entity::GetLastDamageType
int Vehicle::GetDamageTakenMultiplier() const { const auto* c = get(); return c ? c->damagePercent : 0; }     // Vehicle::GetDamageTakenMultiplier
void Vehicle::SetDamageTakenMultiplier(int percent) const { if (auto* c = get()) c->damagePercent = (uint8_t)percent; }   // Vehicle::SetDamageTakenMultiplier
void Vehicle::SetCollisionDamageMultiplier(int which) const {   // Vehicle::SetCollisionDamageMultiplier: +0x948 bits 17-19
    if (auto* c = get()) c->collisionDamageScale = g_->traffic.drivingProps().collisionDamageScale(which & 7);
}

// Vehicle::Explode: a type-15 hit of 0xFF from nobody, with no weapon (0x1D).
// Not ported: the explosion of the car the player drives (the port holds it burning at 0x1E health; the original blows it up
// and leaves it that health)
bool Vehicle::Explode() const {
    auto* c = get();
    if (!c || !c->health()) return false;
    DamageInfo info;
    info.damage = 0xFF;
    info.type = 15;
    info.weaponType = 0x1D;
    DamageTarget target;
    target.car = c;
    Damage(*g_, target, info);
    return true;
}

bool Vehicle::IsOnFire() const { return get() && Fires_VehicleOnFire(*g_, uid_); }                    // Vehicle::IsOnFire
void Vehicle::BlowDoorsOff(int which) const { if (auto* c = get()) c->blowDoorsOff(which); }          // Vehicle::BlowDoorsOff
bool Vehicle::SetTakenDown() const {                                                                  // Vehicle::SetTakenDown
    auto* c = get();
    if (!c || c->takenDown) return false;
    c->setTakenDown(true);
    return true;
}
bool Vehicle::ForceTakeDown() const {   // Vehicle::ForceTakeDown
    auto* c = get();
    if (!c || c->takenDown) return false;
    c->stampTakeDownInfo();
    return g_->signalPossibleTakeDown(*c, true);
}
void Vehicle::Respray() const { if (auto* c = get()) c->respray(); }                                                  // Vehicle::Respray
void Vehicle::WhenSetOnFire(const CallBack& cb) const { if (auto* c = get()) c->setOnFireCallbacks.add(cb); }          // Vehicle::WhenSetOnFire
void Vehicle::WhenResprayed(const CallBack& cb) const { if (auto* c = get()) c->resprayedCallbacks.add(cb); }          // Vehicle::WhenResprayed

// ---- lights, alarm, doors -------------------------------------------------------------------------------------------
void Vehicle::ActivateRoofLights(bool on) const { if (auto* c = get()) c->siren = on; }                                // Vehicle::ActivateRoofLights
bool Vehicle::AreRoofLightsActive() const { const auto* c = get(); return c && c->siren; }                             // Vehicle::AreRoofLightsActive
void Vehicle::ActivateHeadLights(bool on) const { if (auto* c = get()) c->setHeadLights(on); }                         // Vehicle::ActivateHeadLights
void Vehicle::SetHazards(bool on) const {   // Vehicle::SetHazards: +0x948 bit 9; off takes the left indicator (bit 7) with it
    auto* c = get();
    if (!c) return;
    c->hazards = on;
    if (!on) c->indicators &= 2;
}
int Vehicle::GetHotWireMode() const { const auto* c = get(); return c ? c->hotwireClass : 0; }                         // Vehicle::GetHotWireMode
void Vehicle::SetHotWireMode(int mode) const { if (auto* c = get()) c->setHotWireMode(mode); }                         // Vehicle::SetHotWireMode
void Vehicle::SetAlarmOnlyTriggersFromHotWire(bool on) const { if (auto* c = get()) c->alarmOnlyFromHotwire = on; }    // Vehicle::SetAlarmOnlyTriggersFromHotWire
bool Vehicle::IsCarAlarmSounding() const { const auto* c = get(); return c && c->alarmTimer != 0; }                    // Vehicle::IsCarAlarmSounding
void Vehicle::WhenAlarmTriggers(const CallBack& cb) const { if (auto* c = get()) c->whenAlarmTriggers(cb); }           // Vehicle::WhenAlarmTriggers

// Vehicle::SetDoorsLocked: a bike has none; cSeats::LockDoors refuses while a seat is booked by someone who is not in it yet
bool Vehicle::SetDoorsLocked(bool on) const {
    auto* c = get();
    if (!c || c->isBike()) return false;
    if (on) {
        const auto op = g_->task.op;
        const bool gettingIn = op == Game::CarTask::GotoDoor || op == Game::CarTask::OpenDoor || op == Game::CarTask::SlideIn;
        if (gettingIn && g_->task.car == (int)(c - g_->cars.data())) return false;
        for (int seat = 0; seat < c->numSeats() && seat < 4; ++seat)
            if (c->seatUser[seat] == -1 && g_->peds.seatHolder(*g_, *c, seat)) return false;
    }
    c->doorsLocked = on;
    return true;
}

// ---- seats ----------------------------------------------------------------------------------------------------------
int Vehicle::GetNumberOfSeats() const { const auto* c = get(); return c ? c->numSeats() : 0; }   // Vehicle::GetNumberOfSeats
int Vehicle::GetNumberOfFreeSeats() const {                                                      // Vehicle::GetNumberOfFreeSeats
    const auto* c = get();
    int n = 0;
    for (int i = 0; c && i < c->numSeats() && i < 4; ++i) n += !g_->peds.seatHolder(*g_, *c, i);
    return n;
}
bool Vehicle::HasFreeSeat() const { return GetNumberOfFreeSeats() != 0; }                             // Vehicle::HasFreeSeat
bool Vehicle::HasDriver() const { const auto* c = get(); return c && c->seatUser[0] != -1; }          // Vehicle::HasDriver
uint32_t Vehicle::GetPedInSeat(int seat) const {   // Vehicle::GetPedInSeat, Vehicle::GetDriver (the port has no virtual peds to make real)
    const auto* c = get();
    if (!c || seat < 0 || seat >= 4 || c->seatUser[seat] == -1) return 0;
    return c->seatUser[seat] == -2 ? Pedestrians::kPlayerTarget : (uint32_t)c->seatUser[seat];
}
// Vehicle::AllOccupantsLeave(delay, false): everybody in it is ordered out (cExitCar), the door shut behind them, seat by seat
// Not ported: Vehicle::AllOccupantsLeave for the player in it (his way out of a car is not an order in the port)
bool Vehicle::AllOccupantsLeave(bool delay) const {
    const auto* c = get();
    if (!c) return false;
    for (int seat = 0; seat < c->numSeats() && seat < 4; ++seat) {
        Pedestrians::Ped* p = c->seatUser[seat] > 0 ? g_->peds.find((uint32_t)c->seatUser[seat]) : nullptr;
        if (p && !g_->peds.setExitVehicle(*p, delay, true)) return false;
    }
    return true;
}
void Vehicle::GetSeatPositionWorldSpace(int seat, int32_t out[3]) const {   // Vehicle::GetSeatPositionWorldSpace
    const auto* c = get();
    if (!c || seat < 0 || seat >= 4) { out[0] = out[1] = out[2] = 0; return; }
    int32_t local[3];
    c->seatOffset(seat, local);
    c->localToWorld(local, out);
}
void Vehicle::CanFallOffBike(bool on) const { auto* c = get(); if (c && c->isBike()) c->canFallOff = on; }   // Vehicle::CanFallOffBike
void Vehicle::CanFallOffVehicle(bool on) const { if (auto* c = get()) c->canFallOff = on; }                  // Vehicle::CanFallOffVehicle

// ---- orders ---------------------------------------------------------------------------------------------------------
bool Vehicle::takesOrders() const { const auto* c = get(); return c && c->seatUser[0] > 0; }

bool Vehicle::SetGoTo(const int32_t point[3], bool keepGoing, bool sensible, uint32_t flags, int32_t distance, int32_t factor) const {
    if (!takesOrders()) return false;
    g_->newCarGoTo(*get()).setGoTo(point, flags, keepGoing, sensible, distance, factor);
    return true;
}
bool Vehicle::SetGoTo(const Vehicle& mover, bool keepGoing, bool sensible, uint32_t flags, int32_t distance, int32_t factor) const {
    if (!takesOrders()) return false;
    g_->newCarGoTo(*get()).setGoToEntity(mover.uid_, flags, keepGoing, sensible, distance, factor);
    return true;
}
bool Vehicle::SetGoTo(const Vehicle& mover, const int32_t offset[3], bool keepGoing, bool sensible, uint32_t flags, int32_t distance, int32_t factor) const {
    if (!takesOrders()) return false;
    g_->newCarGoTo(*get()).setGoToEntity(mover.uid_, flags, keepGoing, sensible, distance, factor, offset);
    return true;
}
bool Vehicle::SetWandering(uint32_t flags, int32_t factor) const {
    return takesOrders() && g_->setCarWandering(*get(), flags, factor, get()->scriptSpeed);
}
bool Vehicle::SetStop(bool now) const {   // Vehicle::SetStop: the car is stopped even with nobody to hold it there
    auto* c = get();
    if (!c) return false;
    if (!takesOrders()) {
        if (now) c->deadStop();
        return false;
    }
    g_->traffic.forget(uid_);
    g_->scriptCarControls.erase(uid_);
    g_->setStop(*c, now);
    return true;
}
bool Vehicle::SetTempAction(DirectVehicleControl::Action action, int frames) const {   // Vehicle::SetTempAction: over the order it has
    if (!takesOrders()) return false;
    g_->setTempAction(*get(), action, (uint32_t)frames);
    return true;
}
void Vehicle::ClearAllOrders() const {   // Vehicle::ClearAllOrders: then idle
    const auto* c = get();
    if (!c) return;
    g_->traffic.forget(uid_);
    g_->clearCarOrders(*c);
}

// ---- WorldImpl ------------------------------------------------------------------------------------------------------
// WorldImpl::CreateVehicle, cPopulationManager::CreateMissionCar: a full pool gives up one of the traffic's vehicles, a cop's
// if need be. Not ported: cVehicle::SetVehiclePedType's +0x964 for a vehicle nobody drives yet (the port reads the driver's
// type). Not ported: cProcessManager::HasVehiclesToCleanUp (its answer is dropped)
Vehicle CreateVehicle(Game& g, const VehicleType& type, int, int) {
    if (!type.loaded()) return {};
    if ((int)g.cars.size() >= GamePool_Count(GamePool::Vehicle) && !g.forceFreeVehicle(true)) return {};
    int32_t at[3];
    g.focus(at);
    const int i = g.spawnCar(type.Id(), at, 0);
    if (i < 0) return {};
    Vehicle made(g, g.cars[i]);
    made.SetPosition(at);
    return made;
}

// WorldImpl::CreatePedInVehicle: cVehicle::NeedToBeMaleDriver (a bike or an open top) makes it a man; no seat, no ped
uint32_t CreatePedInVehicle(Game& g, int pedType, const Vehicle& vehicle, int seat, int subType) {
    ::Vehicle* c = vehicle.get();
    if (!c || (seat == -1 && !vehicle.HasFreeSeat()) || seat == 4) return 0;
    int32_t at[3];
    g.focus(at);
    const uint32_t uid = g.peds.createMissionPed(g, pedType, at, subType);
    Pedestrians::Ped* p = uid ? g.peds.find(uid) : nullptr;
    if (!p) return 0;
    if (c->isBike() || c->openTop()) g.peds.setMale(*p, true);
    if (g.peds.warpIntoVehicle(g, *p, *c, seat)) return uid;
    g.peds.removeMissionPed(g, uid);
    return 0;
}

}   // namespace script
