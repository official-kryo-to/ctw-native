// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include <cstdint>

// cBuildingSwapManager: buildings drawn in some states of a group only (a safehouse bought or not, an interior open
// or shut). Its table is resource gGameDir[18]: 16 groups (eBuildingSwapGroup) of 4 states (eBuildingGroupState), 8
// model ids each. A world model instance with its swappable byte set (cModelInstanceInfoSerialize +3) registers
// (RegisterWorldModelInstance): every group and state whose ids hold its model id add that state to its mask, and
// the last such group is its group; it is shown while its group's state is in its mask (Process: Show / Hide).
// Every group starts in state 0; SwitchGroupState sets one.
class BuildingSwaps {
public:
    bool load();                           // Init: the table (cResourceManager::Load(gGameDir[18]))
    void setState(int group, int state);   // SwitchGroupState
    int state(int group) const { return group >= 0 && group < 16 ? state_[group] : 0; }
    bool shown(uint16_t model) const;      // a swappable instance of the model: in a state of its group's
private:
    uint16_t ids_[16][4][8]{};
    int32_t state_[16]{};
    bool loaded_ = false;
};
