// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "script/trade.h"
#include "game.h"
#include "random.h"
#include <algorithm>
#include <cstring>

namespace {
uint16_t get16(const uint8_t* at) { uint16_t v; std::memcpy(&v, at, sizeof v); return v; }
void put16(uint8_t* at, uint16_t v) { std::memcpy(at, &v, sizeof v); }
constexpr int kPlayerSaved = 0x8B6, kStashSaved = 0x8DA;   // in the script section, 0x24 bytes each
constexpr int kTradeStats = 0xFC;                          // in the stats section
constexpr uint32_t kPriceRange[3] = {5, 20, 100};          // by tier: how far a price is drawn from the standard one
int randomInt(int from, int to) { return (int)Rand32Critical((uint32_t)(to - from)) + from; }   // RandomInt
}

TradeInventory::TradeInventory(TradeItem (&items)[kSlots], uint8_t* saved) : items_(items), saved_(saved) {
    for (int i = 0; i < kSlots; ++i) slots_[i].item = &items[i];
}

TradeInventory::Slot* TradeInventory::find(const TradeItem& item) {
    for (Slot& s : slots_)
        if (s.item->nameId == item.nameId) return &s;
    return nullptr;
}

// ccTradeInventory::AddItem: the price becomes the average of what was held and what comes in
void TradeInventory::addItem(const TradeItem& item, uint32_t quantity, uint32_t price) {
    if (!quantity) return;
    Slot* s = find(item);
    if (!s) return;
    const uint32_t value = (uint32_t)s->quantity * s->price + price * quantity, held = s->quantity + quantity;
    s->quantity = (uint16_t)held;
    s->price = (uint16_t)(held ? value / held : 0);   // (UDIV by zero is zero)
    current_ = (uint16_t)(current_ + item.size * quantity);
}

void TradeInventory::removeItem(const TradeItem& item, uint32_t quantity) {   // ccTradeInventory::RemoveItem
    Slot* s = find(item);
    if (!s) return;
    if (s->quantity > quantity) {
        s->quantity = (uint16_t)(s->quantity - quantity);
        current_ = (uint16_t)(current_ - item.size * quantity);
        return;
    }
    current_ = (uint16_t)(current_ - item.size * s->quantity);
    s->quantity = s->price = 0;
}

void TradeInventory::empty() {
    for (Slot& s : slots_) s.quantity = s.price = 0;
    current_ = 0;
}

// ccTradeInventory::Load: each saved commodity is added to its slot (a new inventory's slots are empty)
void TradeInventory::load() {
    current_ = 0;
    for (int i = 0; i < kSlots; ++i) {
        const uint8_t* at = saved_ + i * 6;
        const uint16_t id = get16(at), quantity = get16(at + 2);
        if (!id || !quantity) continue;
        for (int k = 0; k < kSlots; ++k)
            if (items_[k].nameId == id) { addItem(items_[k], quantity, get16(at + 4)); break; }
    }
}

void TradeInventory::save() const {   // ccTradeInventory::Save
    for (int i = 0; i < kSlots; ++i) {
        put16(saved_ + i * 6, slots_[i].item->nameId);
        put16(saved_ + i * 6 + 2, slots_[i].quantity);
        put16(saved_ + i * 6 + 4, slots_[i].price);
    }
}

void TradeInventory::clear(bool saveIt) {   // ccTradeInventory::Clear
    empty();
    if (saveIt) save();
}

// The six commodities, as the original's static initialiser writes them
TradeManager::TradeManager(SaveGame& save)
    : items_{{kHeroin, 650, 1, 0x10, 2}, {kCoke, 725, 1, 0x17, 2}, {kEcstasy, 175, 1, 0x0E, 1},
             {kWeed, 190, 1, 0x12, 1},   {kDowners, 15, 1, 0x15, 0}, {kAcid, 20, 1, 0x0C, 0}},
      tradeStats_(save.statsSection() + kTradeStats),
      player_(items_, save.scriptSection() + kPlayerSaved), stash_(items_, save.scriptSection() + kStashSaved) {
    for (int i = 0; i < TradeInventory::kSlots; ++i) {
        // cStockMarket::AddCommodityItems: the market starts at the standard prices.
        // Not ported: cStockMarket::Update (its prices only move once the dealers are unlocked, and with its tips)
        marketPrice_[i] = items_[i].stdPrice;
        offers_[kPlayerOffers][i].item = offers_[kDealerOffers][i].item = (uint8_t)i;   // cDealer::InitialiseOffers
        offers_[kDealerOffers][i].side = kDealerOffers;
    }
}

