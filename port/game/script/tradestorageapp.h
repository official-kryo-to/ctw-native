// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Gui::cTradeStorageApp, the PDA app of the safehouse's stash: the trade app's two bags, the player's on the left and
// the stash on the right, and goods moved between them without money. A click on goods opens the quantity box; the arrow
// under the open bag moves everything it holds, one kind of goods a frame.
//
//   as in the trade app (script/tradeapp.h), and T (a pad's Y) for the arrow; any click or key puts a message away
#pragma once
#include "script/tradeapp.h"

class TradeStoragePdaApp : public TradePdaApp {
public:
    TradeStoragePdaApp(int id, Game& game) : TradePdaApp(id, game, Shell{}) {}
    void onProcess() override;
    void onInput(const pda::Touch& t) override;
    void onRender(int w, int h) const override;
    bool key(int scancode) override;
    void click(int item) override;   // cTradeStorageApp::InitQuantity
    void moveAll();                  // cTradeStorageApp::ToStorage_OnClick, cTradeStorageApp::ToInventory_OnClick
    bool arrowShown() const;
    int message() const { return message_; }   // e_main.gxt's id of the message that is up, 0 none

private:
    TradeInventory& inventory(TradeManager::Side side) const;
    static TradeManager::Side other(TradeManager::Side side);
    void close() override;
    void transfer(TradeManager::Side from, int item, uint32_t quantity);
    bool transferAll(TradeManager::Side from);
    void renderQuantity() const;

    int message_ = 0;
    int moving_ = -1;                                    // +0x1451: the slot that goes next, -1 when nothing moves
    TradeManager::Side movingFrom_ = TradeManager::kPlayerOffers;   // +0x1440 (+0x1448 is the other)
};
