// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include <cstdint>

class Game;
class SaveGame;

// The trade goods and who holds them (cTradeItem, ccTradeInventory and gTradeManager's inventories). The scripts'
// PDAImpl wrappers forward to these routines unchanged: AddCommodityToPlayerInventory is addPlayerInventory,
// GetStashInventoryCommodityInfo stashInventory and so on. A commodity is named by the main text id of its name.
struct TradeItem {
    uint16_t nameId;       // +0 (e_main.gxt)
    uint16_t stdPrice;     // +4
    uint16_t size;         // +6: the room one takes
    uint8_t sprite;        // +8 (SS_Trade)
    uint8_t tier;          // +0xA: 0 downers and acid, 1 weed and ecstasy, 2 coke and heroin
    bool allowed = true;   // +0xB: may be traded
};

// ccTradeInventory: six slots, one per item, the room they take and the room there is, kept in the save game's
// script section as six {id, quantity, price} halfword triples.
class TradeInventory {
public:
    static constexpr int kSlots = 6;
    struct Slot {
        TradeItem* item = nullptr;
        uint16_t quantity = 0, price = 0;   // price: the average paid for one
    };
    TradeInventory(TradeItem (&items)[kSlots], uint8_t* saved);   // empty; load() fills it
    void addItem(const TradeItem& item, uint32_t quantity, uint32_t price);   // AddItem (no room is checked)
    void removeItem(const TradeItem& item, uint32_t quantity);                // RemoveItem (at most what is held)
    Slot* find(const TradeItem& item);                                        // GetItem(cTradeItem *)
    Slot& slot(uint32_t i) { return slots_[i]; }                              // GetItem(uint)
    uint32_t currStorage() const { return current_; }
    uint32_t maxStorage() const { return max_; }
    void setMaxStorage(uint32_t max) { max_ = (uint16_t)max; }
    void empty();                                                             // the slots and the room taken
    void load();                                                              // Load: adds what is saved
    void save() const;                                                        // Save
    void clear(bool saveIt);                                                  // Clear

private:
    Slot slots_[kSlots];
    uint16_t current_ = 0;      // +0x60
    uint16_t max_ = 0xC350;     // +0x62
    TradeItem* items_;
    uint8_t* saved_;            // +0x68
};

class TradeManager {
public:
    enum Item : uint32_t {   // the commodities' ids
        kHeroin = 0x450, kCoke = 0x452, kEcstasy = 0x44C, kWeed = 0x44E, kDowners = 0x448, kAcid = 0x44A
    };
    explicit TradeManager(SaveGame& save);
    TradeManager(const TradeManager&) = delete;
    TradeManager& operator=(const TradeManager&) = delete;

    TradeInventory& player() { return player_; }
    TradeInventory& stash() { return stash_; }
    TradeItem* itemById(uint32_t id);    // GetTradeItemById (null for an unknown id)

    void addPlayerInventory(uint32_t id, uint32_t quantity, uint32_t price);
    void addStashInventory(uint32_t id, uint32_t quantity, uint32_t price);
    // buyIn: the goods paid for a buy-in, counted as lost to it at the price they were bought for
    // (PDAImpl::RemoveCommodityFromPlayerInventory's bool)
    void removePlayerInventory(uint32_t id, uint32_t quantity, bool buyIn = false);
    void removeStashInventory(uint32_t id, uint32_t quantity);
    // How many are held and the average price paid, either null; false (and zeros) for an unknown commodity
    bool playerInventory(uint32_t id, uint32_t* quantity, uint32_t* price);
    bool stashInventory(uint32_t id, uint32_t* quantity, uint32_t* price);
    void setPlayerCapacity(uint32_t n) { player_.setMaxStorage(n); }   // PDAImpl::SetPlayerCommodityCapacity
    void setStashCapacity(uint32_t n) { stash_.setMaxStorage(n); }     // PDAImpl::SetStashCommodityCapacity

    void deathArrestClearInventory(Game& game);   // the police take what the player carries
    void reset();                                 // Reset: both inventories emptied, the save data left alone
    void loadInventory();                         // LoadInventory

private:
    static bool info(TradeInventory& from, const TradeItem* item, uint32_t* quantity, uint32_t* price);
    // The trade stats: seven days' records in the stats section, today's first
    enum StatsRecord { kConfiscated = 0x34, kLostToBuyIns = 0x38 };
    void addToday(int field, uint32_t value);

    TradeItem items_[TradeInventory::kSlots];
    uint8_t* tradeStats_;   // +0x260
    TradeInventory player_, stash_;   // +0x158, +0x1C8
};