TradeItem* TradeManager::itemById(uint32_t id) {
    for (TradeItem& item : items_)
        if (item.nameId == id) return &item;
    return nullptr;
}

// The original reads through a null pointer for an id that is no commodity: here such a call does nothing.
void TradeManager::addPlayerInventory(uint32_t id, uint32_t quantity, uint32_t price) {   // AddPlayerInventory
    if (const TradeItem* item = itemById(id)) { player_.addItem(*item, quantity, price); player_.save(); }
}

void TradeManager::addStashInventory(uint32_t id, uint32_t quantity, uint32_t price) {   // AddStashInventory
    if (const TradeItem* item = itemById(id)) { stash_.addItem(*item, quantity, price); stash_.save(); }
}

void TradeManager::removePlayerInventory(uint32_t id, uint32_t quantity, bool buyIn) {   // RemovePlayerInventory
    const TradeItem* item = itemById(id);
    if (!item) return;
    if (buyIn)   // cTradeManager::ProcessBuyInPassed
        if (const TradeInventory::Slot* s = player_.find(*item)) addToday(kLostToBuyIns, s->price * quantity);
    player_.removeItem(*item, quantity);
    player_.save();
}

void TradeManager::removeStashInventory(uint32_t id, uint32_t quantity) {   // RemoveStashInventory
    if (const TradeItem* item = itemById(id)) { stash_.removeItem(*item, quantity); stash_.save(); }
}

bool TradeManager::info(TradeInventory& from, const TradeItem* item, uint32_t* quantity, uint32_t* price) {
    const TradeInventory::Slot* s = item ? from.find(*item) : nullptr;
    if (quantity) *quantity = s ? s->quantity : 0;
    if (price) *price = s ? s->price : 0;
    return s != nullptr;
}

bool TradeManager::playerInventory(uint32_t id, uint32_t* quantity, uint32_t* price) {
    return info(player_, itemById(id), quantity, price);
}

bool TradeManager::stashInventory(uint32_t id, uint32_t* quantity, uint32_t* price) {
    return info(stash_, itemById(id), quantity, price);
}

void TradeManager::addToday(int field, uint32_t value) {
    uint32_t v;
    std::memcpy(&v, tradeStats_ + field, sizeof v);
    v += value;
    std::memcpy(tradeStats_ + field, &v, sizeof v);
}

// cTradeManager::DeathArrestClearInventory (cDeathArrestWatcher::PlayerArrested): what the goods had cost is
// counted as confiscated, today and in all
void TradeManager::deathArrestClearInventory(Game& game) {
    uint32_t value = 0;
    for (uint32_t i = 0; i < TradeInventory::kSlots; ++i)
        value += (uint32_t)player_.slot(i).quantity * player_.slot(i).price;
    addToday(kConfiscated, value);
    game.stats.addTotalValueDrugsConfiscated(value);
    player_.clear(true);
}

void TradeManager::reset() {
    player_.empty();
    stash_.empty();
}

void TradeManager::loadInventory() {   // cTradeManager::LoadInventory
    player_.load();
    stash_.load();
}

// ---- the trade with a dealer ----

bool TradeManager::allowTrade(uint32_t id, bool allowed) {   // cTradeManager::AllowTrade
    TradeItem* item = itemById(id);
    if (item) item->allowed = allowed;
    return item != nullptr;
}

bool TradeManager::setStdPrice(uint32_t id, uint32_t price) {   // cTradeManager::SetStdPrice
    TradeItem* item = itemById(id);
    if (item) item->stdPrice = (uint16_t)price;
    return item != nullptr;
}

