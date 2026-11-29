// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include <cstdint>
#include "interiors.h"

class Game;

// cScriptSwapManager: the building swaps the scripts own (gpSwapManager). Init (from CScriptMain::Setup) lists 15
// of them, each {eBuildingSwapGroup, its kind, its state, the state a mission leaves it in} and the mission (its
// id, as cActStructure has it), and puts every group in state 0. When that mission is passed
// (cActStructure::PassMission -> DoLevelLocks) or a save where it is passed is loaded (cActStructure::LoadSaveInfo)
// the group takes that state: KEN_A01's apartment (group 13) becomes the bought one.
class ScriptSwaps {
public:
    void init(Game& game);                        // Init
    void missionPassed(Game& game, int mission);  // DoLevelLocks / LoadSaveInfo, for one passed mission
    void set(Game& game, int group, int state);   // a mission's own WorldImpl::SetSwapState, keeping the entry's
    bool has(int group, int kind) const;          // there is an entry for the group of that kind
    void tick(Game& game);
    void render(Game& game) const { interior_.render(game); }
    InteriorTables tables;

    struct Entry { int32_t group, kind, state, target, mission; };   // +0, +4, +8, +0xC, +0x80
private:
    Entry entries_[15]{};
    int count_ = 0;   // +0x8F8
    InteriorHandler::DoorInfo doors_[2];
    InteriorHandler interior_;
    int scanWait_ = 0;
    void scanForInteriors(Game& game);
    static bool nearDoor(const int32_t player[3], const int32_t door[3]);
    friend struct InteriorTestAccess;
};
