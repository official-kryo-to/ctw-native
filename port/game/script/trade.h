// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include <cstdint>
#include <functional>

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
    uint8_t tier;          // +0xA: 0 weed and downers, 1 ecstasy and acid, 2 coke and heroin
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
        kHeroin = 0x450, kCoke = 0x452, kEcstasy = 0x44C, kAcid = 0x44E, kWeed = 0x448, kDowners = 0x44A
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

    // What is on the table with a dealer (cOffer): the player's goods for sale, and the dealer's
    enum Side : uint8_t { kPlayerOffers, kDealerOffers };
    struct Offer {
        uint16_t price = 0, quantity = 0;
        TradeInventory::Slot* slot = nullptr;   // the player's offers: his inventory's slot, with what he paid
        uint8_t item = 0;                       // +0x10: the index of the commodity
        Side side = kPlayerOffers;              // +0x11
        bool boughtHere = false;                // +0x12
    };
    Offer& offer(Side side, uint32_t i) { return offers_[side][i]; }
    const TradeItem& item(const Offer& o) const { return items_[o.item]; }

    // A script sets the dealer's goods, then starts the trade:
    bool allowTrade(uint32_t id, bool allowed);                    // PDAImpl::AllowTradeCommodity
    bool setStdPrice(uint32_t id, uint32_t price);                 // PDAImpl::SetStandardPrice
    bool clearTrades();                                            // PDAImpl::ClearAllTrades: both sides' offers
    bool addTrade(uint32_t id, uint32_t quantity, uint32_t price); // PDAImpl::AddTradeCommodity: for the dealer to sell
    bool getTrade(uint32_t id, uint32_t* quantity, uint32_t* price);   // PDAImpl::GetTradeCommodityInfo: what is left
    // PDAImpl::ActivateTradeApp: opens the trade app; done is called when the player leaves it (at once when the PDA or
    // a minigame is up). With a goal, the trade ends once goalQuantity of the commodity goalItem have changed hands.
    void startTrading(Game& game, std::function<void()> done, int dealerId, int style, uint32_t goalItem = 0,
                      uint32_t goalQuantity = 0);
    bool isTrading() const { return trading_; }
    bool tradeDone() const { return tradeDone_; }   // (+0x25C) something was bought or sold in the last trade
    void endTrading(Game& game);                    // EndTrading: the PDA is back on the HUD
    int dealer() const { return dealerId_; }
    // PDAImpl::SetActivePdaTutorial's number (3: none). During a tutorial the prices are not drawn at random.
    // Not ported: the tutorials' steps on the screen (cBaseTradeApp::ProcessTradeTutorial, cPdaHelpManager's scripts)
    void setActivePdaTutorial(int n) { tutorial_ = n; }
    int activePdaTutorial() const { return tutorial_; }

    // The trade app's side of it
    void openTrade();                                         // cTradeApp::Init: the dealer's buying prices
    uint32_t mostFor(const Game& game, const Offer& o) const; // cTradeApp::InitQuantity: the most that can change hands
    uint32_t referencePrice(const Offer& o) const;            // what it cost him, or what the market asks
    bool transfer(Game& game, Offer& o, uint32_t quantity);   // cTradeApp::Transfer: true when the goal is reached

    void deathArrestClearInventory(Game& game);   // the police take what the player carries
    void reset();                                 // Reset: both inventories emptied, the save data left alone
    void loadInventory();                         // LoadInventory

private:
    static bool info(TradeInventory& from, const TradeItem* item, uint32_t* quantity, uint32_t* price);
    // The trade stats: seven days' records in the stats section, today's first
    enum StatsRecord { kProfit = 0, kOutgoings = 0x18, kIncome = 0x24, kTraded = 0x30, kConfiscated = 0x34, kLostToBuyIns = 0x38 };
    void addToday(int field, uint32_t value);

    void addOffer(Side side, const TradeItem& item, uint32_t quantity, uint32_t price);
    bool doTrade(Game& game, Offer& o, uint32_t quantity, uint32_t price);
    int setupDealerPrice(const Offer& o);
    void addOfferToDealer(const Offer& o, uint32_t quantity);

    TradeItem items_[TradeInventory::kSlots];
    int32_t marketPrice_[TradeInventory::kSlots];   // cStockMarket +0xF4 of each commodity
    Offer offers_[2][TradeInventory::kSlots];       // cDealer: +0x38 the player's, +0xC8 the dealer's
    int32_t dealerPrices_[TradeInventory::kSlots] = {};   // +0x26C: what the dealer pays for each
    int dealerId_ = 0, dealerStyle_ = 0;            // +0x28, +0x30
    int lastDealer_ = 0;                            // +0x284: his prices hold until another dealer is met
    uint32_t goalItem_ = 0, goalQuantity_ = 0, goalCount_ = 0;   // +0xC
    std::function<void()> done_;                    // +0x238
    bool trading_ = false, tradeDone_ = false;      // +0x258, +0x25C
    int tutorial_ = 3;                              // cPda +0x1728
    uint8_t* tradeStats_;   // +0x260
    TradeInventory player_, stash_;   // +0x158, +0x1C8
};
