// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The accident on the way to the house in KEN_A11 (kena11::cAccidentScene, cAccidentCop): two wrecks in a closed road, three
// policemen by their cars, an ambulance and a fire engine that drive off when the player comes near.
#pragma once
#include "script/kena11_people.h"

namespace kena11 {

// A policeman who turns this way and that by his car. Hurt, his car hurt or taken, he has the player wanted and is let go of.
class AccidentCop : public Actor {
public:
    void create(Game& g, int which, const script::VehicleType& type);
    void cleanup();
    const script::Ped& ped() const { return ped_; }
    const script::Vehicle& car() const { return car_; }
private:
    void myCallbacks();
    void attackPlayer();
    void checkVehicle();
    void turnAround();
    void checkWantedRating();
    script::Ped ped_;          // +0xE8
    script::Vehicle car_;      // +0xF8
    int heading_ = 0;          // +0x108
    int turn_ = 0;             // +0x10C
    script::Area base_;        // +0x110
    bool leftBase_ = false;    // +0x120
};

class AccidentScene : public Actor {
public:
    void init(Game& g);
    void cleanup();
    void tick(Game& g);
    const script::Vehicle& wreck(int i) const { return wrecks_[i]; }
    const script::Vehicle& ambulance() const { return ambulance_; }
    const script::Vehicle& fireEngine() const { return fireEngine_; }
    const AccidentCop& cop(int i) const { return cops_[i]; }
private:
    void waitForTrigger();
    void createStuff();
    void startDoingThings();
    void fireEnginePreparesToLeave();
    void leaves(const script::Vehicle& vehicle, const int32_t to[3]);
    void ambulanceLeaves();
    void fireEngineLeaves();
    void vehiclesWander();
    script::Vehicle wrecks_[2];                          // +0xF8
    script::Vehicle ambulance_, fireEngine_;             // +0x118, +0x128
    AccidentCop cops_[3];                                // +0x138
    script::Ped ambulanceDriver_, fireEngineDriver_;     // +0x4B0, +0x4C0
    bool prop_ = false;                                  // +0x4D0
    script::VehicleType copCar_, ambulanceType_, fireEngineType_, wreckType_, lastType_;   // +0x4E0 to +0x500
    bool preparing_ = false;                             // +0x510
    bool cleaned_ = false;                               // +0x511
    script::Area roads_, near_;                          // +0x518, +0x528
};

}   // namespace kena11
