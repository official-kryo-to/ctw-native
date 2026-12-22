// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include "events.h"
#include "game.h"
#include <algorithm>
#include <vector>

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

}   // namespace script