bool TradeManager::clearTrades() {   // cTradeManager::ClearTrades: the prices stay
    for (auto& side : offers_)
        for (Offer& o : side) { o.quantity = 0; o.boughtHere = false; }
    return true;
}

// cDealer::AddOffer: the quantity adds up, the price is the last one given
void TradeManager::addOffer(Side side, const TradeItem& item, uint32_t quantity, uint32_t price) {
    const int i = (int)(&item - items_);
    Offer& o = offers_[side][i];
    o.price = (uint16_t)price;
    o.quantity = (uint16_t)(o.quantity + quantity);
    if (side == kPlayerOffers) o.slot = player_.find(item);
}

bool TradeManager::addTrade(uint32_t id, uint32_t quantity, uint32_t price) {   // cTradeManager::AddTrade
    const TradeItem* item = itemById(id);
    if (!item || !item->allowed) return false;
    addOffer(kDealerOffers, *item, quantity, price);
    return true;
}

bool TradeManager::getTrade(uint32_t id, uint32_t* quantity, uint32_t* price) {   // cTradeManager::GetTrade
    const TradeItem* item = itemById(id);
    const Offer* o = item ? &offers_[kDealerOffers][item - items_] : nullptr;
    if (quantity) *quantity = o ? o->quantity : 0;
    if (price) *price = o ? o->price : 0;
    return o != nullptr;
}

// cTradeManager::StartTrading. What the player holds goes on the table at the standard price; a dealer other than the
// last one draws what he pays for each commodity (openTrade shows it).
// Not ported: a dealer tip's price (SaveGameImpl::NumDealerTips, SaveGameImpl::GetDealerTip: no stock market here)
// Not ported: cRenderer::GenerateRenderToTextureTarget (the port draws the PDA straight to the screen)
void TradeManager::startTrading(Game& game, std::function<void()> done, int dealerId, int style, uint32_t goalItem,
                                uint32_t goalQuantity) {
    if (game.pdaAppUp()) { if (done) done(); return; }   // (not on the HUD app, or on the way to another)
    tradeDone_ = false;
    done_ = std::move(done);
    const bool newDealer = lastDealer_ != dealerId;
    if (newDealer) for (int32_t& p : dealerPrices_) p = 0;
    dealerId_ = dealerId;
    dealerStyle_ = style;
    for (Offer& o : offers_[kPlayerOffers]) { o.quantity = 0; o.boughtHere = false; }
    for (int i = 0; i < TradeInventory::kSlots; ++i) {
        const TradeInventory::Slot& s = player_.slot((uint32_t)i);
        if (!s.item->allowed) continue;
        if (newDealer && tutorial_ == 3) {
            int price = s.item->stdPrice;
            if (s.item->tier <= 2) price += randomInt(1, (int)kPriceRange[s.item->tier]);
            dealerPrices_[i] = price > 1 ? price : 1;
        }
        addOffer(kPlayerOffers, *s.item, s.quantity, s.item->stdPrice);
    }
    goalCount_ = 0;
    lastDealer_ = dealerId;
    goalItem_ = goalItem;
    goalQuantity_ = goalQuantity;
    trading_ = true;
    game.openPda(pda::kAppTrade);
}

// cTradeManager::EndTrading (cHudApp::Init, the PDA back on the HUD): the script first, while the trade still counts as
// going on, then the save
void TradeManager::endTrading(Game& game) {
    if (done_) { const std::function<void()> done = done_; done(); }
    trading_ = false;
    player_.save();
    stash_.save();
    if (tradeDone_) game.stats.incTradesDone();
}

void TradeManager::openTrade() {
    for (Offer& o : offers_[kPlayerOffers])
        if (dealerPrices_[o.item] && tutorial_ == 3) o.price = (uint16_t)dealerPrices_[o.item];
}

uint32_t TradeManager::mostFor(const Game& game, const Offer& o) const {
    if (o.side == kPlayerOffers) return o.quantity;
    const uint32_t room = player_.maxStorage() - player_.currStorage();
    const uint32_t affordable = o.price ? (uint32_t)game.money / o.price : 0;
    return std::min(std::min<uint32_t>(o.quantity, room), affordable);
}

