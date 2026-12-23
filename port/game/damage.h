// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The damage dispatch: sDamageInfo, the CanBeHit family and the Damage virtual (vtable +0x130 / +0x138) of the
// entities the port has. Every hit in the game goes through Damage(); nothing writes a ped's or a vehicle's health
// directly.
#pragma once
#include "peds.h"
#include <cstdint>

class Game;
class Vehicle;

// sDamageInfo, 0x30 bytes. The source is a handle (the entity may be gone by the time it is looked at).
struct DamageInfo {
    enum Source : uint8_t { NoSource, LocalPlayer, PedSource, CarSource };
    Source source = NoSource;   // +0x00 (kind and uid; cEntity *)
    uint32_t sourceUid = 0;     // PedSource: the ped's uid, CarSource: the vehicle's uid
    uint32_t damage = 0;        // +0x08
    int32_t dir[3] = {0, 0, 0}; // +0x0C (tv3d)
    int type = 0;               // +0x18 eDamageType: 0 punch, 1 bullet, 2 minigun, 3 taser, 4 daze, 5 fire, 6/7 blast, 8/9
                                //        run over, 10 rocket, 11/12 melee, 13 water, 14, 15, 21 knocked off a vehicle
    int effect = 0;             // +0x1C eEffect: the response to a hit that does not kill
    int fatalEffect = 0;        // +0x20 eEffect: what a kill starts (cPed::CutPedInHalf's ApplyDamageResponse argument)
    int weaponType = 0;         // +0x24 eWeaponType (0x1D: none)
    bool flag28 = false;        // +0x28 (cPed::CanBeHit: lets a hit through to a ped in a closed vehicle)
    bool flag2A = false;        // +0x2A (cPed::Damage: friendly fire counts)
    uint32_t flags2C = 0;       // +0x2C (bit 4: leave the ped one health point; bits 0-1 are cVehicle::Damage's)

    static DamageInfo from(Source kind, uint32_t uid, uint32_t damage, int type) {
        DamageInfo i;
        i.source = kind;
        i.sourceUid = uid;
        i.damage = damage;
        i.type = type;
        return i;
    }
};

// What a hit lands on: one of the port's peds, the local player (on foot or in the vehicle Game::playerCar), or a car.
struct DamageTarget {
    Pedestrians::Ped* ped = nullptr;
    Vehicle* car = nullptr;
    bool player = false;
};

// cEntity::CanBeHit through cPed::CanBeHit / cVehicle::CanBeHit (vtable +0x138)
bool Damage_CanBeHit(const Game& g, const DamageTarget& target, const DamageInfo& info);
// cEntity::CanBeHit by itself, for an entity of neither kind whose +0x6E word is flags (script/prop.h)
bool Damage_FlagsCanBeHit(const Game& g, uint16_t flags, const DamageInfo& info);
// The Damage virtual (vtable +0x130): cPlayer::Damage then cPed::Damage for the local player, cPed::Damage for a ped
void Damage(Game& g, const DamageTarget& target, const DamageInfo& info);
