// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The trade with a dealer (cTradeManager, Gui::cTradeApp): a script opens the app, buying and selling move the money
// and the goods, the quantity box holds to what can be afforded and carried, and the script hears the end of it.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "script/tradeapp.h"
#include <SDL.h>
#include <cstdio>
#include <cstring>
#include <memory>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}
static uint32_t stat32(Game& g, int at) { uint32_t v; std::memcpy(&v, g.saveGame.statsSection() + 0xFC + at, 4); return v; }

static uint32_t held(Game& g, uint32_t id) { uint32_t n; g.trade.playerInventory(id, &n, nullptr); return n; }
static uint32_t offered(Game& g, uint32_t id) { uint32_t n; g.trade.getTrade(id, &n, nullptr); return n; }

static TradePdaApp* app(Game& g) {   // the app once the PDA has switched to it
    for (int i = 0; i < 30; ++i) g.pda.process(0, 12);
    return dynamic_cast<TradePdaApp*>(g.pda.app());
}
static void frames(TradePdaApp& a, int n) { while (n--) a.onProcess(); }
static constexpr int kCokeCell = 1, kAcidCell = 3;

int main() {
    auto owner = std::make_unique<Game>();
    Game& g = *owner;
    g.trade.setPlayerCapacity(50);
    g.giveMoney(1000);
    g.trade.addPlayerInventory(TradeManager::kAcid, 5, 100);

    // the dealer's goods, set by a script
    g.trade.allowTrade(TradeManager::kDowners, false);
    check(!g.trade.addTrade(TradeManager::kDowners, 3, 10) && !offered(g, TradeManager::kDowners), "what may not be traded is not offered");
    g.trade.addTrade(TradeManager::kCoke, 9, 9);
    g.trade.clearTrades();
    check(!offered(g, TradeManager::kCoke), "ClearTrades takes the offers back");
    g.trade.setStdPrice(TradeManager::kAcid, 200);
    check(g.trade.addTrade(TradeManager::kCoke, 5, 300) && offered(g, TradeManager::kCoke) == 5, "the dealer offers coke");

    int ended = 0;
    bool tradingInside = false;
    g.trade.startTrading(g, [&] { ++ended; tradingInside = g.trade.isTrading(); }, 0x3F9, 1);
    check(g.pdaOpen_ && g.trade.isTrading() && !ended, "the trade app is opened");
    int refused = 0;
    g.trade.startTrading(g, [&] { ++refused; }, 0x409, 2);
    check(refused == 1 && g.trade.dealer() == 0x3F9, "a second trade over an open PDA is over at once");
    TradePdaApp* a = app(g);
    check(a != nullptr, "the PDA runs the trade app");
    if (!a) return 1;

    // selling: a new dealer pays the standard price and 1 to 19 more for middling goods
    const uint32_t acidPrice = g.trade.offer(TradeManager::kPlayerOffers, kAcidCell).price;
    check(acidPrice >= 201 && acidPrice < 220, "what he pays is drawn from the standard price");
    a->click(kAcidCell);
    check(a->boxOpen() && a->quantity() == 5, "the box starts at all the player has");
    a->confirm();
    frames(*a, 1);
    check(a->boxOpen(), "its buttons wait eleven frames");
    frames(*a, 11);
    a->step(1);
    check(a->quantity() == 5, "no more than he has");
    a->step(-1);
    a->step(-1);
    a->confirm();
    frames(*a, 1);
    check(!a->boxOpen() && held(g, TradeManager::kAcid) == 2 && offered(g, TradeManager::kAcid) == 3, "three are sold, the dealer has them");
    check(g.money == 1000 + 3 * (int)acidPrice, "and paid for");
    uint32_t dearer;
    g.trade.getTrade(TradeManager::kAcid, nullptr, &dearer);
    check(dearer > acidPrice && dearer <= acidPrice + 20, "he sells them on dearer");
    check(stat32(g, 3 * 4) == 3 * (acidPrice - 100) && stat32(g, 0x24 + 4) == 3 * acidPrice &&
          g.stats.data().unitsOfGoodsSold == 3 && g.stats.data().madeFromTrading == (int)(3 * (acidPrice - 100)),
          "the trade stats have the profit and the income");

    // cancelling changes nothing
    const int before = g.money;
    a->click(kAcidCell);
    frames(*a, 11);
    a->key(SDL_SCANCODE_ESCAPE);
    frames(*a, 1);
    check(!a->boxOpen() && !a->leaving() && held(g, TradeManager::kAcid) == 2 && g.money == before, "Escape in the box only closes it");

    // buying, with the keyboard: as many as the money allows (four at 300 with 1000 and the acid's money)
    a->key(SDL_SCANCODE_TAB);
    check(a->bag() == TradeManager::kDealerOffers, "Tab opens the dealer's bag");
    g.money = 700;
    a->click(kCokeCell);
    check(a->quantity() == 2, "no more than he can pay for");
    frames(*a, 11);
    a->key(SDL_SCANCODE_RETURN);
    frames(*a, 1);
    uint32_t paid;
    g.trade.playerInventory(TradeManager::kCoke, nullptr, &paid);
    check(g.money == 100 && held(g, TradeManager::kCoke) == 2 && paid == 300 && offered(g, TradeManager::kCoke) == 3, "two are bought");
    const TradeManager::Offer& back = g.trade.offer(TradeManager::kPlayerOffers, kCokeCell);
    check(back.quantity == 2 && back.boughtHere && back.price < 300 && back.price >= 200, "he would take them back for less");
    a->click(kCokeCell);
    frames(*a, 11);
    a->confirm();
    frames(*a, 1);
    check(a->boxOpen() && held(g, TradeManager::kCoke) == 2, "nothing is sold to one who cannot pay");
    a->cancel();
    frames(*a, 1);
    g.money = 5000;
    g.trade.setPlayerCapacity(5);
    a->click(kCokeCell);
    check(a->quantity() == 1, "no more than he can carry");
    frames(*a, 11);
    a->cancel();
    frames(*a, 1);

    // leaving: the script is told while the trade still counts as on, the trade is counted
    const uint32_t trades = g.stats.data().tradesDone;
    g.pdaKey(SDL_SCANCODE_ESCAPE);
    check(!g.pdaOpen_ && ended == 1 && tradingInside && !g.trade.isTrading() && g.trade.tradeDone(), "leaving ends the trade");
    check(g.stats.data().tradesDone == trades + 1, "a trade more is done");

    // a goal ends the trade by itself, and the same dealer keeps his prices
    g.trade.setPlayerCapacity(50);
    const uint32_t cokePrice = back.price;
    g.trade.startTrading(g, [&] { ++ended; }, 0x3F9, 1, TradeManager::kCoke, 2);
    a = app(g);
    check(a && back.price == cokePrice, "the last dealer's prices hold");
    if (!a) return 1;
    a->click(kCokeCell);
    frames(*a, 11);
    check(!a->leaving(), "not before the goal");
    a->confirm();
    frames(*a, 1);
    check(a->leaving() && !held(g, TradeManager::kCoke), "the goal's quantity ends it");
    g.closePda();
    check(ended == 2, "and the script hears it");

    // during a tutorial the standard prices stand
    g.trade.setActivePdaTutorial(9);
    g.trade.startTrading(g, {}, 0x409, 2);
    a = app(g);
    check(a && g.trade.offer(TradeManager::kPlayerOffers, kAcidCell).price == 200, "a tutorial's prices are the standard ones");
    g.closePda();
    if (!failures) std::puts("trade app ok");
    return failures ? 1 : 0;
}