uint32_t TradeManager::referencePrice(const Offer& o) const {
    if (o.side == kPlayerOffers) return o.slot ? o.slot->price : 0;
    return (uint32_t)marketPrice_[o.item];
}

// cTradeManager::DoTrade: the goods and the money change hands; true once the goal's quantity has
bool TradeManager::doTrade(Game& game, Offer& o, uint32_t quantity, uint32_t price) {
    const TradeItem& item = items_[o.item];
    const uint32_t value = o.price * quantity;
    const int tier = item.tier;
    if (o.side == kDealerOffers) {
        addToday(kOutgoings + tier * 4, value);   // cTradeManager::ProcessBuyStats
        tradeStats_[kTraded + tier] = (uint8_t)(tradeStats_[kTraded + tier] + quantity);
        game.stats.addValueOfGoodsBought(value);
        game.stats.addUnitsOfGoodsBought(quantity);
        player_.addItem(item, quantity, price);
        addOffer(kPlayerOffers, item, quantity, item.stdPrice);
        o.quantity = (uint16_t)(o.quantity > quantity ? o.quantity - quantity : 0);
        game.takeMoney(price * quantity);
    } else {
        const TradeInventory::Slot& s = *player_.find(item);
        const uint32_t profit = (uint32_t)(o.price - s.price) * quantity;
        addToday(kIncome + tier * 4, value);      // cTradeManager::ProcessSellStats
        tradeStats_[kTraded + tier] = (uint8_t)(tradeStats_[kTraded + tier] + quantity);
        addToday(kProfit + o.item * 4, profit);
        game.stats.addMadeFromTrading((int32_t)profit);
        game.stats.addValueOfGoodsSold(value);
        game.stats.addUnitsOfGoodsSold(quantity);
        o.quantity = (uint16_t)(o.quantity > quantity ? o.quantity - quantity : 0);
        game.giveMoney(price * quantity);
        player_.removeItem(item, quantity);
    }
    tradeDone_ = true;
    if (goalItem_ != item.nameId) return false;
    goalCount_ += quantity;
    return goalCount_ >= goalQuantity_;
}

// cTradeManager::SetupDealerPrice: what the dealer would pay for what he has just sold, less than he asked
int TradeManager::setupDealerPrice(const Offer& o) {
    const int tier = items_[o.item].tier;
    const int less = tier <= 2 ? ~(int)Rand32NonCritical(kPriceRange[tier]) : 0;
    const int price = less + o.price;
    return dealerPrices_[o.item] = price >= 1 ? price : 1;
}

// cTradeApp::AddOfferToDealer: he sells on what he bought, dearer
void TradeManager::addOfferToDealer(const Offer& o, uint32_t quantity) {
    Offer& his = offers_[kDealerOffers][o.item];
    if (!his.quantity) {
        uint32_t price = o.price;
        const int tier = items_[o.item].tier;
        if (tier <= 2) price += Rand32NonCritical(kPriceRange[tier]) + 1;
        his.quantity = (uint16_t)quantity;
        his.price = (uint16_t)price;
        return;
    }
    his.quantity = (uint16_t)(his.quantity + quantity);
    his.price = std::max(his.price, o.price);
}

// Not ported: the dealer's comments and face (cTradeApp::DisplayDealerComment, cTradeApp::SetupDealerGoodBadDealIcons,
// cBaseTradeApp::LoadDealer) and the trade achievements (SaveGameImpl::TradeAchievementUnlocked: the reward message)
bool TradeManager::transfer(Game& game, Offer& o, uint32_t quantity) {
    if (!quantity) return false;
    const bool goal = doTrade(game, o, quantity, o.price);
    if (o.side == kDealerOffers) {
        int price = setupDealerPrice(o);
        if (!price || tutorial_ != 3) price = o.price;
        Offer& mine = offers_[kPlayerOffers][o.item];
        mine.price = (uint16_t)price;
        mine.boughtHere = true;
    } else
        addOfferToDealer(o, quantity);
    return goal;
}
