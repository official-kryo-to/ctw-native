// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cScriptClock: a mission's deadline by the city's clock. It starts at the next quarter of an hour, reminds the player on
// the way, and calls the script when the time is up. Hours are Q12.
#pragma once
#include "mission.h"
#include "script/playerresprays.h"
#include <cstdint>

class Game;

namespace script {

class ScriptClock {
public:
    void Init(Game& g, int32_t duration);              // cScriptClock::Init(start, duration): start is never read
    void AddMessage(unsigned text, int32_t after);     // room for two
    void SetCallBack(const CallBack& expired) { expired_ = expired; }
    void Start(const CallBack& expired);
    void Cleanup();
    int32_t end() const { return end_; }               // +0xF8: when it is up
    void tick() { process_.tick(); if (g_) resprays_.tick(*g_); }
private:
    struct Message { bool active = false; unsigned text = 0; int32_t after = 0; };
    void kickOff();
    void monitor();
    void handleRespray();
    int32_t time() const;
    Game* g_ = nullptr;
    ScriptProcess process_;
    PlayerResprays resprays_;
    int32_t duration_ = 0, now_ = 0, start_ = 0, end_ = 0;   // +0xE8, +0xEC, +0xF0
    Message messages_[2];
    CallBack expired_;                                       // +0x138
};

}   // namespace script
