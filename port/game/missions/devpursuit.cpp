// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// A dev-menu entry, not a mission of the game: kena05's attacker (kena05::cAIAttacker: Start's wait of 0xD2 frames and
// Callback_Create's cPretendCopCar) on its own, and that mission's cPursuitMonitor (300 frames, 150 units) on its car. It
// runs until the attacker's car has been lost, or until the dev menu stops it.
#include "game.h"
#include "script/pursuit.h"

namespace {
class DevPursuit : public Mission {
public:
    int id() const override { return -1; }   // (none of the game's)
    void start(Game& game) override {
        game_ = &game;
        monitor_.lostFrames = 300;
        monitor_.distance = 150;
        monitor_.onLost = [this] { car_.end(); finish(); };
        wait(0xD2, [this] {
            car_.setAutoCreate(*game_, 0x55, 0xE, 2, 0x5A, false);
            car_.setBurstTime(0xF);
            car_.setFireChance(0x1E);
            car_.setWeapon(5);
        });
    }
protected:
    void onFrame(Game& game) override {
        car_.tick(game);
        if (car_.vehicleUid() != watched_) {
            watched_ = car_.vehicleUid();
            if (watched_) monitor_.start(game, watched_, true);
        }
        monitor_.tick(game);
    }
private:
    Game* game_ = nullptr;
    uint32_t watched_ = 0;
    script::PretendCopCar car_;
    script::PursuitMonitor monitor_;
};
}

std::unique_ptr<Mission> Mission_Create_devpursuit() { return std::make_unique<DevPursuit>(); }
