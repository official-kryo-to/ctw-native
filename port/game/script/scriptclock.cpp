// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "script/scriptclock.h"
#include "game.h"
#include "script/world.h"

namespace script {

int32_t ScriptClock::time() const { return (int32_t)g_->world.timeCycle().time(); }

void ScriptClock::Init(Game& g, int32_t duration) {
    g_ = &g;
    now_ = time();
    const uint32_t part = (uint32_t)now_ & 0xFFF;
    int32_t hour = now_ >> 12;
    uint32_t quarter = part < 0x400 ? 0x400 : part < 0x800 ? 0x800 : 0xC00;
    if (part > 0xBFF) { quarter = 0; ++hour; }
    start_ = (int32_t)(quarter | (uint32_t)hour << 12);
    duration_ = duration;
    end_ = start_ + duration;
    if (end_ >= 0x18000) end_ -= 0x18000;
    for (Message& m : messages_) m = {false, 0, duration};
}

void ScriptClock::AddMessage(unsigned text, int32_t after) {
    for (Message& m : messages_) if (!m.active) { m = {true, text, after}; return; }
}

// Not ported: PDAImpl::SetFlashingClock (the PDA's clock flashes over the last quarter of an hour; the port's has no such
// window), here and in Cleanup
void ScriptClock::Start(const CallBack& expired) {
    expired_ = expired;
    process_.stop();
    kickOff();
}

void ScriptClock::Cleanup() { process_.stop(); }

// cScriptClock::State_KickOff: until the quarter has struck. (Started after 23:45 it is to begin at 24:00, which no
// clock shows: it never does.)
void ScriptClock::kickOff() {
    const int32_t t = time();
    const bool struck = start_ < now_ ? t >= 1 && t < now_ : start_ < t;
    if (!struck) { process_.wait(0x1E, [this] { kickOff(); }); return; }
    process_.stop();
    monitor();
}

// cScriptClock::State_Monitor
void ScriptClock::monitor() {
    process_.stop();
    int32_t t = time();
    if (t < start_) t += 0x18000;
    const int32_t elapsed = t - start_;
    if (elapsed >= duration_) {
        const CallBack expired = expired_;
        if (expired.valid()) expired.fn();
        Cleanup();
        return;
    }
    for (Message& m : messages_) {
        if (!m.active || elapsed < m.after) continue;
        if (!g_->cutscene) HUD(*g_).DisplayObjective(m.text, 0xD2, false);
        m.active = false;
    }
    process_.wait(0x1E, [this] { monitor(); });
    resprays_.when(*g_, process_.call([this] { handleRespray(); }));
}

// cScriptClock::HandleRespray: the hours a respray takes are not held against him for 180 frames
void ScriptClock::handleRespray() {
    process_.stop();
    process_.wait(0xB4, [this] { monitor(); });
}

}   // namespace script
