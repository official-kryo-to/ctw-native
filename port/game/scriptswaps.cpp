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
    if (interior_.active()) interior_.cleanup(game);
    scanWait_ = 0;
    count_ = 0;
    for (const Entry& e : kEntries) {
        entries_[count_] = e;
        entries_[count_].state = 0;
        game.world.swaps().setState(e.group, 0);   // WorldImpl::SetSwapState(group, 0)
        ++count_;
    }
    if (!tables.loaded) return; // Not ported: interior setup without the binary's table (setup is required).
    doors_[0] = {};
    doors_[0].count = 2;
    doors_[0].model[0] = 0x82; doors_[0].model[1] = 0x83;
    doors_[0].heading[0] = -90;
    doors_[0].locked = true;
    doors_[1] = {};
    doors_[1].count = 1; doors_[1].model[0] = 0x3C; doors_[1].heading[0] = 180;
    for (int i = 0; i < 2; ++i) {
        for (int k = 0; k < 2; ++k) {
            doors_[0].position[i][k] = tables.pairs[i * 2][k];
            doors_[0].travel[i][k] = tables.pairs[i * 2 + 1][k];
        }
    }
    doors_[1].position[0][0] = tables.pairs[4][0];
    doors_[1].position[0][1] = tables.pairs[4][1];
    doors_[1].travel[0][2] = 0x5000;
}

bool ScriptSwaps::nearDoor(const int32_t player[3], const int32_t door[3]) {
    const uint32_t x = (uint32_t)player[0] + 0x53FE8u - 1u - (uint32_t)door[0];
    const int32_t y = (int32_t)((uint32_t)player[1] - (uint32_t)door[1]);
    return x < 0xA7FCFu && y > (int32_t)0xFFFAC018u && y < 0x53FE8;
}

// cScriptSwapManager::ScanForInteriors
void ScriptSwaps::scanForInteriors(Game& game) {
    for (int i = 0; i < count_; ++i) {
        const Entry& entry = entries_[i];
        if (entry.kind != 0) continue;
        const auto& info = doors_[i];
        for (int j = 0; j < info.count; ++j) {
            if (!nearDoor(game.player.pos, info.position[j])) continue;
            // The original resets the previous handler's callbacks before copying this entry into it.
            interior_.info_.locked = info.locked;
            interior_.setDefaultCallbacks(game);
            interior_.init(game, entry.group, info);
            interior_.insideState_ = entry.target;
            break;
        }
    }
}

// cScriptSwapManager::Update (Stop and Timer callbacks are represented by the frame countdown).
void ScriptSwaps::tick(Game& game) {
    interior_.tick(game);
    if (scanWait_ > 0 && --scanWait_ > 0) return;
    if (interior_.active()) scanWait_ = 30;
    else { scanForInteriors(game); scanWait_ = 10; }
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
