// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// What a mission's script holds of a vehicle: the original's handle classes VehicleType and Vehicle (an Entity, a
// SimpleMover and a Physical too: their methods are here), with the original's method names and argument order.
//
// A Vehicle is a counted reference to one of Game::cars by its uid: IsValid is false once that car is gone, and a call on an
// invalid handle does nothing and answers 0 or false (the original's calls would reach its dummy entity). While a handle
// is on a car the car stays in the world. The last handle to go either lets it join the traffic's cars (Release: it may
// then be cleaned up far away; its orders go on) or, without a Release, takes the car out of the world, as
// cEntity::OnDereferenced does for an entity that is not random. Callbacks die with the last handle.
//
// Not ported, for what the port lacks:
//  - Vehicle::SetPursuitStatus: +0x9A4, the pretended wanted level (the port lacks the chases that read it).
//  - Vehicle::SetGoToWithRadius, Vehicle::SetGoToWithPointing and
//    Vehicle::SetFlee: AITarget has no second target or fleeing.
//  - Not ported: Vehicle::SetWandering(false, ..): cWanderRoads on rails starts only for a car the traffic made.
//  - Vehicle::SetNoSkid, Vehicle::SetUseGPSNodeState, Vehicle::SetForcedSmoke, Vehicle::Set3DCollision, Vehicle::SetHooker,
//    Vehicle::SetBurning, Vehicle::SetSpeedUp, Vehicle::EnableSmoke, Vehicle::DisableDriveBy: nothing in the port reads the bit.
//  - The helicopter, boat, tanker and fire truck methods: no such AI vehicles.
//  - Vehicle::WhenDespawn, Vehicle::WhenBombAdded, Vehicle::WhenBurnoutFlamesStart and Vehicle::WhenPursuitOccupantsWouldExit:
//    nothing in the port raises them.
//  - Entity::SetTimeSlicing: the port steps every vehicle every frame.
//  - Orders to a car the player drives: his controls do not go through its orders in the port.
#pragma once
#include "driving.h"
#include "events.h"
#include <cstdint>

class Game;
class Vehicle;

namespace script {

class VehicleType {   // +0 the id, +4 its model (loaded for as long as the type is held)
public:
    void Load(Game& g, int id);
    void Release() { id_ = 0; info_ = nullptr; }
    int Id() const { return id_; }
    int GetType() const;        // eVehicleType: 0 a car, 1 a bike, ...
    int GetNumOfSeats() const;
    bool loaded() const { return info_ != nullptr; }
private:
    int id_ = 0;
    const struct ::VehicleInfo* info_ = nullptr;
};

class Vehicle {
public:
    Vehicle() = default;
    Vehicle(Game& g, ::Vehicle& car);
    Vehicle(const Vehicle& o);
    Vehicle& operator=(const Vehicle& o);
    ~Vehicle() { drop(false); }

    uint32_t uid() const { return uid_; }   // the port's id for it (0: none)
    ::Vehicle* get() const;                 // Entity::AsVehicle (nullptr when it is gone)

    // Entity
    bool IsValid() const { return get() != nullptr; }
    bool IsAlive() const;
    bool Release();                         // true when this was the last handle
    bool Delete(bool letGo);                // letGo: as Release; else out of the world with its last handle
    void GetPosition(int32_t out[3]) const;
    bool SetPosition(const int32_t pos[3], bool safe = false, bool upright = false) const;   // `pos` as it is given
    void Attach(const Vehicle& to, const int32_t offset[3]) const;   // Entity::Attach(to, offset, 1): towed by it, turning with it
    bool IsAttached() const;
    void Detach() const;
    void SetProofs(bool bullets, bool runOver, bool blasts, bool fire, bool drowning, bool b100, bool melee, bool taser,
                   bool b8000) const;
    void SetPlayerDamageStatus(int status) const;   // 0 anyone hurts it, 1 the player alone, 2 anyone but the player
    bool IsInWater() const;
    void WhenDead(const CallBack& cb) const;        // nothing for a dead one
    void WhenDamaged(const CallBack& cb) const;
    void WhenInWater(const CallBack& cb) const;
    void WhenOutOfWater(const CallBack& cb) const;

    // SimpleMover, Physical
    int GetHeading() const;                         // degrees
    bool SetHeading(int degrees) const;
    bool TurnTo(const int32_t point[3]) const;      // Entity's
    void GetForward(int32_t out[3]) const;
    void GetRight(int32_t out[3]) const;
    void SetVelocity(const int32_t v[3]) const;
    int32_t GetMass() const;

