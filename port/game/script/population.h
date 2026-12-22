// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// What a script sets of cPopulationManager (cPlayer +0x398): the percentages the numbers of peds and vehicles and the
// zone's mix of types are scaled by. Each is a byte (the setters store the low byte of what they are given).
#pragma once
#include <cstdint>

struct PopulationSettings {
    uint8_t ped = 100;                  // +0x2D: WorldImpl::SetPedDensity (MaxPeds)
    uint8_t type[20][2] = {             // +0x2E + type * 2: {network 0 the vehicles, network 1 the peds}
        {100, 100}, {100, 100}, {100, 100}, {100, 100}, {100, 100}, {100, 100}, {100, 100}, {100, 100}, {100, 100},
        {100, 100}, {100, 100}, {100, 100}, {100, 100}, {100, 100}, {100, 100}, {100, 100}, {100, 100}, {100, 100},
        {100, 100}, {100, 100}};
    uint8_t car = 100;                  // +0x56: WorldImpl::SetCarDensity (MaxVehicles)
    uint8_t ambientCop = 100;           // +0x57: WorldImpl::SetAmbientCopPercentageMultiplier

    static constexpr int kCop = 10;     // (the cops' two bytes, +0x42 and +0x43, are WorldImpl::SetCopDensity's)
    uint8_t wantedCop() const { return type[kCop][1]; }   // +0x43: cPopulationManager::WantedModifier's cops

    // cPopulationManager::ScaleForIndividualSettings(stats, network): each type's 7-bit share by its percentage; the
    // cops by the ambient one while the player is not wanted, and not at all while he is. What that takes away is
    // shared out again over what is left, so the total stays (what rounding loses goes to type 1, the civilians).
    void scale(int fields[20], int network, bool wanted) const {
        const uint32_t before = total(fields);
        uint32_t freed = 0;   // (wraps when a percentage above 100 adds instead)
        for (int i = 0; i < 20; ++i) {
            if (i == kCop && wanted) continue;
            const uint32_t percent = i == kCop ? ambientCop : type[i][network];
            const uint32_t v = fields[i] & 0x7Fu;
            const uint32_t now = (v * percent * 0x147Bu) >> 19 & 0x7Fu;
            fields[i] = (int)now;
            freed += v - now;
        }
        const uint32_t left = total(fields);
        if (!left) {
            fields[1] = (int)(freed & 0x7Fu);
            return;
        }
        for (int i = 0; i < 20; ++i) {
            const uint32_t v = (uint32_t)fields[i];
            const int32_t shared = (int32_t)(v + v * freed / left);
            fields[i] = (shared < 0 ? 0 : shared) & 0x7F;
        }
        fields[1] = (int)(((uint32_t)fields[1] + before - total(fields)) & 0x7Fu);
    }

private:
    static uint32_t total(const int fields[20]) {   // sPopStats::Total
        uint32_t n = 0;
        for (int i = 0; i < 20; ++i) n += (uint32_t)fields[i];
        return n;
    }
};
