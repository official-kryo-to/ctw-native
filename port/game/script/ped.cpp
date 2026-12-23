// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The script's handles on peds (ped.h), over the port's Pedestrians.
#include "ped.h"
#include "../sound.h"
#include "../game.h"
#include "../weapons.h"
#include <algorithm>
#include <cmath>

namespace script {

using Target = Pedestrians::Target;

namespace {
const ::Vehicle* vehicleOf(const Game& g, uint32_t uid) {
    for (const ::Vehicle& car : g.cars) if (car.uid == uid) return &car;
    return nullptr;
}
int32_t less(int32_t a, int32_t b) { return (int32_t)((uint32_t)a - (uint32_t)b); }
}  // namespace

// ---- Entity -------------------------------------------------------------------------------------------------------------
Entity::Entity(Game& game, Target target) : game_(&game), target_(target) {
    if (Pedestrians::Ped* p = IsPed() ? game.peds.find(target.uid) : nullptr) game.peds.reference(*p);
}

Entity::Entity(const Entity& other) : game_(other.game_), target_(other.target_) {
    if (Pedestrians::Ped* p = IsPed() ? game_->peds.find(target_.uid) : nullptr) game_->peds.reference(*p);
}

// Entity::operator=: nothing for an empty handle on the right (this one keeps what it has); else the new reference is taken
// before the old one goes.
Entity& Entity::operator=(const Entity& other) {
    if (other.target_.kind == Target::None) return *this;
    Game* const game = other.game_;
    const Target target = other.target_;
    if (Pedestrians::Ped* p = target.kind == Target::OfPed ? game->peds.find(target.uid) : nullptr) game->peds.reference(*p);
    drop();
    game_ = game;
    target_ = target;
    return *this;
}

Entity::~Entity() { drop(); }

void Entity::drop() {
    if (IsPed()) game_->peds.dereference(*game_, target_.uid);
    target_ = {};
}

bool Entity::IsValid() const { return forward() != nullptr; }

bool Entity::IsAlive() const {
    switch (target_.kind) {
        case Target::OfPlayer: return !game_->player.dead;
        case Target::OfPed: { const auto* p = game_->peds.find(target_.uid); return p && !p->body.dead; }
        case Target::OfVehicle: { const ::Vehicle* car = vehicleOf(*game_, target_.uid); return car && !car->dead(); }
        default: return false;
    }
}

bool Entity::GetPosition(int32_t out[3]) const {
    return target_.kind != Target::None && game_->peds.targetPos(*game_, target_, out);
}

const int16_t* Entity::forward() const {
    if (IsPlayer()) {
        const int car = game_->playerCar;
        return car >= 0 && car < (int)game_->cars.size() ? game_->cars[car].fwd : game_->player.fwd;
    }
    if (IsPed()) {
        const Pedestrians::Ped* p = game_->peds.find(target_.uid);
        return p ? p->body.fwd : nullptr;
    }
    const ::Vehicle* car = IsVehicle() ? vehicleOf(*game_, target_.uid) : nullptr;
    return car ? car->fwd : nullptr;
}

bool Entity::GetOffsetInWorldCoords(const int32_t offset[3], int32_t out[3]) const {
    int32_t at[3];
    const int16_t* f = forward();
    if (!f || !GetPosition(at)) return false;
    int32_t right[3] = {f[1], -f[0], 0}, up[3] = {0, 0, 0x1000};   // a ped stands upright
    if (const ::Vehicle* car = IsVehicle() ? vehicleOf(*game_, target_.uid) : nullptr)
        for (int k = 0; k < 3; ++k) { right[k] = car->right[k]; up[k] = car->up[k]; }
    for (int k = 0; k < 3; ++k)
        out[k] = (int32_t)((uint32_t)at[k] + (uint32_t)(((int64_t)offset[0] * right[k]) >> 12) +
                           (uint32_t)(((int64_t)offset[1] * f[k]) >> 12) + (uint32_t)(((int64_t)offset[2] * up[k]) >> 12));
    return true;
}

// Entity::IsOnScreen: cEntity +0x77 bit 1, the camera sees its sphere (Pedestrians::pedAvoidance has the same test).
bool Entity::IsOnScreen() const {
    int32_t at[3];
    if (!GetPosition(at)) return false;
    int32_t radius = 0x2000;
    if (const ::Vehicle* car = IsVehicle() ? vehicleOf(*game_, target_.uid) : nullptr) radius = car->boundRadius();
    else at[2] = (int32_t)((uint32_t)at[2] + 0x1000);
    return game_->view.canSee(at, radius);
}

// ---- SimpleMover --------------------------------------------------------------------------------------------------------
SimpleMover SimpleMover::OfPlayer(Game& game) { return SimpleMover(game, Target{Target::OfPlayer, 0}); }
SimpleMover SimpleMover::OfVehicle(Game& game, uint32_t uid) { return SimpleMover(game, Target{Target::OfVehicle, uid}); }

int SimpleMover::GetHeading() const {
    const int16_t* f = forward();
    if (!f) return 0;
    const int heading = (int16_t)-(int16_t)std::clamp((int)(atan2f((float)-f[0], (float)f[1]) * 10430.f), -0x8000, 0x7FFF);
    return (int)((((uint32_t)heading >> 1 & 0x7FFF) * 0x2D03) >> 20);
}

bool SimpleMover::GetForward(int32_t out[3]) const {
    const int16_t* f = forward();
    if (f) std::copy(f, f + 3, out);
    return f != nullptr;
}

bool SimpleMover::GetRight(int32_t out[3]) const {
    const int16_t* f = forward();
    if (!f) return false;
    if (const ::Vehicle* car = IsVehicle() ? vehicleOf(*game_, target_.uid) : nullptr) std::copy(car->right, car->right + 3, out);
    else { out[0] = f[1]; out[1] = -f[0]; out[2] = 0; }
    return true;
}

bool SimpleMover::GetVelocity(int32_t out[3]) const {
    const int32_t* v = nullptr;
    if (IsPlayer()) v = game_->player.vel;
    else if (IsPed()) { if (const Pedestrians::Ped* p = game_->peds.find(target_.uid)) v = p->body.vel; }
    else if (IsVehicle()) { if (const ::Vehicle* car = vehicleOf(*game_, target_.uid)) v = car->vel; }
    if (v) std::copy(v, v + 3, out);
    return v != nullptr;
}

// Ped::IsStanding: cPed +0x348 bit 5, on foot, and not in the water (cEntity +0x64 bit 1). (The player's bit is read from
// what he does now: the port has no cPed::Process of its own for him.)
bool SimpleMover::IsStanding() const {
    if (IsPlayer()) return game_->playerCar < 0 && !game_->player.dead && !game_->player.reacting() && !game_->player.inWater;
    const Pedestrians::Ped* p = IsPed() ? game_->peds.find(target_.uid) : nullptr;
    return p && p->handles.standing && !p->vehicle && !p->body.inWater;
}

bool SimpleMover::InVehicle() const {
    if (IsPlayer()) return game_->playerCar >= 0;
    const Pedestrians::Ped* p = IsPed() ? game_->peds.find(target_.uid) : nullptr;
    return p && p->vehicle;
}

// ---- Ped ----------------------------------------------------------------------------------------------------------------
Ped CreatePed(Game& game, int type) {
    int32_t at[3];
    game.focus(at);
    return Ped::Of(game, game.peds.createMissionPed(game, type, at));
}

Ped Ped::Of(Game& game, uint32_t uid) { return game.peds.find(uid) ? Ped(game, Target{Target::OfPed, uid}) : Ped(); }

Pedestrians::Ped* Ped::AsPed() const { return IsPed() ? game_->peds.find(target_.uid) : nullptr; }

bool Entity::Release() {
    Pedestrians::Ped* p = IsPed() ? game_->peds.find(target_.uid) : nullptr;
    const bool last = p && p->handles.references == 1;
    if (last) p->handles.random = true;   // cEntity::SetRandom(true)
    drop();
    return last;
}

// Entity::Delete: the ped goes with its last handle.
// Not ported: Entity::Delete(true), a Release with a cFadeEntity (the port's peds have no fade): `fade` releases alone.
void Ped::Delete(bool fade) {
    if (fade) { Release(); return; }
    if (Pedestrians::Ped* p = AsPed()) p->handles.random = false;
    drop();
}

void Ped::WhenDead(const CallBack& callback) const {   // cEntity::WhenDead: of the highest priority; none for the dead
    Pedestrians::Ped* p = AsPed();
    if (!p || p->body.dead) return;
    CallBack cb = callback;
    cb.priority = 3;
    p->handles.whenDead.add(cb);
}

void Ped::WhenDamaged(const CallBack& callback) const {   // cEntity::WhenDamaged
    Pedestrians::Ped* p = AsPed();
    if (!p) return;
    CallBack cb = callback;
    cb.priority = 1;
    p->handles.whenDamaged.add(cb);
}

void Ped::WhenEntersVehicle(const CallBack& callback) const {   // cPed::WhenEntersVehicle
    if (Pedestrians::Ped* p = AsPed()) p->handles.whenEntersVehicle.add(callback);
}

void Ped::WhenOutOfAmmo(const CallBack& callback) const {   // cPed::WhenOutOfAmmo
    if (Pedestrians::Ped* p = AsPed()) p->handles.whenOutOfAmmo.add(callback);
}

void Ped::WhenSetOnFire(const CallBack& callback) const {
    if (Pedestrians::Ped* p = AsPed()) p->handles.whenSetOnFire.add(callback);
}

void Ped::WhenStanding(const CallBack& callback) const {
    if (Pedestrians::Ped* p = AsPed()) p->handles.whenStanding.add(callback);
}

void Ped::WhenCollisionImminent(const CallBack& callback) const {
    if (Pedestrians::Ped* p = AsPed()) p->handles.whenCollisionImminent.add(callback);
}

void Ped::WhenExplosionImminent(const CallBack& callback) const {
    if (Pedestrians::Ped* p = AsPed()) p->handles.whenExplosionImminent.add(callback);
}

Entity Ped::GetLastDamageBy() const {   // cEntity::LastDamagedBy: a weak pointer, empty once the damager is gone
    const Pedestrians::Ped* p = AsPed();
    if (!p || p->handles.damagedBy.kind == Target::None) return {};
    int32_t at[3];
    return game_->peds.targetPos(*game_, p->handles.damagedBy, at) ? Entity(*game_, p->handles.damagedBy) : Entity();
}

int Ped::GetLastDamageType() const { const auto* p = AsPed(); return p ? p->handles.damageType : 0; }

void Ped::SetTargetable(bool on) const {
    if (Pedestrians::Ped* p = AsPed()) p->proofs = on ? (uint16_t)(p->proofs & ~0x100) : (uint16_t)(p->proofs | 0x100);
}
bool Ped::IsTargetable() const { const auto* p = AsPed(); return p && !(p->proofs & 0x100); }

void Ped::SetTargetPriority(int priority) const {
    if (Pedestrians::Ped* p = AsPed()) p->handles.targetPriority = (uint8_t)priority;
}

void Ped::SetPlayerDamageStatus(int status) const {
    Pedestrians::Ped* p = AsPed();
    if (!p || (unsigned)status > 2) return;
    p->proofs = (uint16_t)((p->proofs & ~0x30) | (status == 1 ? 0x10 : status == 2 ? 0x20 : 0));
}

void Ped::SetProofs(bool a1, bool a2, bool a3, bool a4, bool a5, bool a6, bool a7, bool a8, bool a9) const {
    if (Pedestrians::Ped* p = AsPed()) game_->peds.setProofs(*p, a1, a2, a3, a4, a5, a6, a7, a8, a9);
}

bool Ped::TurnTo(const int32_t point[3]) const {   // Entity::TurnTo: at once
    Pedestrians::Ped* p = AsPed();
    if (!p) return false;
    const float away = (float)less(p->body.pos[0], point[0]), ahead = (float)less(point[1], p->body.pos[1]);
    p->body.setHeading((int16_t)-(int16_t)std::clamp((int)(atan2f(away, ahead) * 10430.f), -0x8000, 0x7FFF));
    std::copy(p->body.fwd, p->body.fwd + 3, p->body.fireDir);
    return true;
}

bool Ped::TurnTo(const Entity& entity) const {
    int32_t at[3];
    return entity.GetPosition(at) && TurnTo(at);
}

bool Ped::IsInWater() const { const auto* p = AsPed(); return p && p->body.inWater; }

// Ped::SetPosition: its vehicle is moved as it stands (cPhysical::SetPos), or the ped, which stops there.
// (cWorld::IsPositionSafe is asked and its answer not read.)
bool Ped::SetPosition(const int32_t pos[3], bool) const {
    Pedestrians::Ped* p = AsPed();
    if (!p) return false;
    for (::Vehicle& car : game_->cars) {
        if (!p->vehicle || car.uid != p->vehicle) continue;
        float q[4];
        int32_t v[3], spin[3];
        car.orientation(q);
        std::copy(car.vel, car.vel + 3, v);
        std::copy(car.angVel, car.angVel + 3, spin);
        car.setPose(pos, q, v);
        std::copy(spin, spin + 3, car.angVel);
        return true;
    }
    std::copy(pos, pos + 3, p->body.pos);
    std::fill(p->body.vel, p->body.vel + 3, 0);   // cSimpleMover::DeadStop
    return true;
}

bool Ped::WarpToPosition(const int32_t pos[3], bool, bool b) const {
    Pedestrians::Ped* p = AsPed();
    if (!p) return false;
    game_->peds.leaveVehicle(*game_, *p);
    return SetPosition(pos, b);
}

// Not ported: Ped::SetHeading on a ped in a vehicle, which turns the vehicle (cPhysical::SetHeading): it is refused.
bool Ped::SetHeading(int degrees) const {
    Pedestrians::Ped* p = AsPed();
    if (!p || p->vehicle) return false;
    p->body.setHeading((int16_t)((uint32_t)degrees * 0xB6u));
    std::copy(p->body.fwd, p->body.fwd + 3, p->body.fireDir);   // +0x32A
    return true;
}

bool Ped::WarpIntoVehicle(uint32_t vehicle, int seat, bool) const {
    Pedestrians::Ped* p = AsPed();
    if (!p) return false;
    for (::Vehicle& car : game_->cars) if (car.uid == vehicle) return game_->peds.warpIntoVehicle(*game_, *p, car, seat);
    return false;
}

uint32_t Ped::GetVehicle() const { const auto* p = AsPed(); return p ? p->vehicle : 0; }
int Ped::GetPedType() const { const auto* p = AsPed(); return p ? p->type : 0; }
int Ped::GetPedSubType() const { const auto* p = AsPed(); return p ? p->subtype : 0; }
bool Ped::IsMale() const { const auto* p = AsPed(); return p && p->body.bodySet != 0; }
void Ped::SetMale(bool male) const { if (auto* p = AsPed()) game_->peds.setMale(*p, male); }
void Ped::SetColour(int upper, int legs) const { if (auto* p = AsPed()) game_->peds.setColour(*p, upper, legs); }
int Ped::GetHealth() const { const auto* p = AsPed(); return p ? p->body.health : 0; }

void Ped::SetHealth(int health) const {   // cPed::SetHealth; none left is cPed::SetDead
    Pedestrians::Ped* p = AsPed();
    if (!p) return;
    const bool was = p->body.dead;
    p->body.setHealth((unsigned)health);
    if (was || !p->body.dead) return;
    p->deadFrames = 0;
    p->rollFrames = -1;
    TheSound().pedDeath(p->body.pos, p->male, false);
    Pedestrians::signalDeath(*p);
}

void Ped::SetDamageTakenMultiplier(int percent) const {
    if (Pedestrians::Ped* p = AsPed()) p->body.setDamagePercentScale((unsigned)percent);
}
int Ped::GetDamageTakenMultiplier() const { const auto* p = AsPed(); return p ? (int)p->body.damagePercentScale() : 0; }
void Ped::CarriesMoney(uint8_t tier) const { if (auto* p = AsPed()) p->moneyTier = tier & 3; }
void Ped::SetDropMoney(bool drop) const { if (auto* p = AsPed()) p->dropMoney = drop; }
void Ped::SetDropWeapons(bool drop) const { if (auto* p = AsPed()) p->dropWeapon = drop; }

// Ped::ClearThreats: cPed::ClearAllEnemies.
// (cAITaskHub::UpdateAmbientMonitor, which it asks for, watches for the enemies of the lists: the port has none.)
void Ped::ClearThreats() const {
    if (Pedestrians::Ped* p = AsPed()) { game_->peds.ownThreats(*p); p->enemies.fill(0); }
}
void Ped::ClearFriends() const {
    if (Pedestrians::Ped* p = AsPed()) { game_->peds.ownThreats(*p); p->friends.fill(0); }
}
void Ped::AddThreat(int type) const { if (auto* p = AsPed()) game_->peds.antagonise(*p, type); }
bool Ped::HasSpottedEntity(const Entity& entity) const {
    const Pedestrians::Ped* p = AsPed();
    return p && entity.IsValid() && game_->peds.hasSpotted(*game_, *p, entity.target());
}
bool Ped::IsOnFire() const { return AsPed() && Fires_PedOnFire(*game_, target_.uid); }
void Ped::AddFriend(int type) const { if (auto* p = AsPed()) game_->peds.befriend(*p, type, -1); }
void Ped::AddFriend(int type, int subtype) const {
    Pedestrians::Ped* p = AsPed();
    if (p && subtype >= 0) game_->peds.befriend(*p, type, subtype);
}

// ---- its weapons --------------------------------------------------------------------------------------------------------
namespace {
WeaponManager* weapons(const Ped& ped) { const auto* p = ped.AsPed(); return p ? p->script.weapons.get() : nullptr; }
const Weapon* weaponAt(const Ped& ped, uint8_t slot) {
    const WeaponManager* m = weapons(ped);
    return !m ? nullptr : slot == 0xC ? m->current() : m->inSlot(slot);
}
}  // namespace

bool Ped::GiveWeapon(int type, int ammo, bool replace) const {
    Pedestrians::Ped* p = AsPed();
    return p && game_->peds.giveWeapon(*p, type, ammo, replace);
}
void Ped::RemoveAllWeapons() const { if (WeaponManager* m = weapons(*this)) m->clearAllWeapons(); }
void Ped::RemoveWeaponInSlot(uint8_t slot) const { if (WeaponManager* m = weapons(*this)) m->clearSlot(slot, true); }
void Ped::UseWeaponInSlot(uint8_t slot) const {
    if (WeaponManager* m = weapons(*this)) { const Weapon* w = m->inSlot(slot); m->setUse(w ? w->type : 0, false); }
}
int Ped::GetCurrentWeaponSlot() const {
    const Weapon* w = weaponAt(*this, 0xC);
    return w ? Weapons_Info(w->type).slot : 0xC;
}
int Ped::GetWeapon(uint8_t slot) const { const Weapon* w = weaponAt(*this, slot); return w ? w->type : 0x1D; }
int Ped::GetAmmo(uint8_t slot) const { const Weapon* w = weaponAt(*this, slot); return w ? w->ammoCount() : 0; }
void Ped::SetAccuracy(int spread) const { if (WeaponManager* m = weapons(*this)) m->accuracyExtra = (int16_t)spread; }
void Ped::SetFireChance(int percent) const { if (auto* p = AsPed()) game_->peds.setFireChance(*p, (unsigned)percent); }

void Ped::SetBurstTime(int shots) const {   // +0x363, and a burst that is running is cut to it
    Pedestrians::Ped* p = AsPed();
    if (!p) return;
    p->script.fire.burstLength = (uint8_t)shots;
    if (p->script.fire.burst > (uint8_t)shots) p->script.fire.burst = (uint8_t)shots;
}

void Ped::SetWeaponRangeOverride(unsigned units) const { if (auto* p = AsPed()) p->script.rangeOverride = (uint8_t)units; }
void Ped::ClearWeaponRangeOverride() const { if (auto* p = AsPed()) p->script.rangeOverride = 0; }

// ---- its orders ---------------------------------------------------------------------------------------------------------
// The flags are the task's: 0x20000000 has iAITask::ProcessSubTask ask for a run (Pedestrians::scriptStep), 0x400000 and
// 0x800000 leave out the detours for a blocked shot and for being stuck, and 0x40000000 has him stay at the point
// (Pedestrians::onFootGoto).
// Not ported: Ped::SetGoTo's flags 0x1000000 and 0x2000000 (the jumps over what is in the way: the port's peds have no such
// animation, they go round it), and any other flag than these (iAITask's blocked and slice branches): one is refused.
bool Ped::SetGoTo(const int32_t point[3], uint32_t flags) const {
    Pedestrians::Ped* p = AsPed();
    if (!p || (flags & ~0x63C0041Bu)) return false;
    p->script.reactiveAttack = false;
    game_->peds.setGoTo(*p, point);
    p->script.pending.flags = flags | 0x41B;
    return true;
}
bool Ped::SetGoTo(const SimpleMover& target, uint32_t flags) const {
    Pedestrians::Ped* p = AsPed();
    if (!p || (flags & ~0x41Bu) || !target.IsValid()) return false;
    game_->peds.setGoTo(*p, target.target());
    return true;
}

bool Ped::SetFlee(const SimpleMover& from, uint32_t flags) const {
    Pedestrians::Ped* p = AsPed();
    if (!p || !from.IsValid()) return false;
    game_->peds.setFlee(*game_, *p, from.target(), flags);
    return true;
}

// Not ported: Ped::SetKill and Ped::SetKillStrafe on a vehicle (cKill's target is a ped or the player; takesKill has the flags)
bool Ped::SetKill(const SimpleMover& target, uint32_t flags) const {
    Pedestrians::Ped* p = AsPed();
    if (!p) return false;
    if (target.IsPlayer() ? !game_->peds.setKillPlayer(*p, flags)
                          : !target.IsPed() || !game_->peds.setKill(*p, target.uid(), flags)) return false;
    p->script.reactiveAttack = false;
    return true;
}

bool Ped::SetKillStrafe(const SimpleMover& target, const int32_t point[3], uint32_t flags) const {
    Pedestrians::Ped* p = AsPed();
    if (!p || !(target.IsPlayer() || target.IsPed())) return false;
    if (!game_->peds.setKillStrafe(*p, target.IsPlayer() ? Pedestrians::kPlayerTarget : target.uid(), point, flags)) return false;
    p->script.reactiveAttack = false;
    return true;
}

bool Ped::SetIdle(uint32_t, bool stop) const {
    Pedestrians::Ped* p = AsPed();
    if (!p) return false;
    game_->peds.setIdle(*p, stop);
    return true;
}

bool Ped::SetIdle(PedIdle kind, int frames) const {
    Pedestrians::Ped* p = AsPed();
    if (!p) return false;
    game_->peds.setIdle(*p, (int)kind, frames);
    return true;
}

void Ped::SetConstraintArea(const Area& area) const {
    if (Pedestrians::Ped* p = AsPed()) p->script.constraint = area.place();   // cPed::SetConstraint
}

void Ped::ClearConstraintArea() const {
    if (Pedestrians::Ped* p = AsPed()) p->script.constraint.reset();
}

bool Ped::SetCrouching(bool on) const {
    Pedestrians::Ped* p = AsPed();
    if (!p) return false;
    game_->peds.setCrouching(*p, on);
    return true;
}

bool Ped::SetPlayAnim(int legs, int upper, bool hold) const {
    Pedestrians::Ped* p = AsPed();
    return p && game_->peds.setPlayAnim(*p, legs, upper, hold);
}

bool Ped::SetStopAnim() const {
    Pedestrians::Ped* p = AsPed();
    if (!p) return false;
    game_->peds.setStopAnim(*p);
    return true;
}

bool Ped::SetEnterVehicle(uint32_t vehicle, int seat, bool run, bool a, bool mayJack, bool overPlayer) const {
    Pedestrians::Ped* p = AsPed();
    if (!p) return false;
    for (::Vehicle& car : game_->cars)
        if (car.uid == vehicle) return game_->peds.setEnterVehicle(*game_, *p, car, seat, run, a, mayJack, overPlayer);
    return false;
}

bool Ped::SetExitVehicle(bool delay, bool, bool closeDoor) const {
    Pedestrians::Ped* p = AsPed();
    if (!p || !game_->peds.setExitVehicle(*p, delay, closeDoor)) return false;
    p->script.reactiveAttack = false;
    return true;
}

bool Ped::SetDive(const int32_t direction[3], uint32_t flags) const {   // (a dive out of a vehicle goes the seat's way out)
    Pedestrians::Ped* p = AsPed();
    if (!p) return false;
    if (p->vehicle) return game_->peds.setDive(*p, flags);
    game_->peds.setDive(*p, direction);
    return true;
}

bool Ped::SetLookAround(int range, uint32_t flags, int time) const {
    Pedestrians::Ped* p = AsPed();
    return p && game_->peds.setLookAround(*p, range, flags, time);
}

bool Ped::ClearAllOrders() const { auto* p = AsPed(); return p && game_->peds.clearAllOrders(*p); }

void Ped::SetRunning(bool on) const {   // +0x35B is 3, or 0 when it was 3
    Pedestrians::Ped* p = AsPed();
    if (!p) return;
    if (on) p->script.moveRate = 3;
    else if (p->script.moveRate == 3) p->script.moveRate = 0;
}
void Ped::SetWalking(bool on) const { if (auto* p = AsPed()) game_->peds.setWalking(*p, on); }

}  // namespace script
