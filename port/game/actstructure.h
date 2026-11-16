// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The mission structure's hold on the world between missions (gpActStructure): the highest wanted level the player
// can reach, and the defaults a mission's Setup changed, given back once no mission runs.
//
// The cap starts at four stars with a new game. It becomes five once mission 0x3B5 is passed and six once mission
// 0x3C7 is. A mission may lower it for itself (KEN_A01 allows one star, with crimes worth a twentieth); when no
// mission is active the structure's update puts the cap and the crime multiplier back.
// Not ported: the rest of cActStructure (the mission table's prerequisites, cMissionLauncher and the contact halos,
// LaunchMission's warp and buy-in, UnloadCurrentMission's rewards and restarter, the replay levels, the odd-job
// rewards and the autosave): the port starts its one mission itself and the mission ends itself.
#pragma once

class Game;

class ActStructure {
public:
    // the missions' places in the table (InitaliseMissionStructure adds them in this order; the save keeps a status
    // for each place): ids 0x3B2, 0x3B4 (KEN_A01..A06 are 0x3B1..0x3B6 in a row), 0x3B5 and 0x3C7
    static constexpr int kMission3B2 = 38, kMission3B4 = 40, kMission3B5 = 41, kMission3C7 = 73;

    void reset(Game& game);                  // a new mission structure: the cap back at four stars, nothing running
    void setOnMission(Game& game, bool on);  // a mission begins (LaunchMission) or is unloaded
    void update(Game& game);                 // once a frame: the defaults given back while no mission is active
    int maxWantedLevel() const { return maxWantedLevel_; }
    int state() const { return state_; }
    bool onMission() const { return onMission_; }

private:
    void resetWorldDefaults(Game& game);
    bool onMission_ = false;     // +0x01
    int maxWantedLevel_ = 4;     // +0x08
    int state_ = 0;              // +0x2E10: 0 new, 1 the contact halos were switched, 2 and up the defaults are given
};
