// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The mission structure (gpActStructure): the 99 missions with what has to be passed before each, the contacts who
// give them, and the world between missions: the contact halos (script/missionlauncher.h), the highest wanted level
// the player can reach and the defaults a mission's Setup changed, given back once no mission runs.
//
// A mission is known by its id (cMission +0x18: 0x3B1 for KEN_A01), the save by its slot: its place in the order
// InitaliseMissionStructure adds them, 37 for KEN_A01. A story mission's name in the port (kena01) is its script's
// (KEN_A01), so a file port/game/missions/NAME.cpp is enough for the structure to offer it when its turn comes.
//
// For a mission's script: end with Mission::missionPassed(game) or missionFailed(game) (mission.h) and nothing else.
// They come here (missionFinished), which marks the save's slot, opens what the mission leads to, pays the reward of
// the original's table once, counts the stats and shows the lines. The contact's next halo appears by itself.
//
// The cap starts at four stars with a new game. It becomes five once mission 0x3B5 is passed and six once mission
// 0x3C7 is. A mission may lower it for itself (KEN_A01 allows one star, with crimes worth a twentieth); when no
// mission is active the structure's update puts the cap and the crime multiplier back.
#pragma once
#include <cstdint>
#include <string>
#include "script/missionlauncher.h"

class Game;

class ActStructure {
public:
    // the missions' places in the table (InitaliseMissionStructure adds them in this order; the save keeps a status
    // for each place): ids 0x3B2, 0x3B4 (KEN_A01..A06 are 0x3B1..0x3B6 in a row), 0x3B5 and 0x3C7
    static constexpr int kMission3B2 = 38, kMission3B4 = 40, kMission3B5 = 41, kMission3C7 = 73;
    static constexpr int kMissions = 99, kLaunchers = 10, kNone = 0xFFFF;
    static constexpr int kContactsPorted = 2;   // the contacts with places: 0x3A3 and 0x3A5
    enum Status { kNew = 0, kLaunched = 2, kPassed = 3 };                 // cMission +0x24, the save's two bits
    enum Message { kPlain = 0, kMessage1 = 1, kMessage2 = 2, kMessage3 = 3 };   // eMissionMessage

    ActStructure();
    void reset(Game& game);                  // a new mission structure: the cap back at four stars, nothing running
    // CScriptMain::SetupOverlay: reset, and from now on the contacts' halos are placed. story (+0): KEN_A01 is started
    // again until it is passed
    void initialise(Game& game, bool story);
    void setStory(bool on) { story_ = on; }
    void loadSaveInfo(Game& game);           // a loaded save's missions, after initialise
    void updateSaveInfo(Game& game);
    void setOnMission(Game& game, bool on);  // a mission begins (LaunchMission) or is unloaded
    void setMissionActive(bool on) { onMission_ = on; }   // WorldImpl::SetMissionActive
    void update(Game& game);                 // once a frame: the defaults given back while no mission is active

    // Game::startMission, for the mission it made: its earlier missions count as passed, its status is 2
    void launchMission(Game& game, int id);
    // a launcher's mission: started by the next update no mission is active in (WorldImpl::LaunchMission)
    void requestMission(Game& game, int id);
    void showTitle(Game& game, int id);              // the launched mission's name, half a second in
    // cActStructure::PassMission: status 3, what it leads to opened. No reward and no text.
    void passMission(Game& game, int id);
    // WorldImpl::MissionFinished. Returns the cash paid (0 for a replay, a failure or a mission without a cash reward)
    int32_t missionFinished(Game& game, int id, bool passed, int message = kPlain, const std::u16string& reason = {});

    void missionTrigger(int mission, int32_t out[3]) const;   // where that mission starts (WorldImpl::GetCurrentMissionTriggerPos)
    static int slotOf(int id);                       // the save's slot, -1: no such mission
    static std::string nameOf(int id);               // "kena01", empty for one that is no story mission
    bool isMissionAvailable(int id) const;           // every mission it needs is passed
    static bool isMissionPassed(const Game& game, int id);
    static int32_t rewardFor(const Game& game, int id);   // DoRewardForMission's cash
    int maxWantedLevel() const { return maxWantedLevel_; }
    int state() const { return state_; }
    bool onMission() const { return onMission_; }
    bool replay() const { return replay_; }          // the mission had been passed before it was launched
    int requested() const { return request_; }
    int launcherCount() const { return launcherCount_; }   // the halos placed
    const MissionLauncher& launcher(int i) const { return launchers_[i]; }

private:
    struct PreReqs {   // cPreReqManager
        int count = 0;
        uint16_t id[3] = {kNone, kNone, kNone};
        void add(int mission);
        void remove(int mission);
        int next() const;
    };
    void setupPreReqs();
    void doLevelLocks(Game& game, int id);
    void completeContacts(int id);
    void resetWorldDefaults(Game& game);
    bool switchContactHalos(Game& game, bool on);
    void setStatus(Game& game, int slot, int status);

    bool story_ = false;         // +0x00
    bool onMission_ = false;     // +0x01
    bool autoSave_ = false;      // +0x04: a mission was passed
    int maxWantedLevel_ = 4;     // +0x08
    int state_ = 0;              // +0x2E10: 0 new, 1 the halos are to be placed, 2 they are, 3 and 4 the save is told
    bool running_ = false;       // initialise was called: the game proper, not a bare Game with a mission of its own
    bool replay_ = false;
    int request_ = kNone;        // +0x4768
    int contactRow_[kContactsPorted] = {};   // cContact +0x170: which of a contact's positions is his current one
    PreReqs preReqs_[kMissions];
    int launcherCount_ = 0;      // +0x2E14
    MissionLauncher launchers_[kLaunchers];   // +0x2E18
    MissionTitler titler_;                    // +0x4770
};
