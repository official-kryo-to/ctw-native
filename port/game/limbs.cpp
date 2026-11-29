// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "limbs.h"
#include "fixedmath.h"
#include "game.h"
#include "particles.h"
#include "random.h"
#include <algorithm>
#include <cmath>

namespace {
int fastsin(int a) { return (int)(sinf((float)a * 9.587378e-05f) * 4096.f); }
int atan2Turn(int32_t y, int32_t x) {   // ATan2(cFixed, cFixed): atan2f x 10430 (FCVTZS), clamped to a short
    return std::clamp((int)(atan2f((float)y, (float)x) * 10430.f), -0x8000, 0x7FFF);
}
}

// cSegregatedLimb::cSegregatedLimb(ped, part, pos, vel, unused, side). The velocity's z is pushed down to -0x333 when
// it is under 0x199 either way (the unsigned 16-bit compare of its magnitude). Its sprite (+0x98): 0x17 for an arm
// (part 1), 0x16 for a leg (part 2). The tv3d it takes after the velocity (0xB33 in its first component) is not read.
// (cEntity::cEntity(2, false) and cEffectRenderable's cLimbEffectRenderable, whose ManagedRender draws the limb, and the
// +0xA0 weak pointer, which it sets to nothing and nothing else ever sets: see process.)
// Not ported: cEntity::AssociateWithPlayer (vtable +0xE8) with the ped's +0x74 (the PC multiplayer player byte, which
// nothing of the limb reads).
void Limbs::add(const Player& ped, uint32_t uid, int part, const int32_t pos[3], const int16_t vel[3], bool side) {
    // cGamePoolManager::Allocate(8, 0xE0). (The original checks the pool once, for two free limbs, before all four of
    // a blast's: with two or three left it would take a limb from an empty free list; the port stops at the pool.)
    if ((int)limbs.size() >= kPoolSize) return;
    Limb l;
    l.vel[0] = vel[0];
    l.vel[1] = vel[1];
    const int16_t z = vel[2];
    const uint32_t size = (uint32_t)(z < 0 ? -(int32_t)z : (int32_t)z) & 0xFFFF;
    l.vel[2] = size < 0x199 ? (int16_t)-0x333 : z;
    l.colour = (uint8_t)ped.palUpper;   // cPed::GetTopColour
    l.life = 0x1E;
    l.part = (uint8_t)part;
    l.side = side;
    l.sprite = part == 1 ? 0x17 : 0x16;   // (another part keeps cEntity's +0x98)
    l.ped = uid;
    std::copy(pos, pos + 3, l.pos);   // cEntity::SetPos (vtable +0x50)
    limbs.push_back(l);
}

// nLimbs::CreateLimbs: with fewer than two limbs left in pool 8 nothing ("Cannot add any more limbs!") and false.
// Otherwise for each pair (parts bit 0 the arms, from 4 units up; bit 1 the legs, from 1 unit up) two limbs leave
// with half the cut's direction, 1 unit a frame up, and a Rand32Critical(0x5000) share (its low 16 bits, signed) of
// half the direction turned a quarter, (y, -x) / 2: the first limb (side 0) to the one side, the second to the other.
bool Limbs::create(const Player& ped, uint32_t uid, int parts, const int32_t pos[3], const int16_t dir[3]) {
    const uint16_t left = (uint16_t)(kPoolSize - (int)limbs.size());   // the pool's free count (+8)
    if (left <= 1) return false;
    const int32_t px = dir[1] >> 1;                                       // ASR
    const int32_t py = (int16_t)(uint16_t)(0u - (uint16_t)dir[0]) >> 1;  // SBFX bits 1..15 of the negated x
    auto pair = [&](int part, int32_t up) {
        const int32_t at[3] = {pos[0], pos[1], pos[2] + up};
        for (int side = 0; side < 2; ++side) {
            // (LSR on the 32-bit values, kept to 16 bits by the STRH)
            const int32_t r = (int16_t)Rand32Critical(0x5000);
            const uint32_t sx = (uint32_t)(r * px) >> 12, sy = (uint32_t)(r * py) >> 12;
            const uint32_t hx = (uint32_t)(int32_t)dir[0] >> 1, hy = (uint32_t)(int32_t)dir[1] >> 1;
            const uint32_t hz = (uint32_t)(int32_t)dir[2] >> 1;
            const int16_t vel[3] = {(int16_t)(uint16_t)(side ? hx - sx : hx + sx),
                                    (int16_t)(uint16_t)(side ? hy - sy : hy + sy), (int16_t)(uint16_t)(hz + 0x1000)};
            add(ped, uid, part, at, vel, side != 0);
        }
    };
    if (parts & 1) pair(1, 0x4000);
    if (parts & 2) pair(2, 0x1000);
    return true;
}

