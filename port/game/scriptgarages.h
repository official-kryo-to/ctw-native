// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class Garages;

// Typed script garage definitions and their lock/position-list operations. These are separate from the
// physical door manager. Not ported: CheckGarages, the two vehicle-storage handlers and car preserver
// (their vehicle/control/resource dependencies are incomplete). An operation requiring them returns false
// before mutation; an inactive garage can still be locked/unlocked exactly. See scriptgarages-port.md.
class ScriptGarages {
public:
    bool load(const std::string& dataDir, const Garages& physical);
    bool load(const std::vector<uint8_t>& bytes, const Garages& physical);
    int count() const { return count_; }
    bool ready() const { return ready_; }
    int closest(const int32_t pos[3], bool includeActive, bool includeLocked, int type, uint32_t limit) const;
    int forSafehouse(const int32_t pos[3]) const;
    bool canSetSafehouseLock(const int32_t pos[3], bool locked) const;
    bool setSafehouseLock(const int32_t pos[3], bool locked);
    bool lockAllSafehouses();
    // For the mission scripts: the door (an index into Garages) of the closest garage of a type (4: any), -1 none; and
    // the same only where the script's position is at it (lockTarget's distance)
    int closestPhysical(const int32_t pos[3], int type) const;
    // For script::MissionGarages, which has the live handlers of the mission garages: the garage of a type (4: any) at a
    // position, -1 none; its lock and its place on the list of the garages to look at; all of them locked; and the look
    // itself (cPositionList::Update), which says which of them the player has come near or left
    int missionGarage(const int32_t pos[3], int type) const { return lockTarget(pos, type); }
    int physicalOf(int id) const { return records_[id].physical; }
    void setHandler(int id, int handler) { records_[id].handler = handler; }
    bool setMissionLock(const int32_t pos[3], bool locked);
    void lockAllMission();
    // From GarageManager::SetGaragesFree, for the Pay 'n' Sprays he comes near to from now on (a GarageHandler takes the
    // flag, +0x180, as it is given its garage), and whether the one he is at costs nothing.
    // Not ported: its second flag, the free bombs (the port has no bomb shop)
    void setFree(bool respray) { freeRespray_ = respray; }
    bool resprayFree(int id) const { return records_[id].free; }
    void updateMission(const int32_t player[3], const std::function<void(int)>& enters, const std::function<void(int)>& leaves);

private:
    struct Record {
        int physical = -1, type = 0, handler = -1;
        bool locked = false;
        bool free = false;     // (its GarageHandler's +0x180)
        int32_t centre[3]{};
    };
    struct Position {
        int32_t x = 0, y = 0;
        int16_t z = 0;
        uint8_t id = 0, flag = 0;
    };
    static_assert(sizeof(Position) == 12, "packed script position");
    int add(const int32_t pos[3], int type, const Garages& physical);
    void addPosition(const int32_t pos[3]);
    int positionIndex(int id) const;
    bool canRemove(int id) const;
    void remove(int id);
    void reinstate(int id);
    int lockTarget(const int32_t pos[3], int type = 0) const;
    std::array<Record,27> records_{};
    std::array<Position,27> positions_{};
    int count_ = 0;
    uint8_t total_ = 0, active_ = 0;
    uint16_t cursor_ = 0;
    bool freeRespray_ = false;   // GarageManager +0xE9C
    bool ready_ = false;
    friend struct ScriptGarageTestAccess;
};
