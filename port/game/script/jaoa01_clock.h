// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cScriptClock: a deadline on the game's own clock. It starts at the next quarter of an hour, warns twice on the way
// and calls the script once its time is over. Times are Q12 hours, as gTimeCycle keeps them.
// Not ported: PDAImpl::SetFlashingClock (cScriptClock::Start and cScriptClock::Cleanup: the port's PDA shows no clock
// that flashes towards the deadline)
#pragma once
#include "game.h"
#include "script/pursuit.h"
#include "script/world.h"
#include <algorithm>

namespace script {

// What cPlayer::WhenInVehicleBeingResprayed's list does: cVehicle::Respray raises it for the car the player is in
class PlayerResprays {
public:
    void when(Game& g, const CallBack& cb) {
        callbacks_.erase(std::remove_if(callbacks_.begin(), callbacks_.end(),
                                        [](const CallBack& c) { return !c.valid(); }), callbacks_.end());
        callbacks_.push_back(cb);
        if (::Vehicle* car = playersCar(g)) car->resprayedCallbacks.add(cb);
    }
    void tick(Game& g) {   // he is in another car: its resprays are what counts
        ::Vehicle* car = playersCar(g);
        const uint32_t uid = car ? car->uid : 0;
        if (uid && uid != car_) for (const CallBack& cb : callbacks_) if (cb.valid()) car->resprayedCallbacks.add(cb);
        car_ = uid;
    }
private:
    static ::Vehicle* playersCar(Game& g) {
        return g.playerCar >= 0 && g.playerCar < (int)g.cars.size() ? &g.cars[(size_t)g.playerCar] : nullptr;
    }
    std::vector<CallBack> callbacks_;
    uint32_t car_ = 0;
};

class Clock : public Process {
public:
    CallBack expired;            // +0x138
    bool showWarnings = true;    // +0x130

    void init(Game& g, PlayerResprays& resprays, int32_t duration) {   // cScriptClock::Init
        g_ = &g;
        resprays_ = &resprays;
        begun_ = now();
        const uint32_t part = (uint32_t)begun_ & 0xFFF;
        int32_t hour = begun_ >> 12;
        uint32_t quarter = 0;
        if (part < 0x400) quarter = 0x400;
        else if (part < 0x800) quarter = 0x800;
        else if (part > 0xBFF) ++hour;
        else quarter = 0xC00;
        start_ = (int32_t)(quarter | (uint32_t)hour << 12);   // (24:00 after 23:45: a time never reached, as in the original)
        duration_ = duration;
        end_ = start_ + duration;
        if (end_ >= kDay) end_ -= kDay;
        for (Warning& w : warnings_) w = {duration, 0, false};
        showWarnings = true;
    }
    void warn(int32_t at, unsigned text) {   // the first of the two that is free (+0x10C, +0x10D)
        for (Warning& w : warnings_) if (!w.set) { w = {at, text, true}; return; }
    }
    void start(const CallBack& done) {   // From cScriptClock::Start
        expired = done;
        setState([this] { kickOff(); });
    }
    void cleanup() { stop(); }           // From cScriptClock::Cleanup
    int32_t end() const { return end_; }   // +0xF8

private:
    static constexpr int32_t kDay = 0x18 << 12;
    struct Warning { int32_t at = 0; unsigned text = 0; bool set = false; };
    int32_t now() const { return (int32_t)g_->world.timeCycle().time(); }

    void kickOff() {   // cScriptClock::State_KickOff
        const int32_t time = now();
        const bool due = start_ < begun_ ? time >= 1 && time < begun_ : start_ < time;
        if (due) setState([this] { monitor(); });
        else wait(0x1E, [this] { kickOff(); });
    }
    void monitor() {   // cScriptClock::State_Monitor
        stop();
        int32_t time = now();
        if (time < start_) time += kDay;
        const int32_t gone = time - start_;
        if (gone >= duration_) {
            const CallBack done = expired;
            if (done.valid()) done.fn();
            cleanup();
            return;
        }
        for (Warning& w : warnings_) {
            if (!w.set || gone < w.at) continue;
            if (!g_->cutscene && showWarnings) HUD(*g_).DisplayObjective(w.text, 0xD2, false);
            w.set = false;
        }
        wait(0x1E, [this] { monitor(); });
        resprays_->when(*g_, process().call([this] { handleRespray(); }));
    }
    void handleRespray() {   // cScriptClock::HandleRespray
        stop();
        wait(0xB4, [this] { monitor(); });
    }

    PlayerResprays* resprays_ = nullptr;
    int32_t duration_ = 0, begun_ = 0, start_ = 0, end_ = 0;   // +0xE8, +0xEC, +0xF0, +0xF8 (+0xF4: the PDA's alone)
    Warning warnings_[2];                                      // +0xFC, +0x104, +0x10C
};

}   // namespace script
