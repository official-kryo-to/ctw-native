// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// PC extra: the game's texts that tell the player to touch something, worded for the device in use. libGame.so has one
// wording for all devices (none of its reads of cOSWGamepad's active flag picks another string), so the keyboard's and
// the controllers' come from one table (devicetext.cpp) keyed by text file and id, with the controls named by InputPrompt:
// rebound keys and the controller's brand show. Touch keeps the original's words, and so does a language the table's
// English is not found in.
// Everything that holds, compares or queues a string keeps the original's; Shown is for the moment it is drawn.
#pragma once
#include "inputprompt.h"
#include <cstddef>
#include <string>
#include <vector>

class GxtFile;

namespace DeviceText {

// The strings of e_<file>.gxt, loaded: ids from 0 in "main", from 0x52F in the others. A file added again replaces itself.
void Add(const std::string& file, const std::vector<std::u16string>& strings);
void Add(const std::string& file, const GxtFile& gxt);

// What to show for one of the game's strings (its 0xFEFE and 0xFEFF arguments filled in or not)
std::u16string Shown(const std::u16string& original);
std::u16string Shown(const std::u16string& original, const PcSettings& settings, const InputNames& names);
// Goes up when Shown may answer differently: another device, brand, layout or key, or more strings
unsigned Revision();

// The port's own lines
enum class Hint { PdaOpenApp, PdaHome, PdaMap, PdaStats, PdaSettings, PdaSaves, PdaConfirm, PdaBrief, GrabStash, Count };
std::string HintText(Hint hint);
std::string HintText(Hint hint, const PcSettings& settings, const InputNames& names);

// Whose keys and layout the names come from, while it lives (the game's); the defaults without one
struct Settings {
    explicit Settings(const PcSettings& settings);
    ~Settings();
    Settings(const Settings&) = delete;
    Settings& operator=(const Settings&) = delete;
private:
    const PcSettings* mine_;
};

// For the tests: the table's file and id of each row, and whether its words are in that string
struct RowId { const char* file; int id; };
std::vector<RowId> Rows();
bool Matches(const std::string& file, int id, const std::u16string& original);
}
