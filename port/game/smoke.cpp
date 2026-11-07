// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "smoke.h"
#include "particles.h"
#include <algorithm>

namespace {
// the cWeakPtr the smoke keeps on its emitter: null once the emitter has gone
SmokeEmitter* live(SmokeEmitter* e) { return e && TheParticles().contains(e) ? e : nullptr; }
}   // namespace

// cSmoke::CreateSmoke and cSmoke::cSmoke. The owner only gives the smoke its player (cEntity::AssociateWithPlayer
// with the owner's +0x74), which the port's single local player does not need.
Smokes::Smoke* Smokes::create(const int32_t pos[3], int life, int colour) {
    if ((int)smokes_.size() >= kPoolSize) return nullptr;   // "Cannot add any more Smoke!"
    Smoke s;
    s.life = (int16_t)life;
    s.colour = (int8_t)colour;
    std::copy(pos, pos + 3, s.pos);   // SetPos
    // a cParticleEmitterSmoke(pos, 10) from the Particle pool, then placed at the smoke (SetPos)
    s.emitter = TheParticles().add<SmokeEmitter>(pos, 10);
    if (s.emitter) s.emitter->setPos(s.pos);
    smokes_.push_back(s);
    return &smokes_.back();
}

void Smokes::process(uint32_t frame) {
    for (Smoke& s : smokes_) {   // cSmoke::Process
        if (s.life >= 0) {
            const uint16_t life = (uint16_t)s.life;
            s.life = (int16_t)(life - 2);
            if (life <= 2 && !s.referenced) {   // (unsigned) at 2 or less: Destroy(false, false)
                s.life = 0;
                s.destroyed = true;
            }
        }
        SmokeEmitter* e = live(s.emitter);
        if (!e) continue;
        if ((frame & 7) == 0 && s.colour != -1) e->addParticle(s.vel, s.colour);
        e->setPos(s.pos);
    }
    // ~cSmoke: the emitter is told to finish (+0x104 |= 0x20) and lives on until its particles are gone
    for (const Smoke& s : smokes_)
        if (s.destroyed)
            if (SmokeEmitter* e = live(s.emitter)) e->dying = true;
    smokes_.erase(std::remove_if(smokes_.begin(), smokes_.end(), [](const Smoke& s) { return s.destroyed; }),
                  smokes_.end());
}

void Smokes::clear() {
    for (const Smoke& s : smokes_)
        if (SmokeEmitter* e = live(s.emitter)) e->dying = true;
    smokes_.clear();
}
