// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The player's and the stash's drugs (ccTradeInventory, cTradeManager): what adding and removing leave behind, the
// buy-in and the arrest, and the save section they are kept in.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "script/trade.h"
#include <cstdio>
#include <cstring>
#include <memory>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}
struct GameTestAccess {
    static void arrest(Game& g) { g.arrested_ = true; g.updateDeath(); }
};
static uint32_t stat32(Game& g, int at) { uint32_t v; std::memcpy(&v, g.saveGame.statsSection() + at, 4); return v; }
static uint16_t script16(Game& g, int at) { uint16_t v; std::memcpy(&v, g.saveGame.scriptSection() + at, 2); return v; }

int main() {
    auto owner = std::make_unique<Game>();
    Game& g = *owner;
    uint32_t n = 9, price = 9;
    check(g.trade.playerInventory(TradeManager::kAcid, &n, &price) && !n && !price, "a new game carries nothing");
    check(!g.trade.playerInventory(0x123, &n, &price) && !n && !price, "an unknown commodity is not held");

    g.trade.addPlayerInventory(TradeManager::kAcid, 2, 100);
    g.trade.addPlayerInventory(TradeManager::kAcid, 3, 201);
    g.trade.playerInventory(TradeManager::kAcid, &n, &price);
    check(n == 5 && price == (2 * 100 + 3 * 201) / 5, "adding: the average price, rounded down");
    g.trade.addPlayerInventory(TradeManager::kCoke, 1, 700);
    check(g.trade.player().currStorage() == 6, "the room taken is one each");
    g.trade.addStashInventory(TradeManager::kCoke, 4, 500);
    check(g.trade.stashInventory(TradeManager::kCoke, &n, nullptr) && n == 4 && g.trade.player().currStorage() == 6,
          "the stash is its own");
    check(script16(g, 0x8B6 + 3 * 6) == TradeManager::kAcid && script16(g, 0x8B6 + 3 * 6 + 2) == 5 &&
          script16(g, 0x8DA + 1 * 6 + 2) == 4, "both are written to the script section");

    // what is loaded again is what was saved, once
    g.trade.reset();
    check(g.trade.player().currStorage() == 0, "Reset empties the live inventory");
    g.trade.loadInventory();
    g.trade.playerInventory(TradeManager::kAcid, &n, &price);
    check(n == 5 && price == 160 && g.trade.player().currStorage() == 6, "LoadInventory brings the saved goods back");

    g.trade.removePlayerInventory(TradeManager::kAcid, 2, true);
    g.trade.playerInventory(TradeManager::kAcid, &n, &price);
    check(n == 3 && price == 160 && stat32(g, 0xFC + 0x38) == 320, "a buy-in's goods count as lost at what they cost");
    g.trade.removePlayerInventory(TradeManager::kAcid, 50);
    g.trade.playerInventory(TradeManager::kAcid, &n, &price);
    check(!n && !price && g.trade.player().currStorage() == 1 && stat32(g, 0xFC + 0x38) == 320,
          "removing more than is held leaves none");

    // an arrest takes what the player carries, not the stash
    const uint32_t confiscated = g.stats.data().drugsConfiscated;
    GameTestAccess::arrest(g);
    g.trade.playerInventory(TradeManager::kCoke, &n, nullptr);
    check(!n && g.trade.player().currStorage() == 0 && g.stats.data().drugsConfiscated == confiscated + 700 &&
          stat32(g, 0xFC + 0x34) == 700, "busted: the drugs confiscated and counted");
    check(script16(g, 0x8B6 + 1 * 6 + 2) == 0, "busted: gone from the save as well");
    g.trade.stashInventory(TradeManager::kCoke, &n, nullptr);
    check(n == 4, "busted: the stash is untouched");
    GameTestAccess::arrest(g);
    check(stat32(g, 0xFC + 0x34) == 700, "once an arrest");

    // a new game: the save data cleared, and with it the goods
    g.saveGame.clearCurrentSaveData(g, true);
    g.trade.stashInventory(TradeManager::kCoke, &n, nullptr);
    check(!n && stat32(g, 0xFC + 0x34) == 0, "a cleared save holds nothing");
    return failures ? 1 : 0;
}
