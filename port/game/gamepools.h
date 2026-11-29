// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cGamePoolManager::Init: the original's fixed pools (eGamePool, the pool's offset / 0x20), each cPool::InitAs(name,
// count, unit size). The manager's Allocate hands out a unit from pool n; for an empty Object pool it first has the
// process manager free an object near the player.
//
// The port keeps entities in its own containers. Where a container stands for one pool it takes that pool's count:
//   Explosion  Game::explosions_ (Explosion::AddExplosion refuses a new one when the pool has no free unit)
//   Smoke      Smokes (cSmoke::CreateSmoke refuses a new one likewise)
//   Pickup     Pickups (Pickups::kPoolSize)
// The others are not bounded by their pool here: the port's peds and vehicles (Game::peds, Game::cars) are bounded
// by its population caps and a PC density option instead, its particle emitters, dynamic props, limbs, dynamic
// lights, dynamic collision meshes and attractors are not entities of one container.
// Not ported: cProcessManager::ForceFreeObject when the Object pool is full (no port container is that pool).
#pragma once

enum class GamePool {
    Ped = 0, Vehicle = 1, Object = 2, Players = 3, Pickup = 4, Explosion = 5, Particle = 6, DynProp = 7,
    SegregatedLimb = 8, Smoke = 9, DynLight = 10, DynamicCollisionMesh = 11, Attractors = 12,
};

// the unit counts cGamePoolManager::Init gives each pool
constexpr int GamePool_Count(GamePool pool) {
    switch (pool) {
        case GamePool::Ped: return 0x14;
        case GamePool::Vehicle: return 0x10;
        case GamePool::Object: return 0x3E;
        case GamePool::Players: return 2;
        case GamePool::Pickup: return 0x1E;
        case GamePool::Explosion: return 0x14;
        case GamePool::Particle: return 0x78;
        case GamePool::DynProp: return 0x6A;
        case GamePool::SegregatedLimb: return 0x14;
        case GamePool::Smoke: return 0x18;
        case GamePool::DynLight: return 0x7E;
        case GamePool::DynamicCollisionMesh: return 4;
        case GamePool::Attractors: return 0xF;
    }
    return 0;
}
