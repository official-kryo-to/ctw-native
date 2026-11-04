// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include "doors.h"
#include <string>
#include <vector>

class Game;

// Safehouse definitions and the nearby handler. The existing save path started with the apartment KEN_A01 gives
// (Init's first entry: its marker at (377.63, 22.86), facing -90 degrees; kena01's
// cCutscene_AtSafehouse_Sequence::TidyUpEndOfSafehouse buys it, WorldImpl::PurchaseSafehouse). Once it is owned and
// no mission runs, its door has a marker (SetupDoorMarker: HUDImpl::AddBlip(door, representation 5) pointed in,
// radius 3, ChangeBlipStyle palette 11 (green), style 2). Walking into it on foot, standing and facing the door
// (within 60 degrees) saves (Save): the cutscene starts, the marker turns style 3, cDoorHandler walks the player in,
// DoSave makes it the current safehouse and saves, WalkoutDelay walks him out again (cDoorHandler, Leave) and
// SaveFinished fades the screen in over 30 frames. A loaded game starts there the same way (ForcePlayerStart: put at
// the door, PutPlayerAtSafehouseDoor, then the walk out).
// Not ported: the PDA's safehouse app (PDAImpl::ActivateSafeHouseApp) that DoSave opens, where the player picks
// the slot (cPauseLoadSaveDelApp::SaveSlot) - the save goes to the slot used last, else slot 0, with what SaveSlot
// does in a safehouse (health to 0x7F, no wanted level, the clock 6 hours on). The other definitions, sale props,
// markers, generic pickups and radar selection are loaded from safehouse_tables.bin. Not ported: script-garage
// locks/storage and the sale app/control handoff; buying stops at those boundaries. (SaveWalkOut prints the zone's name, HUDImpl::PrintText into m_InfoTextQueue, and
// calls SaveFinished, whose ClearAllPrintTexts empties that queue again at once: it is never seen.)
class Safehouses {
public:
    Safehouses();
    bool load(const std::string& dataDir);
    bool load(const std::vector<uint8_t>& bytes);
    void tick(Game& game);                  // nearby scan and the supported handler states, once a frame
    void forcePlayerStart(Game& game);      // cSafehouseHandler::ForcePlayerStart: a loaded game starts here
    bool busy() const { return state_ == kEntering || state_ == kSaving || state_ == kLeaving; }
    void reset();                           // native initialization state
    void render(Game& game) const;
    void updateBlips(Game& game, bool on);
    void setNearestSafehouseBlipped(Game& game, bool on, bool secludedOnly);
    // false: stopped at the unported script-garage dependency, before applying any purchase side effect.
    bool purchase(Game& game, int index, bool free);
    void disable(Game& game, bool on);

private:
    enum State { kIdle, kWatching, kEntering, kSaving, kLeaving, kForSale, kBuyBoundary, kGarageBoundary };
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
    void cleanup(Game& game);
    void scan(Game& game);
    const Info& current() const { return info_[active_ >= 0 ? active_ : 0]; }
    void setupDoorMarker(Game& game);       // SetupDoorMarker
    bool inArea(const Game& game) const;    // Save's rectangle about the marker
    bool saveConditions(Game& game) const;  // Save's checks
    void save(Game& game, bool forced);     // Save
    void doSave(Game& game, bool forced);   // DoSave and the app's SaveSlot
    void walkOut(Game& game);               // WalkoutDelay .. SaveFinished

    State state_ = kIdle;
    bool forced_ = false;   // +0x2A8
    int waitFrames_ = 0;
    int checkWait_ = 0;     // SaveCheck's 10 frames
    DoorHandler door_;
    Info initial_[21]{}, info_[21]{};
    int32_t doorPos_[21][3]{}, doorHeading_[21]{}, saleOffset_[2]{};
    int count_ = 1, active_ = -1, nearest_ = -1, cursor_ = 0, managerWait_ = 0, saleWait_ = 0;
    bool loaded_ = false, saleMarker_ = false, disabled_ = false;
    std::unique_ptr<SaleProp> saleProp_;
    uint32_t salePickup_ = 0;
    int32_t salePos_[3]{};
    friend struct SafehouseTestAccess;
};
