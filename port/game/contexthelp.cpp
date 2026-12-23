// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "contexthelp.h"
#include "game.h"

// IsSafeForHelp: not in a cutscene, with the screen neither black nor fading, no help showing (unless that is
// ignored), the player not being wasted or busted, and no objective on screen (unless the help may go over it)
bool ContextHelp::isSafeForHelp(Game& g, bool ignoreCurrent, bool overObjective) const {
    if (g.cutscene) return false;                                       // CameraImpl::IsCutsceneRunning
    if ((g.screenFade.level() & ~0xFFF) == 0x10000) return false;       // IsScreenFaded(true, false)
    if (g.screenFade.fading()) return false;                            // IsScreenFading(true, false)
    if (g.hudText.currentHelp() && !ignoreCurrent) return false;
    if (g.deathArrestExecuted()) return false;                          // HasDeathArrestBeenExecuted
    return !g.hudText.isObjectiveBeingDisplayed() || overObjective;
}

// PostHelpPause: cScriptProcessBase::Stop, so what the script was waiting for is dropped; with frames, a
// TimerImpl::Wait of that many frames (then DoShortPause), or of 90 (then LoopHelp). The wait is the event manager's:
// it runs in the cEventManager::Process of the frame it falls due in. Not ported: the watches it registers
// (ScriptPlayer::WhenBusted, Entity::WhenDead, ScriptPlayer::WhenHasCheated, ScriptPlayer::WhenCantPickupWeapon) and
// what they show (the port has no cheats and no wanted/busted cutscene to start)
void ContextHelp::postHelpPause(Game& g, bool loop, unsigned frames) {
    script_.stop();
    if (tripSkipDue(g) && isSafeForHelp(g, true, true) && displayTripSkipHelp(g)) return;
    if (!frames) return;
    if (loop) script_.wait(0x5A, [this, &g] { loopHelp(g); });
    else script_.wait((int)frames, [this, &g] { postHelpPause(g, true, 0xF0); });   // DoShortPause
}

// LoopHelp: cScriptProcessBase::Stop, then SetState(ContextHelp) when it is safe, else SetState(DoShortPause)
void ContextHelp::loopHelp(Game& g) {
    script_.stop();
    if (isSafeForHelp(g, false, false)) contextHelp(g);
    else postHelpPause(g, true, 0xF0);   // DoShortPause
}

void ContextHelp::contextHelp(Game& g) {
    script_.stop();
    locked_ = false;
    if (tripSkipDue(g)) displayTripSkipHelp(g);
}

bool ContextHelp::tripSkipDue(const Game& g) const {   // (WorldImpl::IsMissionActive)
    return (g.mission || g.actStructure.onMission()) && g.tripSkip.available() && !g.tripSkip.displaying();
}

bool ContextHelp::displayTripSkipHelp(Game& g) {
    if (!isSafeForHelp(g, true, true)) return false;
    locked_ = true;
    g.hudText.displayHelp(TripSkip::prompt(g), 0x258, true, true);
    g.tripSkip.displayingMessage(g, true);
    postHelpPause(g, false, 0x258);
    return true;
}

void ContextHelp::triggerTripSkipHelp(Game& g) {
    if (locked_) g.hudText.clearHelp();
    loopHelp(g);
}

bool ContextHelp::displayMissionHelpKey(Game& g, const std::u16string& text, bool force, unsigned frames,
                                        bool overObjective, std::function<void()> callback) {
    const std::u16string* current = g.hudText.currentHelp();
    if (current && *current == text) {   // showing already: its timer from the start
        g.hudText.resetCurrentHelpTimer();
        postHelpPause(g, false, 0xF0);
        return true;
    }
    if (!overObjective && g.hudText.isObjectiveBeingDisplayed()) return false;
    if (!force) return displayHelp(g, text, frames, std::move(callback));
    if (!isSafeForHelp(g, true, overObjective)) return false;
    locked_ = true;
    g.hudText.displayHelp(text, frames, true, true, std::move(callback));   // HUDImpl::DisplayHelp(id, 2, frames, ..)
    postHelpPause(g, false, frames);
    return true;
}

bool ContextHelp::displayHelp(Game& g, const std::u16string& text, unsigned frames, std::function<void()> callback) {
    if (locked_) return false;
    if (!isSafeForHelp(g, false, false)) {
        postHelpPause(g, true, 0xF0);
        return false;
    }
    locked_ = true;
    g.hudText.displayHelp(text, frames, true, true, std::move(callback));
    postHelpPause(g, false, frames);
    return true;
}

void ContextHelp::clearHelp(Game& g) {
    if (!locked_) return;
    g.hudText.clearHelp();
    postHelpPause(g, true, 0xF0);
}
