// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cRoute as KEN_A10's scenes use it: a car or a ped driven or walked from point to point, the next one once it is within
// the radius of the last. Over when it dies, or at the last point: then its script is told.
#pragma once
#include "script/ped.h"
#include "script/pursuit.h"
#include "script/vehicle.h"

namespace kena10 {

class Route : public script::Process {
public:
    using Points = const int32_t (*)[2];
    void set(Game& g, const script::Vehicle& car, Points points, int count, std::function<void()> finished);
    void set(Game& g, const script::Ped& ped, Points points, int count, bool running, std::function<void()> finished);
    void start();   // from the first point
    void end();     // cRoute::End
    void tick() { poll(); }
    bool ended() const { return ended_; }
    int point() const { return index_; }
private:
    void arm(Game& g, Points points, int count, int32_t radius, std::function<void()> finished);
    void update();
    void nextPoint();
    bool alive() const { return isPed_ ? ped_.IsValid() && ped_.IsAlive() : car_.IsValid() && car_.IsAlive(); }
    script::EntityRef mover() const {
        return isPed_ ? script::EntityRef::ped(ped_.uid()) : script::EntityRef::vehicle(car_.uid());
    }
    script::Vehicle car_;             // +0xF0 / +0x100: what is moved
    script::Ped ped_;
    script::Area area_;               // the circle round the point it is on its way to
    Points points_ = nullptr;         // +0x198
    int count_ = 0, index_ = 0;       // +0x1A0, +0x130
    int32_t radius_ = 0;              // +0x1A8
    bool isPed_ = false, running_ = false, ended_ = true;
    std::function<void()> finished_;  // +0x110
};

}   // namespace kena10
