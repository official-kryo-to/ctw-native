// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// The script's handles on the world's entities (Entity, SimpleMover, Ped), with the original's method names, so that a
// mission's routine can be written from its listing line by line. A handle names an entity by its uid: it is valid while
// the entity exists. A handle on a ped counts as a reference (cEntity +0x38): a ped a script holds is not taken away for
// being far off, and when the last handle goes (destroyed, assigned over, Release or Delete) the ped is destroyed, or
// after Release is one of the population's again.
//
// Mission peds: `script::Ped p = script::CreatePed(game, type);`. The player and the vehicles are SimpleMovers here only
// as something to aim an order at: SimpleMover::OfPlayer(game), SimpleMover::OfVehicle(game, uid).
//
// A method called on a handle that is not valid does nothing and returns false, 0 or an empty handle (the original's
// would read a null entity). Left out, as the port lacks what they need: Ped::RemoveThreat and WhenAcquiresTarget (the AI
// sensor cone and cAmbientMonitor), Ped::SetJackVehicle (cNewGetInVehicle on a seat in use), Ped::SetGoTo with an offset,
// Entity::Attach and Detach on a ped, Entity::Set (the ped's collision
// flags), and the callbacks other than those below. (A handle is also an EntityRef: area.h's WhenEnters and
// the others of a place or a vicinity, and HUDImpl::AddBlip, take it as it is.)
#pragma once
#include "../events.h"
#include "../peds.h"
#include "area.h"
#include <cstdint>

class Game;

namespace script {

class Entity {
public:
    Entity() = default;
    Entity(const Entity& other);
    Entity& operator=(const Entity& other);
    ~Entity();
    bool operator==(const Entity& other) const { return target_ == other.target_; }
    bool operator!=(const Entity& other) const { return !(*this == other); }

    bool IsValid() const;
    bool IsAlive() const;
    bool GetPosition(int32_t out[3]) const;
    // the point (x to the right, y ahead, z up) from the entity, in the world
    bool GetOffsetInWorldCoords(const int32_t offset[3], int32_t out[3]) const;
    bool IsOnScreen() const;
    bool Release();   // the last handle's on a ped: the ped is the population's. True when it was the last

    operator EntityRef() const {
        return IsPed() ? EntityRef::ped(uid()) : IsVehicle() ? EntityRef::vehicle(uid()) : IsPlayer() ? EntityRef::player() : EntityRef{};
    }
    // for the port's own calls and an order's target
    const Pedestrians::Target& target() const { return target_; }
    uint32_t uid() const { return target_.uid; }
    bool IsPed() const { return target_.kind == Pedestrians::Target::OfPed; }
    bool IsVehicle() const { return target_.kind == Pedestrians::Target::OfVehicle; }
    bool IsPlayer() const { return target_.kind == Pedestrians::Target::OfPlayer; }

protected:
    Entity(Game& game, Pedestrians::Target target);
    void drop();
    const int16_t* forward() const;   // its forward vector, nullptr when it is gone
    Game* game_ = nullptr;
    Pedestrians::Target target_;
    friend class Ped;
};

class SimpleMover : public Entity {
public:
    SimpleMover() = default;
    explicit SimpleMover(const Entity& entity) : Entity(entity) {}
    static SimpleMover OfPlayer(Game& game);
    static SimpleMover OfVehicle(Game& game, uint32_t uid);
    int GetHeading() const;   // degrees
    bool GetForward(int32_t out[3]) const;
    bool GetRight(int32_t out[3]) const;
    bool GetVelocity(int32_t out[3]) const;
    // Ped's, here because the player is a SimpleMover
    bool IsStanding() const;    // on foot, out of the water and no hit, fall or roll has him
    bool InVehicle() const;     // Ped::GetVehicle's is a valid one

protected:
    using Entity::Entity;
};

enum PedIdle : int {};   // ePedIdle: cIdle's kinds (3 fidgets all the time, 4 now and then)

class Ped : public SimpleMover {
public:
    Ped() = default;
    static Ped Of(Game& game, uint32_t uid);   // a handle on a ped the port made (Pedestrians::createMissionPed)
    Pedestrians::Ped* AsPed() const;           // Entity::AsPed

