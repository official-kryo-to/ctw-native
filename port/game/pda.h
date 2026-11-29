// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The in-game PDA (Gui::cPda and its apps): Phone Surround bezel, themes, Desktop launcher (with plugin/Multiplayer
// apps), interactive GPS city Map, Save/Load/New/Quit, Settings (including Fullscreen), Stats and Brief history.
#pragma once
#include "gfx/spriteset.h"
#include <cstdint>
#include <string>
#include <vector>

class Game;
class GameplayHud;

enum class PdaApp {
    Desktop,
    Map,
    GameMenu,
    SaveLoad,
    Settings,
    Stats,
    Brief,
    InfoNotice,
};

class PdaMenu {
public:
    static constexpr int kLogicalW = 480;
    static constexpr int kLogicalH = 320;

    bool init(const std::string& dataDir, const GameplayHud& hud);
    void shutdown();
    bool ready() const { return ready_; }

    void open(Game& game, PdaApp app = PdaApp::Desktop);
    void close();
    PdaApp app() const { return app_; }
    int selected() const { return selected_; }

    bool key(Game& game, int scancode);
    void render(Game& game, int width, int height);

private:
    struct SpriteTex {
        SpriteSet set;
        unsigned texture = 0;
        int w = 0, h = 0;
        bool owned = true;
        void clear();
        const SpriteDef* def(int index) const {
            return index >= 0 && index < (int)set.sprites().size() ? &set.sprites()[(size_t)index] : nullptr;
        }
    };

    struct DesktopItem {
        std::string label;
        int iconIndex = -1;
        int pauseButtonIndex = -1;   // index into Plugins_PauseButtons() if this item launches a mod menu
        PdaApp target = PdaApp::Desktop;
        std::string notice;
        bool disabled = false;
    };

    enum class SaveMode { Save, Load, Delete };

    bool loadSheet(const std::string& dataDir, const char* binName, const char* pngName, SpriteTex& out);
    void resolveLabels(const std::string& dataDir);
    void switchApp(Game& game, PdaApp next);
    void activateDesktopItem(Game& game, int index);
    std::vector<DesktopItem> buildDesktopItems(const Game& game) const;

    void handlePointer(Game& game, float lx, float ly, bool outOfBezel, bool leftClick, bool leftDown,
                       bool rightClick, int wheel, const GameplayHud& hud);
    void renderChrome(Game& game, float ox, float oy, float scale) const;
    void renderDesktop(const Game& game, float lx, float ly);
    void renderMap(Game& game, int height, float ox, float oy, float scale, float lx, float ly);
    void renderGameMenu(const Game& game, float lx, float ly);
    void renderSaveLoad(Game& game, float lx, float ly);
    void renderSettings(const Game& game, float lx, float ly);
    void renderStats(const Game& game, float lx, float ly);
    void renderBrief(const Game& game, float lx, float ly);
    void renderInfoNotice();

    static void screenTransform(int width, int height, float& ox, float& oy, float& scale);
    static void drawSheetSprite(const SpriteTex& sheet, int index, float x, float y, float w, float h,
                                float alpha = 1.f, uint32_t tint = 0xFFFFFFFFu);

    bool ready_ = false;
    bool open_ = false;
    double openedAt_ = 0.0;
    PdaApp app_ = PdaApp::Desktop;
    SaveMode saveMode_ = SaveMode::Load;
    int selected_ = 0;
    int scroll_ = 0;
    int statsTab_ = 0;
    int confirmSlot_ = -1;
    bool confirmAction_ = false;
    std::string statusMessage_;
    std::string noticeTitle_, noticeBody_;

    // Map app state (Gui::cMapApp)
    float mapCenterX_ = 0.f, mapCenterY_ = 0.f;   // in RadarMap coordinates
    float mapZoom_ = 0.45f;                       // screen px per map pixel
    bool mapDragging_ = false, mapMoved_ = false;
    float dragLastX_ = 0.f, dragLastY_ = 0.f, dragStartX_ = 0.f, dragStartY_ = 0.f;

    // Native textures from game.pak gGameDir[26] and sprite sheets
    int surroundTexId_ = -1;
    int themeTexIds_[4] = {-1, -1, -1, -1};   // Badger (0x59), Sprunk (0x5A), Tw@t (0x5C), Laptop (0x54)
    SpriteTex icons_;                         // SS_Icons
    SpriteTex pdaSprites_;                    // SS_PdaSprites (13 = heading bar)
    SpriteTex alwaysLoaded_;                  // borrowed from GameplayHud (96 = back button)

    // GXT headings
    std::string headingDesktop_ = "PDA Menu";
    std::string headingMap_ = "GPS";
    std::string headingGame_ = "Game";
    std::string headingSettings_ = "Settings";
    std::string headingMusic_ = "Music Player";
    std::string headingStats_ = "Stats";
    std::string headingBrief_ = "Brief";
    std::string headingTrade_ = "Trade Info";
    std::string headingEmail_ = "Email";
    std::string headingAmmo_ = "Ammu-Nation";

    friend struct PdaTestAccess;
};
