// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "script/tripskip.h"
#include "game.h"
#include "inputprompt.h"
#include "script/world.h"
#include <algorithm>
#include <cmath>

namespace {
// PDAImpl::AdvanceTimeForTrip: an hour (Q12) for every 1000 units of the way
void advanceTimeForTrip(Game& g, const int32_t to[3], const int32_t from[3]) {
    int64_t sum = 0;
    for (int k = 0; k < 3; ++k) {
        const int64_t d = (int32_t)((uint32_t)to[k] - (uint32_t)from[k]);
        sum += d * d;
    }
    const uint32_t distance = (uint32_t)std::sqrt((double)(uint64_t)sum);
    const int64_t hours = (int64_t)((uint64_t)distance << 32) / 4096000;
    TimeCycle& clock = g.world.timeCycle();
    clock.setTime(clock.time() + (uint32_t)((uint64_t)hours >> 20));
}
}

void TripSkip::launchMission(int id) {
    if (id == 0x3CB || id == 0x3DF) return;   // (second parts: they go on from the first's)
    displaying_ = available_ = false;
    if (id == mission_) {
        available_ = current_ != -1;
        return;
    }
    mission_ = id;
    count_ = 0;
    current_ = -1;
}

void TripSkip::add(const int32_t pos[3], int heading) {
    if (count_ > 2) return;
    for (int i = 0; i < count_; ++i)
        if (std::equal(pos, pos + 3, points_[i]) && headings_[i] == heading) return;
    std::copy(pos, pos + 3, points_[count_]);
    headings_[count_++] = heading;
}

std::u16string TripSkip::prompt(const Game& g) {
    std::u16string text = g.mainText(0x166);
    if (Host_ActiveDevice() == InputDevice::Touch) return text;
    const std::string name = InputPrompt(InputAction::TouchHelpBox, g.pcSettings);
    const std::u16string touch = u"Touch here";   // (what the English text begins with)
    if (text.compare(0, touch.size(), touch) == 0)
        text = u"Press " + std::u16string(name.begin(), name.end()) + text.substr(touch.size());
    return text;
}

// cTripSkip::DisplayingMessage: the box stays until it is touched or its 150 frames are over
void TripSkip::displayingMessage(Game& g, bool on) {
    if (on) {
        shown_ = prompt(g);
        reworded_ = false;
        g.hudText.displayHelp(shown_, 0, true, true, script_.callback([this, &g] { doSkip(g); }));
        script_.wait(0x96, [this, &g] { deactivate(g); });
    } else {
        deactivate(g);
    }
    displaying_ = on;
}

void TripSkip::process(Game& g) {
    if (!displaying_) return;
    const std::u16string words = prompt(g);
    if (words == shown_) return;
    g.hudText.help().remove(shown_);
    g.hudText.brief.remove(shown_);
    shown_ = words;
    reworded_ = true;
    g.hudText.displayHelp(shown_, 0, true, false, script_.callback([this, &g] { doSkip(g); }));
}

void TripSkip::deactivate(Game& g) {       // cTripSkip::Deactivate
    script_.stop();
    available_ = false;
    if (displaying_) {
        if (reworded_) g.hudText.help().remove(shown_);   // (its new words may still wait for the old to go)
        else g.hudText.deleteCurrentHelp();
    }
    displaying_ = false;
}

void TripSkip::doSkip(Game& g) {           // cTripSkip::DoSkip
    if (const CallBack cb = callback_; cb.valid()) cb.fn();
    deactivate(g);
}

// cTripSkip::Restore: the clock is on by the way there, and the player is there, out of his vehicle
void TripSkip::restore(Game& g) {
    if (current_ < 0 || current_ >= count_) return;   // (the original reads what is outside its three places)
    const int32_t* at = points_[current_];
    int32_t from[3];
    g.focus(from);
    advanceTimeForTrip(g, at, from);
    g.scriptWalk.on = false;               // Ped::ClearAllOrders
    script::ScriptPlayer{g}.WarpToPosition(at);
    g.player.setHeading((int16_t)(headings_[current_] * 0xB6));
    g.world.loadAllNow(at[0] / 4096.f, at[1] / 4096.f);   // (the port's streaming: the ground there before he is seen)
}
