// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "script/trade.h"
#include "game.h"
#include <cstring>

namespace {
uint16_t get16(const uint8_t* at) { uint16_t v; std::memcpy(&v, at, sizeof v); return v; }
void put16(uint8_t* at, uint16_t v) { std::memcpy(at, &v, sizeof v); }
constexpr int kPlayerSaved = 0x8B6, kStashSaved = 0x8DA;   // in the script section, 0x24 bytes each
constexpr int kTradeStats = 0xFC;                          // in the stats section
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
      player_(items_, save.scriptSection() + kPlayerSaved), stash_(items_, save.scriptSection() + kStashSaved) {}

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
