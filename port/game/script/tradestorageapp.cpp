// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Not ported: cTradeStorageApp::Process's fade of the arrows and the room that slides behind the bags
// (cSafehouseBackground: its pictures' table is not among the extracted ones)
// Not ported: the tutorials' steps on the screen (cPda +0x1734, cPdaHelpManager's scripts)
#include "script/tradestorageapp.h"
#include "game.h"
#include "hud.h"
#include "sound.h"
#include <SDL.h>
#include <algorithm>
#include <string>

namespace {
// cTradeApp's places (script/tradeapp.cpp), which cBaseTradeApp gives both
constexpr int kBagX[2] = {0x5A, 0x28F}, kBagY = 0xC0, kColumns = 2, kCellW = 180, kCellH = 152;
constexpr int kBoxX[2] = {-12, 0x226}, kBoxY = 0x34;
// cTradeStorageApp::Init: the arrows' sprites and places
constexpr int kArrowX[2] = {0x1BF, 0x200}, kArrowY = 618, kArrowSprite[2] = {27, 26}, kArrowSize = 0x40;
constexpr int kStashFull = 0x4A8, kPlayerFull = 0x3F1;
constexpr int kTutorialStash = 7;   // ePdaTutorial: no arrows while it runs
constexpr uint32_t kWhite = 0xFFFFFFFFu, kGrey = 0xA0A0A0FFu;

float width(const std::u16string& s, float scale) {
    std::string out;
    for (char16_t c : s) out += c < 0x80 ? (char)c : 'n';
    return Hud_TextWidth(out, scale);
}
std::u16string number(uint32_t n) { return Hud_Utf8To16(std::to_string(n)); }
std::u16string dollars(const std::u16string& s, uint32_t n) {   // (0xFEFE: the text's number)
    std::u16string out;
    for (char16_t c : s) { if (c == 0xFEFE) out += number(n); else out += c; }
    return out;
}
}

TradeInventory& TradeStoragePdaApp::inventory(TradeManager::Side side) const {
    return side == TradeManager::kPlayerOffers ? game_.trade.player() : game_.trade.stash();
}
TradeManager::Side TradeStoragePdaApp::other(TradeManager::Side side) {
    return side == TradeManager::kPlayerOffers ? TradeManager::kDealerOffers : TradeManager::kPlayerOffers;
}

// The box starts at the most the other side has room for. With none in the stash there is a message instead; the
// player's bag being full only leaves the box without its + and -.
void TradeStoragePdaApp::click(int item) {
    if (box_.open || moving_ >= 0 || item < 0 || item >= TradeInventory::kSlots) return;
    cursor_ = item;
    const TradeInventory::Slot& s = inventory(bag_).slot((uint32_t)item);
    if (!s.quantity) return;
    TheSound().playHud(0x291, 0x7F);
    const TradeInventory& to = inventory(other(bag_));
    const uint32_t most = std::min<uint32_t>(s.quantity, to.maxStorage() - to.currStorage());
    if (!most && bag_ == TradeManager::kPlayerOffers) { message_ = kStashFull; return; }
    box_ = Box{};
    box_.open = true;
    box_.item = item;
    box_.most = (uint16_t)most;
    box_.value = (int16_t)box_.most;
    box_.price = s.price;
    TradeManager::Offer market;   // (what the market asks for these goods)
    market.item = (uint8_t)item;
    market.side = TradeManager::kDealerOffers;
    box_.reference = game_.trade.referencePrice(market);
    if (!most) box_.refusal = kNoneToTrade;
}

void TradeStoragePdaApp::close() {
    const uint32_t quantity = (uint32_t)(int)box_.value;
    box_.open = false;
    transfer(bag_, box_.item, quantity);
}

// cTradeStorageApp::Transfer: at the price that was paid for them
void TradeStoragePdaApp::transfer(TradeManager::Side from, int item, uint32_t quantity) {
    if (!quantity) return;
    TradeInventory::Slot& s = inventory(from).slot((uint32_t)item);
    const TradeItem& goods = *s.item;
    inventory(other(from)).addItem(goods, quantity, s.price);
    inventory(from).removeItem(goods, quantity);
}

bool TradeStoragePdaApp::arrowShown() const { return game_.trade.activePdaTutorial() != kTutorialStash; }

void TradeStoragePdaApp::moveAll() {
    if (!arrowShown() || moving_ >= 0 || box_.open) return;
    const TradeInventory& to = inventory(other(bag_));
    const bool full = to.currStorage() >= to.maxStorage();
    if (full && bag_ == TradeManager::kPlayerOffers) { message_ = kStashFull; return; }
    if (full && inventory(bag_).currStorage()) { message_ = kPlayerFull; return; }
    if (transferAll(bag_)) TheSound().playHud(0x145, 0x7F);
}

// cTradeStorageApp::TransferAll: false with nothing to move
bool TradeStoragePdaApp::transferAll(TradeManager::Side from) {
    uint32_t total = 0;
    for (uint32_t i = 0; i < TradeInventory::kSlots; ++i) total += inventory(from).slot(i).quantity;
    if (!total) return false;
    const TradeInventory& to = inventory(other(from));
    if (to.currStorage() + total > to.maxStorage()) total = to.maxStorage() - to.currStorage();
    movingFrom_ = from;
    moving_ = total ? 5 : -1;
    return true;
}

