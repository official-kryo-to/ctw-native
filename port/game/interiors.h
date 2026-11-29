// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include <cstdint>
#include <array>
#include <string>
#include <vector>
#include "world/collision.h"

class Game;

struct InteriorTables {
    // Init's five position/travel pairs, DoSetup's two offsets, SetupDoorMarkers' two offsets.
    int32_t pairs[9][2]{};
    bool loaded = false;
    bool load(const std::vector<uint8_t>& bytes);
    bool load(const std::string& dataDir);
};

// The script-owned sliding doors and building interiors.
class InteriorHandler {
public:
    struct DoorInfo {
        int32_t count = 0, model[2]{}, position[2][3]{}, heading[2]{}, travel[2][3]{};
        bool locked = false;
    };
    void init(Game& game, int group, const DoorInfo& info);
    void tick(Game& game);
    void cleanup(Game& game);
    void render(Game& game) const;
    bool active() const { return active_; }
private:
    friend struct InteriorTestAccess;
    struct Area {
        int32_t centre[3]{}, half[3]{};
        bool valid = false;
        bool contains(const int32_t p[3], int32_t inset = 0) const;
    };
    enum Event { kDoor, kSwap, kCleanup };
    struct Watch { const Area* area; int action; bool was; Event event; };
    void setupDoors(Game& game, bool on);
    void doSetup(Game& game);
    void setDefaultCallbacks(Game& game);
    void doorToggle(Game& game);
    void swapToggle(Game& game);
    void animateDoors(Game& game);
    void setupDoorMarkers(Game& game, bool on);
    void placeDoor(Game& game, int i);
    void offset(int i, const int32_t local[3], int32_t out[3]) const;
    DoorInfo info_;
    bool active_ = false, inside_ = false;
    friend class ScriptSwaps;
    int group_ = 0, state_ = 0, insideState_ = 1;
    Collision::Prop doors_[2]{};
    bool valid_[2]{};
    Area areas_[2][2];
    std::vector<Watch> watches_;
    bool vehicleWatch_ = false, hadVehicle_ = false, animatePending_ = false;
    int32_t cleanupCentre_[3]{};
    int32_t base_[2][3]{};
};