    // Entity's, as the port has them for peds
    void Delete(bool fade = false);
    void WhenDead(const CallBack& callback) const;
    void WhenDamaged(const CallBack& callback) const;
    void WhenEntersVehicle(const CallBack& callback) const;   // by his own way in, not by a warp
    void WhenOutOfAmmo(const CallBack& callback) const;       // each time he fires and the weapon has none left
    void WhenSetOnFire(const CallBack& callback) const;
    void WhenStanding(const CallBack& callback) const;        // on his feet again after a hit, a fall or a roll
    void WhenCollisionImminent(const CallBack& callback) const;   // a vehicle at speed is about to hit him: each frame of it
    void WhenExplosionImminent(const CallBack& callback) const;   // a grenade or its like is near its end, anywhere
    Entity GetLastDamageBy() const;
    int GetLastDamageType() const;
    void SetTargetable(bool on) const;
    bool IsTargetable() const;
    void SetTargetPriority(int priority) const;
    void SetPlayerDamageStatus(int status) const;   // 0 anyone, 1 only the player hurts it, 2 the player does not
    void SetProofs(bool a1, bool a2, bool a3, bool a4, bool a5, bool a6, bool a7, bool a8, bool a9) const;
    bool TurnTo(const Entity& entity) const;
    bool TurnTo(const int32_t point[3]) const;
    bool IsInWater() const;

    // where it is
    bool SetPosition(const int32_t pos[3], bool safe = true) const;
    bool WarpToPosition(const int32_t pos[3], bool a, bool b) const;
    bool SetHeading(int degrees) const;
    bool WarpIntoVehicle(uint32_t vehicle, int seat, bool a = false) const;   // the vehicle's uid; seat -1: the first free
    uint32_t GetVehicle() const;                                             // its uid, 0 on foot

    // what it is
    int GetPedType() const;
    int GetPedSubType() const;
    bool IsMale() const;
    void SetMale(bool male) const;
    void SetColour(int upper, int legs) const;
    int GetHealth() const;
    void SetHealth(int health) const;
    void SetDamageTakenMultiplier(int percent) const;
    int GetDamageTakenMultiplier() const;
    void CarriesMoney(uint8_t tier) const;
    void SetDropMoney(bool drop) const;
    void SetDropWeapons(bool drop) const;
    void ClearThreats() const;
    void AddThreat(int type) const;
    bool HasSpottedEntity(const Entity& entity) const;   // within his weapon's range and his view, whatever stands between
    bool IsOnFire() const;
    void ClearFriends() const;
    void AddFriend(int type) const;
    void AddFriend(int type, int subtype) const;

    // its weapons: slots 0 to 10, or 0xC for the one in use
    bool GiveWeapon(int type, int ammo, bool replace) const;
    void RemoveAllWeapons() const;
    void RemoveWeaponInSlot(uint8_t slot) const;
    void UseWeaponInSlot(uint8_t slot) const;
    int GetCurrentWeaponSlot() const;       // 0xC: none
    int GetWeapon(uint8_t slot) const;      // 0x1D: none
    int GetAmmo(uint8_t slot) const;        // -1: a weapon that uses none
    void SetAccuracy(int spread) const;
    void SetFireChance(int percent) const;
    void SetBurstTime(int shots) const;
    void SetWeaponRangeOverride(unsigned units) const;
    void ClearWeaponRangeOverride() const;

    // its orders: each takes the place of the one before. True when it is taken
    bool SetGoTo(const int32_t point[3], uint32_t flags) const;
    bool SetGoTo(const SimpleMover& target, uint32_t flags) const;
    bool SetFlee(const SimpleMover& from, uint32_t flags) const;
    bool SetKill(const SimpleMover& target, uint32_t flags) const;
    bool SetKillStrafe(const SimpleMover& target, const int32_t point[3], uint32_t flags) const;   // to the point first
    bool SetIdle(uint32_t flags, bool stop) const;
    bool SetIdle(PedIdle kind, int frames) const;     // 0 frames: until another order
    bool SetCrouching(bool on) const;
    // The generic animations for his legs and his upper body, over his orders. They stay on their last frame with `hold`,
    // and one that is no one-shot goes round: until SetStopAnim
    bool SetPlayAnim(int legs, int upper, bool hold) const;
    bool SetStopAnim() const;
    // The vehicle's uid; seat -1: the driver's or the nearest that is free, -2: the first free one. mayJack: a seat in use will
    // do for the plan (the port gets nobody out of it: the order then ends at the door); overPlayer: the player in it too
    bool SetEnterVehicle(uint32_t vehicle, int seat, bool run, bool a, bool mayJack, bool overPlayer) const;
    bool SetExitVehicle(bool delay, bool a, bool closeDoor) const;
    bool SetDive(const int32_t direction[3], uint32_t flags) const;   // out of a moving vehicle; on foot a roll that way
    bool SetLookAround(int range, uint32_t flags, int time) const;
    bool ClearAllOrders() const;
    void SetRunning(bool on) const;
    void SetWalking(bool on) const;
    // The area his ways on foot keep him in, to a goto's point or after somebody he is to kill; the handle may go
    void SetConstraintArea(const Area& area) const;
    void ClearConstraintArea() const;

private:
    using SimpleMover::SimpleMover;
};

// WorldImpl::CreatePed(type, player): at the player, until the script puts it somewhere
Ped CreatePed(Game& game, int type);

}  // namespace script
