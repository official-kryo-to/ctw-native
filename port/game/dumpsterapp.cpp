// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "dumpsterapp.h"
#include "pickups.h"
#include <algorithm>
#include <cmath>

namespace {
int16_t aTan2(int32_t a, int32_t b) {   // ATan2(cFixed, cFixed): atan2f(a, b) x 10430 (FCVTZS), clamped to a short
    const int v = (int)(atan2f((float)a, (float)b) * 10430.f);
    return (int16_t)std::max(std::min(v, 0x7FFF), -0x8000);
}
}

// cDumpsterManager::Reset. Not ported: its four script callbacks (+8, +0x18, +0x28, +0x38, cleared to cWeakProxy's
// Null): no script in the port sets them (cBasePickup::WhenOpened and the others).
void DumpsterManager::reset() {
    launched = false;
    pickup = 0;
    playerId = 0;
    last[0] = last[1] = 0;
    lastFrame = 0;
    trash = 5;
    firstHelpSeen = false;   // (+0x60 and +0x61 in one STRH)
}

// cDumpsterManager::LaunchDumpster: the same place as the last search fewer than 0xE10 frames ago keeps the trash
// count; else this place and frame are kept and five bags put in. The player faces the dumpster:
// -ATan2(player x - x, y - player y). The pickup and the player kept, launched, then ScriptPlayer::SetDumpsterStart
// with the script's callback (+8), whether it is random stuff (type 33) and that heading.
void DumpsterManager::launch(Pickups& pickups, int id, uint32_t pickupUid, const int32_t pos[3],
                             const int32_t playerPos[3], uint32_t frame) {
    if (!(last[0] == pos[0] && last[1] == pos[1] && frame - lastFrame < 0xE10u)) {
        last[0] = pos[0];
        last[1] = pos[1];
        trash = 5;
        lastFrame = frame;
    }
    const int16_t heading = (int16_t)(0 - aTan2((int32_t)((uint32_t)playerPos[0] - (uint32_t)last[0]),
                                                (int32_t)((uint32_t)last[1] - (uint32_t)playerPos[1])));
    pickup = pickupUid;
    playerId = id;
    launched = true;
    const Pickups::Pickup* p = pickups.find(pickupUid);
    const bool randomStuff = p && p->type == Pickups::Dumpster;
    if (setDumpsterStart) setDumpsterStart(randomStuff, heading);
}

int DumpsterManager::pickUp(const Pickups& pickups, bool mission3B4Passed) const {   // cDumpsterManager::GetPickUp
    const Pickups::Pickup* p = pickups.find(pickup);
    if (!p) return 8;
    const int type = p->type & 0xFF;
    if ((type & 0xFC) == 0x14 && !mission3B4Passed) return 7;
    return type;
}

// cDumpsterManager::GetRandomPickupType: cPickupRandomStuff's GetRandomPickupType (+0xD4) for type 33, whose ClassId is
// 0x50; else 10
int DumpsterManager::randomPickupType(const Pickups& pickups) const {
    const Pickups::Pickup* p = pickups.find(pickup);
    if (!p || p->type != Pickups::Dumpster) return 0xA;
    return (int)p->randomStuff;
}

// cDumpsterManager::GetAmmo: the pickup's Ammo (vtable +0x278): +0xD2 for money and the weapons, 0 for the others
int DumpsterManager::ammo(const Pickups& pickups) const {
    const Pickups::Pickup* p = pickups.find(pickup);
    if (!p) return 0;
    if (p->type == Pickups::Money || Pickups::weaponFromType(p->type)) return (uint16_t)p->amount;
    return 0;
}

void DumpsterManager::collectPickUp(Pickups& pickups) const {   // cDumpsterManager::CollectPickUp
    if (Pickups::Pickup* p = pickups.find(pickup)) pickups.setAsDumpsterCollected(*p, (uint8_t)playerId);
}

uint16_t DumpsterManager::dumpsterHeading(const Pickups& pickups) const {   // cDumpsterManager::GetDumpsterHeading
    const Pickups::Pickup* p = pickups.find(pickup);
    return p ? p->heading : 0;
}
