// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Searching a dumpster: gDumpsterManager (cDumpsterManager), the dumpster the player opened, and the PDA app the search
// runs in (Gui::cDumpsterWeaponStashApp).
//
// A dumpster pickup (pickups.h) shows the help 0x36E while the player stands in front of it; touching that help box
// (HUDText::IsTextBoxBeingTouched, the player in control) turns him to the dumpster and launches the search
// (cDumpsterManager::LaunchDumpster): the manager keeps the pickup and the player, and ScriptPlayer::SetDumpsterStart
// gives the player the minigame task that runs the app. A dumpster searched again within 0xE10 frames (two minutes) at
// the same place keeps the trash count it had; any other starts with five bags of trash.
#pragma once
#include <cstdint>
#include <functional>

class Game;
class Pickups;

class DumpsterManager {
public:
    void reset();   // cDumpsterManager::Reset: nothing launched, no pickup, five bags, the first-time help not seen
    // cDumpsterManager::LaunchDumpster(player, pickup, pos) at gGameFrameCounter frame, for the player at playerPos
    void launch(Pickups& pickups, int playerId, uint32_t pickupUid, const int32_t pos[3], const int32_t playerPos[3],
                uint32_t frame);
    // cDumpsterManager::GetPickUp: what the dumpster holds (its pickup type), 8 with no pickup, 7 for the types 20..23
    // before mission 0x3B4 is passed
    int pickUp(const Pickups& pickups, bool mission3B4Passed) const;
    int randomPickupType(const Pickups& pickups) const;   // cDumpsterManager::GetRandomPickupType (10: none)
    int ammo(const Pickups& pickups) const;               // cDumpsterManager::GetAmmo: the pickup's Ammo
    void collectPickUp(Pickups& pickups) const;           // cDumpsterManager::CollectPickUp
    uint16_t dumpsterHeading(const Pickups& pickups) const;   // cDumpsterManager::GetDumpsterHeading

    bool launched = false;         // +0 (the app's DeInit clears it)
    uint32_t pickup = 0;           // +0x48: a weak pointer to the pickup (its uid here, 0 none)
    int playerId = 0;              // +0x50
    int32_t last[2] = {0, 0};      // +0x54: where the last dumpster was searched
    uint32_t lastFrame = 0;        // +0x5C
    uint8_t trash = 5;             // +0x60: the bags of trash left in it
    bool firstHelpSeen = false;    // +0x61
    // ScriptPlayer::SetDumpsterStart(callback, random stuff, heading): the game's minigame task for the app. The
    // callback (+8) is a script's; Reset leaves none and nothing in the port sets one.
    std::function<void(bool randomStuff, int16_t heading)> setDumpsterStart;
};
