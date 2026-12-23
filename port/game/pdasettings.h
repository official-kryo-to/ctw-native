// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Hosted PDA apps rendered inside Gui::cPda's 1024x768 space:
//   SettingsPdaApp (Graphics, Keyboard & Mouse + rebinding, Controller & Touch, Audio)
//   LoadSavePdaApp (Save/Load/Delete 2 slots, New Game, Quit)
//   BriefPdaApp    (Mission objective / help message history)
#pragma once
#include "pda.h"
#include <string>

class Game;

class SettingsPdaApp : public pda::PdaApp {
public:
    explicit SettingsPdaApp(Game& game, int appId = pda::kAppSettings);

    bool key(int scancode);
    void scroll(int delta);
    bool capturingKey() const { return captureRow_ >= 0; }

    int tab() const { return tab_; }
    void setTab(int t);

    void onInput(const pda::Touch& t) override;
    void onRender(int w, int h) const override;

private:
    enum class RowKind { Category, Toggle, Choice, Slider, Keybind, Action };
    struct RowDesc {
        std::string label;
        std::string value;
        RowKind kind = RowKind::Toggle;
        int id = 0;
    };

    std::vector<RowDesc> buildRows() const;
    void adjustRow(int rowId, int dir, bool activate);
    int rowCount() const { return (int)buildRows().size(); }

    Game& game_;
    int tab_ = 0;          // 0=Graphics, 1=Controls, 2=Controller/Touch, 3=Audio
    int selected_ = 0;
    int scroll_ = 0;
    pda::MenuFinger finger_;
    int captureRow_ = -1;  // id of keybind row currently waiting for a keypress, or -1
    std::string notice_;
};

class LoadSavePdaApp : public pda::PdaApp {
public:
    explicit LoadSavePdaApp(Game& game, int appId = pda::kAppLoadSave);

    bool key(int scancode);
    void onInput(const pda::Touch& t) override;
    void onRender(int w, int h) const override;

private:
    void activate(int index);

    Game& game_;
    int selected_ = 0;
    int confirmIdx_ = -1;
    std::string status_;
};

class BriefPdaApp : public pda::PdaApp {
public:
    explicit BriefPdaApp(const Game& game, int appId = pda::kAppBrief);

    bool key(int scancode);
    void scroll(int delta);
    void onInput(const pda::Touch& t) override;
    void onRender(int w, int h) const override;

private:
    const Game& game_;
    pda::MenuFinger finger_;
    int scroll_ = 0;
};
