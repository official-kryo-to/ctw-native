// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cSegregatedLimb: the arms and legs cPed::CutPedInHalf throws off a ped (nLimbs::CreateLimbs). Each flies from the
// ped, slowing (x 0xE66 / 0x1000 a frame) and falling (0x333 a frame) until it lies at 0x333, and lives as long as the
// ped's body: 30 frames once the ped is gone or alive again, every other frame while the body fades (timer 1).
#pragma once
#include <cstdint>
#include <vector>

class Game;
class Player;

class Limbs {
public:
    // cGamePoolManager::Init's "SegregatedLimb" pool (pool 8): 0x14 limbs of 0xE0 bytes
    static constexpr int kPoolSize = 0x14;

    struct Limb {
        int32_t pos[3] = {0, 0, 0};   // cEntity +0x50
        int16_t vel[3] = {0, 0, 0};   // +0xD0, cFixed<4,12> a frame
        uint8_t colour = 0;           // +0xD6: cPed::GetTopColour, the ped's upper palette (+0x2AA)
        uint8_t life = 0x1E;          // +0xD7
        uint8_t part = 1;             // +0xD8 nLimbs::eBodyPart: 1 an arm, 2 a leg
        bool side = false;            // +0xD9
        int sprite = 0x17;            // cEntity +0x98: the effect sheet's sprite, 0x17 an arm, 0x16 a leg
        uint32_t ped = 0;             // +0xA8: a weak pointer to the ped (its uid here)
    };
    std::vector<Limb> limbs;

    // nLimbs::CreateLimbs: parts bit 0 the two arms, bit 1 the two legs; pos the ped's, dir the cut's direction.
    // False when the pool has one limb or none left.
    bool create(const Player& ped, uint32_t uid, int parts, const int32_t pos[3], const int16_t dir[3]);
    void process(Game& g);   // cSegregatedLimb::Process for each limb, once a frame
    void render() const;     // cSegregatedLimb::ManagedRender for each limb
    // ManagedRender's sprite frame: its right and up axes (Q12, normalised as RenderWorldScaleCamAligned does) and its
    // half width and height (Q12; the height is negative for side 1, the sprite flipped)
    static void spriteFrame(const Limb& l, int32_t right[3], int32_t up[3], int32_t size[2]);

private:
    void add(const Player& ped, uint32_t uid, int part, const int32_t pos[3], const int16_t vel[3], bool side);
};
