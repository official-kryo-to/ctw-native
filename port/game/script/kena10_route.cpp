// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "script/kena10_route.h"
#include "game.h"

namespace kena10 {

void Route::arm(Game& g, Points points, int count, int32_t radius, std::function<void()> finished) {
    g_ = &g;
    points_ = points;
    count_ = count;
    index_ = 0;
    radius_ = radius;
    finished_ = std::move(finished);
    ended_ = true;
}

void Route::set(Game& g, const script::Vehicle& car, Points points, int count, std::function<void()> finished) {
    arm(g, points, count, 0x5000, std::move(finished));
    isPed_ = false;
    car_ = car;
}

// Not ported: cRoute's own ped goto flags 0x23000000 (iAITask bits the port's cGotoTargetOnFoot does not take)
void Route::set(Game& g, const script::Ped& ped, Points points, int count, bool running, std::function<void()> finished) {
    arm(g, points, count, 0x2000, std::move(finished));
    isPed_ = true;
    running_ = running;
    ped_ = ped;
}

void Route::start() {
    ended_ = false;
    index_ = 0;
    setState([this] { update(); });
}

void Route::update() {   // cRoute::Update
    if (ended_) return;
    if (!alive()) { end(); return; }
    const int32_t at[3] = {points_[index_][0], points_[index_][1], 0};
    area_.SetToCircularArea(*g_, at, radius_);
    if (isPed_) {
        ped_.SetGoTo(at, 0);
        ped_.SetWalking(!running_);
        ped_.SetRunning(running_);
        ped_.WhenDead(process().call([this] { end(); }));
    } else {
        car_.SetGoTo(at, false, false, 0x20000060, 0x1000, 0x1000);
        car_.WhenDead(process().call([this] { end(); }));
    }
    if (area_.Contains(*g_, mover())) { nextPoint(); return; }
    script::WhenEnters(*g_, mover(), area_, process().call([this] { nextPoint(); }));
}

void Route::nextPoint() {   // cRoute::NextPt, and cRoute::RouteFinished at the last one
    if (index_ + 1 < count_) {
        ++index_;
        setState([this] { update(); });
        return;
    }
    const std::function<void()> finished = finished_;
    end();
    if (finished) finished();
}

void Route::end() {
    if (ended_) return;
    stop();
    if (car_.IsValid()) car_.Release();
    if (ped_.IsValid()) ped_.Release();
    area_.Delete();
    ended_ = true;
}

}   // namespace kena10