    // Vehicle: what it is
    int GetId() const;
    int GetType() const;
    int GetColour() const;
    void SetColour(int palette) const;
    void SetProperties(int vehicleId) const;        // another vehicle's handling
    int32_t GetSpeed() const;
    void SetSpeed(int speed) const;                 // units a second for its orders
    bool IsOnRoof() const;
    bool IsSensibleForAIToUse() const;
    void SetAutoLevel(bool on) const;
    void SetFatForAvoidancePurposes(int fat) const;

    // Vehicle: damage
    int GetHealth() const;
    void SetHealth(int health) const;
    int GetLastDamageType() const;                  // Entity's: 8 a collision
    int GetDamageTakenMultiplier() const;           // a percentage
    void SetDamageTakenMultiplier(int percent) const;
    void SetCollisionDamageMultiplier(int which) const;   // CollDamage
    bool Explode() const;                           // false when its health is 0 already
    bool IsOnFire() const;
    void BlowDoorsOff(int which) const;
    bool SetTakenDown() const;                      // false when it was already
    bool ForceTakeDown() const;
    void Respray() const;
    void WhenSetOnFire(const CallBack& cb) const;
    void WhenResprayed(const CallBack& cb) const;

    // Vehicle: lights, alarm, doors
    void ActivateRoofLights(bool on) const;
    bool AreRoofLightsActive() const;
    void ActivateHeadLights(bool on) const;
    void SetHazards(bool on) const;
    int GetHotWireMode() const;
    void SetHotWireMode(int mode) const;
    void SetAlarmOnlyTriggersFromHotWire(bool on) const;
    bool IsCarAlarmSounding() const;
    void WhenAlarmTriggers(const CallBack& cb) const;
    bool SetDoorsLocked(bool on) const;             // false for a bike, or while someone is getting in

    // Vehicle: seats. A ped is its uid (Pedestrians::kPlayerTarget: the player), 0 nobody
    int GetNumberOfSeats() const;
    int GetNumberOfFreeSeats() const;
    bool HasFreeSeat() const;
    bool HasDriver() const;
    uint32_t GetPedInSeat(int seat) const;
    uint32_t GetDriver() const { return GetPedInSeat(0); }
    bool AllOccupantsLeave(bool delay) const;       // false: somebody in it did not take the order
    void GetSeatPositionWorldSpace(int seat, int32_t out[3]) const;
    void CanFallOffBike(bool on) const;             // bikes only
    void CanFallOffVehicle(bool on) const;

    // Vehicle: its driver's orders. False without a driver. The point is where to go, the flags are iAITask's (gototask.h)
    bool SetGoTo(const int32_t point[3], bool keepGoing, bool sensible, uint32_t flags, int32_t distance, int32_t factor) const;
    bool SetGoTo(const Vehicle& mover, bool keepGoing, bool sensible, uint32_t flags, int32_t distance, int32_t factor) const;
    // ... at `offset` from it: x to its right, y ahead, z up
    bool SetGoTo(const Vehicle& mover, const int32_t offset[3], bool keepGoing, bool sensible, uint32_t flags, int32_t distance, int32_t factor) const;
    bool SetWandering(uint32_t flags, int32_t factor) const;   // SetWandering(true, flags, factor): under physics
    bool SetStop(bool now) const;                   // now: dead still; else it brakes
    bool SetTempAction(DirectVehicleControl::Action action, int frames) const;
    void ClearAllOrders() const;

private:
    void drop(bool random);
    void hold();
    bool takesOrders() const;
    Game* g_ = nullptr;
    uint32_t uid_ = 0;
};

// WorldImpl::CreateVehicle(type, player 0, pedType, subType): at the player's position, to be placed with SetPosition.
// Invalid when the pool is full and no vehicle can go, or for a type the port has no vehicle of.
Vehicle CreateVehicle(Game& g, const VehicleType& type, int pedType = 1, int subType = 0);
// WorldImpl::CreatePedInVehicle(pedType, vehicle, seat, player 0, subType): seat -1 is the first free one. The mission ped's
// uid, 0 for none.
uint32_t CreatePedInVehicle(Game& g, int pedType, const Vehicle& vehicle, int seat, int subType = 0);

}   // namespace script
