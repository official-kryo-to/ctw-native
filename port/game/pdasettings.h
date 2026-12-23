// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Hosted PDA apps rendered inside Gui::cPda's 1024x768 space:
//   SettingsPdaApp (Graphics, Keyboard & Mouse + rebinding, Controller & Touch, Audio)
//   LoadSavePdaApp (Save/Load/Delete 2 slots, New Game, Quit)
//   BriefPdaApp    (Gui::cPauseBriefApp: the mission brief)
#pragma once
#include "pda.h"
#include <memory>
#include <string>
#include <vector>

class Game;
struct BriefNode;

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

// Gui::cPauseBriefApp: the mission brief (script/brief.h), a branch open at a time.
//
//   mouse, touch      a branch opens or closes it; the wheel or a slide scrolls
//   keyboard, pad     up / down choose a line, Enter (the lower button) opens or closes it
class BriefPdaApp : public pda::PdaApp {
public:
    struct Item {
        BriefNode* node;
        std::u16string text;               // as it is shown: broken into lines, a speaker named once
        int y, height;                     // in the list
        bool branch, indented, icon;
    };
    explicit BriefPdaApp(const Game& game, int appId = pda::kAppBrief);
    ~BriefPdaApp() override;
    bool key(int scancode);
    void scroll(int delta);                // by lines
    void onProcess() override;
    void onInput(const pda::Touch& t) override;
    void onRender(int w, int h) const override;

    const std::vector<Item>& items() const { return items_; }
    int scrolled() const { return scroll_; }
    // cPauseBriefApp::GetCutSceneText: a line "speaker\nwords" without its speaker if `speaker`, the last one's, said it
    static bool sameSpeaker(std::u16string& text, std::u16string& speaker);

private:
    void build(bool toEnd);
    void click(int item);
    void scrollTo(int offset);
    int itemAt(float x, float y) const;
    const Game& game_;
    std::weak_ptr<const void> life_;       // the game's
    std::vector<Item> items_;
    uint32_t revision_ = 0;                // the tree's, as the items were made
    unsigned words_ = 0;                   // PC extra: and the texts' for the device in use
    int height_ = 0, scroll_ = 0;          // of all the items, and what is above the box
    int cursor_ = -1;                      // PC extra: the line chosen with the keys
    bool down_ = false, slid_ = false;
    float downY_ = 0;
    int downScroll_ = 0;
};