void TradeStoragePdaApp::onProcess() {
    if (moving_ >= 0) {
        const TradeInventory& to = inventory(other(movingFrom_));
        const uint32_t held = inventory(movingFrom_).slot((uint32_t)moving_).quantity;
        transfer(movingFrom_, moving_, std::min(held, to.maxStorage() - to.currStorage()));
        --moving_;
    }
    TradePdaApp::onProcess();
}

void TradeStoragePdaApp::onInput(const pda::Touch& t) {
    if (t.pressed && message_) { message_ = 0; return; }
    if (t.pressed && !box_.open && arrowShown()) {
        const float x = t.x - kArrowX[bag_], y = t.y - kArrowY;
        if (x >= 0 && x < kArrowSize && y >= 0 && y < kArrowSize) { moveAll(); return; }
    }
    TradePdaApp::onInput(t);
}

bool TradeStoragePdaApp::key(int k) {
    if (message_) { message_ = 0; return true; }
    if ((k == SDL_SCANCODE_T || k == SDL_SCANCODE_F) && !box_.open) { moveAll(); return true; }
    return TradePdaApp::key(k);
}

void TradeStoragePdaApp::onRender(int, int) const {
    for (int side = 0; side < 2; ++side) {
        const bool open = side == bag_;
        TradeInventory& bag = inventory((TradeManager::Side)side);
        background(side, side ? 0x200 : 0.f, 0x200);
        Hud_Text16(side ? 0x200 + 0x1E : 0x1E, 0x9D - 0x40, 1.4f, open ? kWhite : kGrey,
                   number(bag.currStorage()) + u"/" + number(bag.maxStorage()));
        if (open && (box_.open || message_)) continue;   // the box or the message is over the bag
        for (int i = 0; i < TradeInventory::kSlots; ++i) {
            const TradeInventory::Slot& s = bag.slot((uint32_t)i);
            const float x = (float)(kBagX[side] + i % kColumns * kCellW), y = (float)(kBagY + i / kColumns * kCellH);
            if (open && i == cursor_ && cursorShown()) Hud_Rect(x - 0x24, y - 0x28, kCellW - 8.f, kCellH - 8.f, 0xFFFFFF30u);
            sprite(s.item->sprite, x - 0x24 + 0x20, y - 0x28 + 0x1E, 1.f, !s.quantity ? 0.3f : open ? 1.f : 0.6f);
            Hud_Text16(x, y - 0x1C, 1.2f, s.quantity ? kWhite : kGrey, game_.mainText(s.item->nameId));
            if (s.quantity) Hud_Text16(x - 0x24 + 0x37, y - 0x28 + 0x1E + 0x40, 1.4f, kWhite, number(s.quantity));
        }
    }
    if (arrowShown()) sprite(kArrowSprite[bag_], (float)kArrowX[bag_], (float)kArrowY, 1.f);
    sprite(9, 0x384, 0x2A2, 1.f);   // the way out, as in the trade app
    if (box_.open) renderQuantity();
    if (message_) {
        const std::u16string s = game_.mainText(message_);
        const float w = std::min(width(s, 1.2f) + 40.f, 1000.f);
        Hud_Rect(512.f - w / 2, 330, w, 60, 0x101418F0u);
        Hud_Text16(512.f - w / 2 + 20, 350, 1.2f, kWhite, s);
    }
}

// cTradeQuantity without the money: what was paid for one and what the market asks
void TradeStoragePdaApp::renderQuantity() const {
    const TradeItem& item = *inventory(bag_).slot((uint32_t)box_.item).item;
    const float x = (float)kBoxX[bag_], y = (float)kBoxY;
    const auto pdaText = [this](int index) { return game_.pdaText((uint16_t)(0x52F + index)); };
    const auto line = [&](float at, int label, uint32_t price) {
        const std::u16string s = dollars(pdaText(0), price);
        Hud_Text16(x + 101, at, 1.f, kWhite, pdaText(label));
        Hud_Text16(x + 350 - width(s, 1.f), at, 1.f, kWhite, s);
    };
    Hud_Rect(x + 80, y + 90, 300, 410, 0x101418E8u);
    sprite(item.sprite, x + 0x5C, y + 0x75, 1.f);
    const std::u16string name = game_.mainText(item.nameId), n = number((uint32_t)(int)box_.value);
    Hud_Text16(x + 200 - width(name, 1.4f) / 2, y + 100, 1.4f, kWhite, name);
    line(y + 280, 0x175, box_.price);
    line(y + 300, 0x176, box_.reference);
    Hud_Text16(x + 246 - width(n, 1.8f) / 2, y + 165, 1.8f, kWhite, n);
    const float alpha = box_.refusal != kNone ? 0.4f : 1.f;
    sprite(1, x + 278 + 8, y + 130 + 8, 2.f, alpha);      // + and -, where the trade app has them
    sprite(0, x + 278 + 8, y + 193 + 8, 2.f, alpha);
    sprite(0x22, x + 103, y + 445 + 10, 1.f, alpha);
    sprite(2, x + 242, y + 445 + 10, 1.f);
    Hud_Text16(x + 135, y + 460, 1.f, kWhite, pdaText(0x182));
    Hud_Text16(x + 274, y + 460, 1.f, kWhite, pdaText(0x183));
}
