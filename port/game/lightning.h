// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cLightningMngr (gLightningMngr, 0x1E0 bytes) / cLightning (0x78 bytes each): four lightning bolts. The only caller of
// CreateLightning is the luck lion's ManagedRender (the strike on the statue lion during a flash); cTimeCycle's own
// lightning makes no bolts. A bolt is sixteen points, each a sixteenth of the way from its start to its end plus a jolt
// of Rand32NonCritical(2 * length / 32) - length / 32 on each axis, all kept in sixteenths, unsigned, cut to 16 bits;
// it lives 30, cGame::Process takes 2 a frame and frees it at 2 or less. In this build cLightningMngr::Render and
// cLightning::Render are a lone RET, so a bolt is never drawn, and FindLightning has no caller: what a bolt changes in
// the game is the 48 values it takes from the non-critical random stream and the slot it holds.
#pragma once
#include <cstdint>

class Lightning {
public:
    struct Bolt {
        int32_t from[3] = {0, 0, 0};    // +0x00
        uint16_t points[16][3] = {};    // +0x0C
        uint32_t id = 0;                // +0x6C: the owner (the lion's address, cut to 32 bits)
        int16_t field70 = 0;            // +0x70: Reset writes 0x3FFF; nothing in the binary reads it
        uint8_t life = 0;               // +0x74
        void create(uint32_t owner, const int32_t start[3], const int32_t end[3]);   // cLightning::Create
        void process();                                                             // cLightning::Process
        void reset();                                                               // cLightning::Reset
    };
    // CreateLightning: the first bolt with no life, made from start to end; nullptr (and nothing drawn from the
    // random stream) when all four live
    Bolt* create(uint32_t owner, const int32_t start[3], const int32_t end[3]);
    void process();   // Process
    void reset();     // Reset
    const Bolt& bolt(int i) const { return bolts_[i]; }
private:
    Bolt bolts_[4];
};

Lightning& TheLightning();   // gLightningMngr