// cSegregatedLimb::Process. Above 0x400 the limb flies: x and y x 0xE66 >> 12, z less 0x333, and moves by the new
// velocity (32-bit; the stored velocity is cut to 16 bits). At 0x332 or below it lies at 0x333. Then its life: while
// its ped (+0xA8) is gone or alive (cEntity +0x77 bit 2) it loses one a frame; while the ped's body lies, nothing, until
// the body's timer (cPed +0x34A) is 1 (fading), then one every even frame (gGameFrameCounter). At 0 it is destroyed
// (cEntity::Destroy, vtable +0x48, as the script never holds a limb: +0x77 bit 0).
// (cEntity::Process before it: the time slice's bookkeeping, which the limb does not use. A limb already destroyed,
// +0x77 bit 2 clear, prints "Limb due to be deleted!": the port erases it at once.)
// (Its +0xA0 cParticleEmitterBloodSpray, ClassId 0x3E, sprayed back along the flight on even frames, is never set:
// only cPed::Damage makes a cParticleEmitterBloodSpray, for the ped's +0x388.)
// (On landing the original makes a cParticleEmitterSplat bound to the limb, 0x199 up and back along its flight
// (normalised beyond 0x28000 squared), colour 0x40D, size 0x800, in 0x118 bytes of gGamePoolManager's pool 6, and
// prints "Blooooood!" (debug output). Nothing draws that emitter: its ManagedRender, the vtable +0x280 slot the
// particle renderable calls, is a lone RET, and its Render (+0x40) branches to the base emitter's Render, another lone
// RET. Its one effect is the pool slot it holds until its particle dies, and the port's Particles keep no pools: the
// port makes no emitter here.)
void Limbs::process(Game& g) {
    for (Limb& l : limbs) {
        if (l.pos[2] >= 0x401) {
            const int32_t vx = (int32_t)(((int64_t)l.vel[0] * 0xE66) >> 12);
            const int32_t vy = (int32_t)(((int64_t)l.vel[1] * 0xE66) >> 12);
            const int32_t vz = (int32_t)l.vel[2] - 0x333;
            l.vel[2] = (int16_t)vz;
            l.vel[0] = (int16_t)vx;
            l.vel[1] = (int16_t)vy;
            l.pos[0] += vx;   // cEntity::SetPos
            l.pos[1] += vy;
            l.pos[2] += vz;
        }
        if (l.pos[2] <= 0x332) l.pos[2] = 0x333;   // cEntity::SetPos
        const Pedestrians::Ped* p = g.peds.find(l.ped);
        if (!p || !p->body.dead) {
            --l.life;
        } else if (p->deadTimer == 1 && l.life && !(g.frame & 1)) {
            --l.life;
        }
    }
    limbs.erase(std::remove_if(limbs.begin(), limbs.end(), [](const Limb& l) { return l.life == 0; }), limbs.end());
}

// cSegregatedLimb::ManagedRender's frame: the angle ATan2(-vx, vy), a quarter more for side 0, and 0x2000, cut to a
// short; its fastsin s and cosine c (fastsin of the angle + 0x4000, not cut) make the matrix's rows (s, -c, 0) and
// (c, s, 0), each << 12, which immsprite3d::RenderWorldScaleCamAligned sign-extends from 28 bits and normalises
// (immsprite3d::gUseGlobal, the camera's axes, is only set inside cLightManager::Render). Half width 0x999, half height
// 0x999, or -0x999 for side 1.
void Limbs::spriteFrame(const Limb& l, int32_t right[3], int32_t up[3], int32_t size[2]) {
    const int a = (int16_t)(atan2Turn(-(int32_t)l.vel[0], l.vel[1]) + (l.side ? 0 : 0x4000) + 0x2000);
    const int32_t s = fastsin(a) * 0x1000, c = fastsin(a + 0x4000) * 0x1000;
    right[0] = s; right[1] = -c; right[2] = 0;
    up[0] = c; up[1] = s; up[2] = 0;
    for (int k = 0; k < 3; ++k) {   // SHL 4 / SSHR 4
        right[k] = (int32_t)((uint32_t)right[k] << 4) >> 4;
        up[k] = (int32_t)((uint32_t)up[k] << 4) >> 4;
    }
    Normalise3(right);
    Normalise3(up);
    size[0] = 0x999;
    size[1] = l.side ? -0x999 : 0x999;
}

// cSegregatedLimb::ManagedRender, through cLimbEffectRenderable::ManagedRender (the limb's vtable +0x270 while it
// exists), in cEffectManager::Render's alpha-blended pass (cEffectRenderable::cEffectRenderable(false) leaves +0x11 clear:
// blend 0x302 / 0x303, depth test on, no depth write, no culling): immsprite3d::RenderWorldScaleCamAligned(the sprite,
// 0xFFFFFFFF, the frame, the limb's position, the half width and height, false: the effect sheet).
void Limbs::render() const {
    for (const Limb& l : limbs) {
        int32_t right[3], up[3], size[2];
        spriteFrame(l, right, up, size);
        const float p[3] = {l.pos[0] / 4096.f, l.pos[1] / 4096.f, l.pos[2] / 4096.f};
        const float ax[3] = {right[0] / 4096.f, right[1] / 4096.f, right[2] / 4096.f};
        const float ay[3] = {up[0] / 4096.f, up[1] / 4096.f, up[2] / 4096.f};
        DrawSheetSprite(l.sprite, 0xFFFFFFFFu, p, ax, ay, size[0] / 4096.f, size[1] / 4096.f, false);
    }
}
