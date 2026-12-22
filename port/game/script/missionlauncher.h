// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cMissionLauncher: a contact's halo. A mission that starts indoors has a chevron in front of the contact's door, the
// others a marker on the ground; both show the contact's sprite on the radar. The player walks into it (a marker also
// takes his vehicle, which he leaves), goes through the door, and the mission is requested from the act structure.
//
// A mission started this way begins as in the original with the cutscene's state on: the player is not in control, the
// bars are out and, through a door, the camera does not follow him. Its script calls script::EndCutscene (world.h) once its
// intro is over (a mission started from the dev menu has none of this, and the call does no harm there).
#pragma once
#include <cstdint>
#include "doors.h"
#include "mission.h"

class Game;

// cMissionTitler: a launched mission's name over the picture, half a second in, once the screen is not black
class MissionTitler {
public:
    void show(Game& game, int id);   // cMissionLauncher::Launch's Wait(0xF, DoTitle)
    void stop() { script_.stop(); }
private:
    void doTitle(Game& game, int id);
    ScriptProcess script_;
};

class MissionLauncher {
public:
    struct Place { int32_t pos[3]; int heading; };   // (degrees)
    // cMissionLauncher::Define: where he stands for it, the door behind it and whose mission it is
    void define(int blip, const Place& at, const Place& door, int mission, int contact, bool interior);
    void setup(Game& game, bool on, bool buyIn);
    void tick(Game& game);
    bool on() const { return on_; }
    int mission() const { return mission_; }
    const Place& place() const { return at_; }
    static int contactSprite(int contact);   // the radar sprite
    static int contactId(int contact);       // eContactID, the PDA's contacts

private:
    void setupEnterCallback(Game& game);
    void launchMission(Game& game);
    void doLaunch(Game& game);
    void launchingLeftVehicle(Game& game);
    void setupForLaunch(Game& game);
    void launch(Game& game);
    void retry(Game& game);
    bool contains(const Game& game) const;
    bool facing(const Game& game) const;
    bool doorOccupied(const Game& game) const;

    ScriptProcess script_;
    DoorHandler door_;               // +0x150
    Place at_{}, exit_{};            // +0x108, +0x120
    int blip_ = 0;                   // +0xF0
    int mission_ = 0, contact_ = 0;  // +0x118, +0x11C
    bool interior_ = false;          // +0x130
    bool buyIn_ = false;             // +0x148
    bool on_ = false;
};
