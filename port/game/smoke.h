// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cSmoke: an entity (ClassId 0x3A) that owns a cParticleEmitterSmoke and puffs smoke at its position. Its lifetime
// counts down by 2 a frame; at 2 or less it destroys itself (unless a script references it), and its emitter is then
// left to let its last puffs die. Every eighth game frame it adds a puff in its colour (eVehicleSmokeColour; -1: none)
// with its velocity. At most 24 exist (cGamePoolManager's Smoke pool): CreateSmoke refuses more.
//
// The burning wrecks' and damaged engines' smoke stays with the car (Vehicle::processDamage).
#pragma once
#include "gamepools.h"
#include <cstdint>
#include <vector>

class SmokeEmitter;

class Smokes {
public:
    struct Smoke {
        int32_t pos[3] = {0, 0, 0};      // cEntity +0x50
        int16_t life = 0;                // +0xA0
        int8_t colour = 0;               // +0xA2 (eVehicleSmokeColour)
        int32_t vel[3] = {0, 0, 0};      // +0xA4, +0xA6, +0xA8 (Q4.12)
        bool referenced = false;         // cEntity +0x77 bit 0 (cEntity::OnReferenced: a script holds it)
        bool destroyed = false;          // cEntity::Destroy: removed after this frame's Process
        SmokeEmitter* emitter = nullptr; // +0x98 (weak)
    };
    static constexpr int kPoolSize = GamePool_Count(GamePool::Smoke);
    // cSmoke::CreateSmoke(owner, pos, life, colour): nullptr when the pool is full
    Smoke* create(const int32_t pos[3], int life, int colour);
    void process(uint32_t frame);   // cSmoke::Process for each smoke
    void clear();
    const std::vector<Smoke>& list() const { return smokes_; }
private:
    std::vector<Smoke> smokes_;
};
