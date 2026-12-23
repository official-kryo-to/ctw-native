// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Gui::cTradeApp, the PDA app the player trades with a dealer in (TradeManager::startTrading opens it; script/trade.h
// holds what is on the table and what a trade does). Two bags of six goods, the player's (sell) and the dealer's
// (buy), one of them open at a time; a click on goods opens the quantity box (cTradeQuantity).
//
//   mouse     a click on goods, on the other half of the screen (that bag), on the exit button, on the box's buttons
//             (+ and - held step on, faster and faster)
//   keyboard, pad   arrows move over the goods and from bag to bag, Tab / Q / E (the shoulders) change the bag, Enter
//             picks; in the box up / right and down / left step, E and Q ten at a time, Enter confirms, Escape cancels;
//             Escape leaves. A pad's left stick has the original's pointer (script/menupad.h), A presses at it.
#pragma once
#include "gfx/spriteset.h"
#include "pda.h"
#include "script/trade.h"
#include <cstdint>
#include <string>

class Game;

class TradePdaApp : public pda::PdaApp {
public:
    TradePdaApp(int id, Game& game);
    void onProcess() override;
    void onInput(const pda::Touch& t) override;
    void onRender(int w, int h) const override;
    virtual bool key(int scancode);  // true when the app took the key
    void leave() { exit_ = true; }   // cBaseTradeApp::Exit: the game closes the PDA, which ends the trade
    bool leaving() const { return exit_; }

    // The bag that is open, the goods the keyboard is on and the quantity box
    TradeManager::Side bag() const { return bag_; }
    void openBag(TradeManager::Side side);
    int cursor() const { return cursor_; }
    virtual void click(int item);    // cBaseTradeApp::BaseItemOnClick on the open bag's goods
    bool boxOpen() const { return box_.open; }
    int quantity() const { return box_.value; }
    void step(int by);               // cTradeQuantity::IncValue, cTradeQuantity::DecValue
    void stepTen(int by);            // PC extra: ten at a time
    void confirm();                  // cTradeQuantity::ComfirmClick
    void cancel();                   // cTradeQuantity::CancelClick

protected:
    struct Shell {};                 // the bags and the box alone, with no dealer (script/tradestorageapp.h)
    TradePdaApp(int id, Game& game, Shell) : pda::PdaApp(id), game_(game) { load(); }
    enum Refusal { kNone, kNoMoney, kNoneToTrade };   // cTradeQuantity +0x6D8
    struct Box {
        bool open = false, closing = false;
        int item = 0;
        int16_t value = 0;            // +0x6B8
        uint16_t most = 0;            // +0x6BC (the least, +0x6BA, is 0)
        uint32_t price = 0, reference = 0;   // +0x6C4, +0x6C8
        Refusal refusal = kNone;
        int age = 0;                  // the buttons work after eleven frames (+0x6CC)
        int held = 0;                 // +0x6D0, +0x6D1: + or - held down
        uint8_t delay = 5, count = 0; // +0x6D2, +0x6D3
    };
    TradeManager::Offer& boxOffer() const;
    bool cursorShown() const;        // PC extra: the keyboard or the D-pad is on the goods
    bool buttonsReady() const { return box_.open && !box_.closing && box_.age >= 11; }
    virtual void close();             // cTradeQuantity::Close, cBaseTradeApp::QuantityConfirm_OnClick
    void load();
    void sprite(int index, float x, float y, float scale, float alpha = 1.f) const;
    void background(int index, float x, float w) const;
    void renderBox() const;

    Game& game_;
    TradeManager::Side bag_ = TradeManager::kPlayerOffers;
    int cursor_ = 0;
    int bagSfx_ = 0x1E;               // cBaseTradeApp +0x118B: the bag is heard opening as this reaches 1
    bool playersHeard_ = true;        // (+0xDA0: the player's only the first time)
    bool exit_ = false;
    Box box_;
    SpriteSet sprites_;               // SS_Trade
    unsigned sheet_ = 0;
    int sheetW_ = 0, sheetH_ = 0;
    int bags_[2] = {0, 0};            // the open bags' textures
};
