// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cTripSkip (gpTripSkip): after a failed try at a mission that got past its drive, the next one offers to skip it, in the
// help box. The mission says where to (add, in its Init), how far it is (setCurrent) and what a touch of the box does
// (setCallback: its own fade and continuation, in which restore puts the player there). The offer itself is
// cContextHelp's (contexthelp.h), and it goes after 150 frames.
//
//   touch and mouse   the box
//   controller        the left shoulder with the D-pad's up (padinput.h), as in the original
//   keyboard          T (PC extra: Game::key)
#pragma once
#include "mission.h"
#include <cstdint>
#include <string>

class TripSkip {
public:
    void launchMission(int id);            // from cActStructure::LaunchMission: a second try at the same one, or anew
    void add(const int32_t pos[3], int heading);   // a place, three at the most, each once
    void setCurrent(int point) { current_ = point; }
    void setCallback(const CallBack& cb) { callback_ = cb; }
    bool available() const { return available_; }
    bool displaying() const { return displaying_; }   // WorldImpl::DisplayingTripSkipMessage
    void displayingMessage(Game& g, bool on);
    void deactivate(Game& g);
    void restore(Game& g);
    int count() const { return count_; }
    // PC extra: the words of the offer (the global text 0x166 speaks of touching) for the device in use, and those on
    // screen changed with it
    static std::u16string prompt(const Game& g);
    void process(Game& g);
private:
    void doSkip(Game& g);
    ScriptProcess script_;                 // cScriptProcess: its wait
    int mission_ = 0;                      // +0xE8
    int32_t points_[3][3]{};               // +0xEC
    int headings_[3]{};                    // +0x110: degrees
    int count_ = 0;                        // +0x11C
    int current_ = -1;                     // +0x120: how far the last try got
    CallBack callback_;                    // +0x128
    bool displaying_ = false;              // +0x138
    bool available_ = false;               // +0x139
    std::u16string shown_;                 // PC extra: the words on screen, and whether they are its first
    bool reworded_ = false;
};
