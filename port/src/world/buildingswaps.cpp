// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "buildingswaps.h"
#include "gfx/assets.h"
#include "os/pak.h"
#include <cstring>
#include <vector>

bool BuildingSwaps::load() {
    loaded_ = false;
    std::memset(state_, 0, sizeof state_);
    std::vector<uint8_t> dir, table;
    if (!Assets_Pak().read(0, dir) || dir.size() < 38) return false;
    uint16_t id;
    std::memcpy(&id, dir.data() + 18 * 2, 2);   // gGameDir +0x24
    if (!Assets_Pak().read(id, table) || table.size() < sizeof ids_) return false;
    std::memcpy(ids_, table.data(), sizeof ids_);
    loaded_ = true;
    return true;
}

void BuildingSwaps::setState(int group, int state) {
    if (group >= 0 && group < 16) state_[group] = state;
}

bool BuildingSwaps::shown(uint16_t model) const {
    if (!loaded_) return true;
    int group = 0;
    uint8_t mask = 0;
    for (int g = 0; g < 16; ++g)
        for (int s = 0; s < 4; ++s)
            for (int k = 0; k < 8; ++k)
                if (ids_[g][s][k] == model) { group = g; mask |= (uint8_t)(1 << s); }
    return (mask >> state_[group] & 1) != 0;
}
