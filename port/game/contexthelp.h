// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cContextHelp (gpContextHelp), the script that owns the help box: missions show their help through it
// (DisplayMissionHelpKey) and it holds the box (+0xE8) until the help's frames and a pause have passed. It makes
// the trip skip's offer too (script/tripskip.h). Its own tutorial hints (cContextHelp::ContextHelp after that: wanted
// level, health, e-mail, ...) are not ported; it stops there.
#pragma once
#include <functional>
#include <string>
#include "mission.h"

class Game;

class ContextHelp {
public:
    // DisplayMissionHelpKey(id, force, frames, overObjective, callback): the help unless it is showing already (its
    // timer restarts) or the screen is busy; true if it is (or was already) shown
    bool displayMissionHelpKey(Game& g, const std::u16string& text, bool force, unsigned frames, bool overObjective,
                               std::function<void()> callback = nullptr);
    // cContextHelp::DisplayHelp(id, frames, brief, callback): only while the box is free
    bool displayHelp(Game& g, const std::u16string& text, unsigned frames, std::function<void()> callback = nullptr);
    void clearHelp(Game& g);               // cContextHelp::ClearHelp
    void triggerTripSkipHelp(Game& g);     // cContextHelp::TriggerTripSkipHelp: it starts looking for a safe moment
    bool locked() const { return locked_; }

private:
    bool isSafeForHelp(Game& g, bool ignoreCurrent, bool overObjective) const;   // IsSafeForHelp
    void postHelpPause(Game& g, bool loop, unsigned frames);   // PostHelpPause
    void loopHelp(Game& g);                // LoopHelp
    void contextHelp(Game& g);             // ContextHelp: the lock goes (the hints after it are not ported)
    bool tripSkipDue(const Game& g) const; // a mission runs, and it can be offered and is not yet
    bool displayTripSkipHelp(Game& g);     // DisplayTripSkipHelp
    ScriptProcess script_;                 // cScriptProcess<cContextHelp, 10>: its waits go through gEventManager
    bool locked_ = false;                  // +0xE8
};
