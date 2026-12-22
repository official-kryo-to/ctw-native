// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include "doors.h"
#include "mission.h"
#include <string>
#include <vector>

class Game;

// Safehouse definitions, sale signs/pickups and owned-door markers. Setup keeps an owned marker hidden while
// the player is inside it. Saving retains its hidden Location, and the post-save check waits for the player to
// leave a four-unit XY circle before rearming setup. See safehouses-port.md for the full disassembly inventory.
// Not ported: the PDA save-slot app and Save's full AI-order/control/occupancy prerequisites (those native APIs
// are incomplete). The existing direct-slot save/door continuation remains partial. Its walk-out fade and
// control timing still need camera restore and entity-area cleanup dependencies.
// Not ported: active script-garage storage handlers and the sale app/control handoff (those subsystems are absent).
class Safehouses {
public:
    Safehouses();
    bool load(const std::string& dataDir);
    bool load(const std::vector<uint8_t>& bytes);
    void tick(Game& game);                  // nearby scan and the supported handler states, once a frame
    void forcePlayerStart(Game& game);      // the existing partial save/load continuation starts here
    bool busy() const { return state_ == kEntering || state_ == kSaving || state_ == kLeaving; }
    void reset();                           // native initialization state
    // The save app a safehouse opens (SaveSlot, and what else its menu can do from in there)
    bool saving() const { return state_ == kSaving; }
    bool atStash() const { return state_ == kSaving && stash_; }   // in there on a mission: his stash instead of the save
    // cSafehouseManager::SetLeaveSafehouseCallback: called when he has walked out. Only a safehouse he is near keeps it
    void setLeaveCallback(const CallBack& done) { if (active_ >= 0) left_ = done; }
    void slotSaved(Game& game);             // after its save: health, wanted level and six hours
    void slotLoaded(Game& game);            // after its load: he comes out of the loaded game's safehouse
    void leaveForNewGame(Game& game);       // before its new game: nobody walks out of the old one
    bool initializeGarageLocks(Game& game);
    void render(Game& game) const;
    void updateBlips(Game& game, bool on);
    int nearestOwned(const Game& game, bool secludedOnly) const;   // cSafehouseManager::FindNearestPlayerSafehouse
    void setNearestSafehouseBlipped(Game& game, bool on, bool secludedOnly);
    // false: stopped at an unavailable garage/achievement dependency before purchase side effects.
    bool purchase(Game& game, int index, bool free);
    void disable(Game& game, bool on);
    void setOnMission(Game& game, bool on);
    int count() const { return count_; }
    bool markerPos(int i, int32_t out[3]) const {
        if (!loaded_ || i < 0 || i >= count_) return false;
        out[0] = info_[i].marker[0]; out[1] = info_[i].marker[1]; out[2] = info_[i].marker[2];
        return true;
    }

private:
    enum State { kIdle, kWatching, kEntering, kSaving, kLeaving, kForSale, kBuyBoundary, kGarageBoundary,
                 kSetupOwned, kSaveCheck, kMarkerBoundary, kSaveRetry, kPlacementBoundary };
    struct Info {
        int32_t marker[3], heading, delivery[3], deliveryHeading, sign[3], signHeading;
        int32_t price, index, status, garage[3], type;
        uint32_t secluded;
    };
    struct SaleProp {
        int model = 0x20;
        int32_t position[3]{};
        int16_t heading = 0;
        uint16_t proofFlags = 0;
        bool targetable = true;
    };
    static_assert(sizeof(Info) == 80, "safehouse definition");
    void blip(Game& game, int i, bool on, bool nearest);
    void setupForSaleMarker(Game& game, bool on);
    void setupSaleProp();
    void buyCheck(Game& game);
    void setup(Game& game);
    void stopCallbacks();
    void cleanup(Game& game);
    void scan(Game& game);
    const Info& current() const { return info_[active_ >= 0 ? active_ : 0]; }
    bool setupDoorMarker(Game& game);       // false when the player is already inside the marker
    bool doorMarkerContains(const Game& game) const;
    void setupOwned(Game& game);            // supported owned Setup path, including its five-frame retry
    void saveCheck(Game& game);             // wait until the player leaves the four-unit circle before rearming
    bool inArea(const Game& game) const;    // Save's rectangle about the marker
    bool saveConditions(Game& game) const;  // Save's checks
    void save(Game& game, bool forced);     // Save
    void positionAtDoor(Game& game);        // supported fixed-point forced-entry placement
    void doSave(Game& game, bool forced);   // DoSave and the app's SaveSlot
    void walkOut(Game& game);               // WalkoutDelay .. SaveFinished

    State state_ = kIdle;
    bool forced_ = false;   // +0x2A8
    bool stash_ = false;
    CallBack left_;         // +0x298
    int waitFrames_ = 0;
    int checkWait_ = 0;     // owned setup/save retry and post-save check, in separate states
    ScriptCallbackOwner doorCallbacks_;
    DoorHandler door_;
    Info initial_[21]{}, info_[21]{};
    int32_t doorPos_[21][3]{}, doorHeading_[21]{}, saleOffset_[2]{}, doorOffset_[2]{};
    int32_t placementOffset_[2]{};
    bool placementLoaded_ = false;
    int count_ = 1, active_ = -1, nearest_ = -1, cursor_ = 0, managerWait_ = 0, saleWait_ = 0, buyWait_ = 0;
    bool loaded_ = false, saleMarker_ = false, disabled_ = false;
    bool saleVicinity_ = false, cleanupWatch_ = false;
    std::unique_ptr<SaleProp> saleProp_;
    uint32_t salePickup_ = 0;
    int32_t salePos_[3]{};
    friend struct SafehouseTestAccess;
};
