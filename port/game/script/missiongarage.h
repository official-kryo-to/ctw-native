// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The mission garages at work: the part of GarageManager that gives a garage in range a GarageHandler, and what that
// handler does for a garage of type 3. An unlocked one opens for the player's car in front of it, takes the controls once
// he is inside, drives him in, stops the car on its spot, shuts the door (unless a script holds it open) and tells the
// script. WorldImpl's calls (script/world.h) lock, open and watch it.
#pragma once
#include "events.h"
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

class Game;

namespace script {

class Vehicle;

class MissionGarages {
public:
    MissionGarages();
    ~MissionGarages();
    void update(Game& g);                                             // once a frame
    bool setLocked(Game& g, const int32_t by[3], bool locked);        // false: no mission garage there
    void lockAll(Game& g);
    void setOpenForCutscene(Game& g, const int32_t by[3], bool open);
    bool setCallBack(Game& g, const int32_t by[3], const CallBack& done, const Vehicle& vehicle, const CallBack& closing);
    bool handles(int id) const { return handlers_.count(id) != 0; }   // by its place among the script garages
private:
    struct Handler;
    void enters(Game& g, int id);
    void leaves(Game& g, int id);
    std::map<int, std::unique_ptr<Handler>> handlers_;
    std::vector<std::unique_ptr<Handler>> gone_;   // (one may be let go from inside its own callback)
    int wait_ = 1;
};

}   // namespace script
