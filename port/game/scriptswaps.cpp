// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "scriptswaps.h"
#include "game.h"

namespace {
// Init's entries in order: {group, kind, state, the state its mission leaves, the mission's id (0: none)}
constexpr ScriptSwaps::Entry kEntries[15] = {
    {0, 0, 0, 3, 0},       {8, 0, 0, 1, 0},       {1, 1, 0, 1, 0x3B4},   {2, 1, 0, 1, 0x3E4},
    {3, 1, 0, 2, 0x3E4},   {3, 1, 0, 3, 0x3E6},   {4, 1, 0, 1, 0x3C3},   {5, 1, 0, 1, 0x3DC},
    {6, 1, 0, 3, 0x3EB},   {7, 1, 0, 3, 0x3EB},   {9, 1, 0, 3, 0x3D0},   {9, 1, 0, 0, 0x3D2},
    {12, 1, 0, 1, 0x3C9},  {13, 1, 0, 1, 0x3B1},  {14, 1, 0, 2, 0x3E9},
};
}

void ScriptSwaps::init(Game& game) {
    count_ = 0;
    for (const Entry& e : kEntries) {
        entries_[count_] = e;
        entries_[count_].state = 0;
        game.world.swaps().setState(e.group, 0);   // WorldImpl::SetSwapState(group, 0)
        ++count_;
    }
}

void ScriptSwaps::missionPassed(Game& game, int mission) {
    for (int i = 0; i < count_; ++i) {
        Entry& e = entries_[i];
        if (!e.mission || e.mission != mission) continue;
        game.world.swaps().setState(e.group, e.target);
        e.state = e.target;
    }
}

bool ScriptSwaps::has(int group, int kind) const {
    for (int i = 0; i < count_; ++i)
        if (entries_[i].group == group) return entries_[i].kind == kind;
    return false;
}

void ScriptSwaps::set(Game& game, int group, int state) {
    for (int i = 0; i < count_; ++i)
        if (entries_[i].group == group) { entries_[i].state = state; break; }
    game.world.swaps().setState(group, state);
}
