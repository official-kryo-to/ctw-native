// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "lightning.h"
#include "random.h"
#include <cmath>

static Lightning g_lightning;   // (zero in .bss: no constructor touches it)
Lightning& TheLightning() { return g_lightning; }

// cLightning::Create: the owner, the start; the length is the root of the squared distance (summed as an unsigned 64-bit
// value, FCVTZU to 32 bits), halved and divided by 16 as signed values (ASR #1, then +15 when negative, ASR #4): seg.
// Each of the sixteen points i takes Rand32NonCritical(seg << 1) three times (x, y, z) less seg, adds i times the
// difference end - start shifted right by 4 as unsigned (USHR / LSR), all in 32 bits, and keeps that shifted right by
// 4 as unsigned, cut to 16 bits. The life is then 0x1E.
void Lightning::Bolt::create(uint32_t owner, const int32_t start[3], const int32_t end[3]) {
    id = owner;
    for (int k = 0; k < 3; ++k) from[k] = start[k];
    const int64_t dx = (int32_t)((uint32_t)end[0] - (uint32_t)start[0]);
    const int64_t dy = (int32_t)((uint32_t)end[1] - (uint32_t)start[1]);
    const int64_t dz = (int32_t)((uint32_t)end[2] - (uint32_t)start[2]);
    const uint64_t squared = (uint64_t)(dy * dy) + (uint64_t)(dx * dx) + (uint64_t)(dz * dz);
    const double root = std::sqrt((double)squared);
    const uint32_t length = root >= 4294967296.0 ? 0xFFFFFFFFu : (uint32_t)root;
    int32_t half = (int32_t)length >> 1;
    if (half < 0) half += 0xF;
    const int32_t seg = half >> 4;
    const uint32_t bound = (uint32_t)seg << 1;
    for (uint32_t i = 0; i < 0x10; ++i) {
        const uint32_t stepX = ((uint32_t)end[0] - (uint32_t)start[0]) >> 4;
        const uint32_t stepY = ((uint32_t)end[1] - (uint32_t)start[1]) >> 4;
        const uint32_t stepZ = ((uint32_t)end[2] - (uint32_t)start[2]) >> 4;
        const uint32_t rx = Rand32NonCritical(bound);
        const uint32_t ry = Rand32NonCritical(bound);
        const uint32_t x = rx - (uint32_t)seg + stepX * i;
        const uint32_t y = ry - (uint32_t)seg + stepY * i;
        const uint32_t z = Rand32NonCritical(bound) - (uint32_t)seg + stepZ * i;
        points[i][0] = (uint16_t)(x >> 4);
        points[i][1] = (uint16_t)(y >> 4);
        points[i][2] = (uint16_t)(z >> 4);
    }
    life = 0x1E;
}

void Lightning::Bolt::reset() {   // cLightning::Reset (the start is left as it was)
    id = 0;
    field70 = 0x3FFF;
    life = 0;
    for (auto& p : points) p[0] = p[1] = p[2] = 0;
}

void Lightning::Bolt::process() {   // cLightning::Process: 2 a frame, freed at 2 or less
    if (life >= 3) {
        const uint32_t left = (uint32_t)life - 2;
        life = (uint8_t)left;
        if (left > 2) return;
    }
    reset();
}

Lightning::Bolt* Lightning::create(uint32_t owner, const int32_t start[3], const int32_t end[3]) {
    // cLightningMngr::CreateLightning
    for (Bolt& b : bolts_)
        if (!b.life) {
            b.create(owner, start, end);
            return &b;
        }
    return nullptr;
}

void Lightning::process() {   // cLightningMngr::Process: each bolt with an owner
    for (Bolt& b : bolts_)
        if (b.id) b.process();
}

void Lightning::reset() {   // cLightningMngr::Reset
    for (Bolt& b : bolts_) b.reset();
}
