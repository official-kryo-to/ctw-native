// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Sabotaging an engine: the PDA app Gui::cEngineSabotageApp (type 0x56), which a script gives the player in his car
// (script::ScriptPlayer::SetEngineSabotageStart; JAO_A01 is the only one that does).
//
// Three tools lie over the open bonnet. The hammer smashes three parts of the engine (4, 2 and 3 blows), the screwdriver
// goes into the radiator (2 stabs), the cutters cut a hose (one snip); each is picked by a tap and puts the others away
// while it is in use. With the three done a fish is dragged from the left into the engine. A second and a half later the
// task's callback runs. The app has no exit and no time limit of its own: a script closes it
// (Game::closeMiniGamesAndLoadHud).
//
// With a controller, A picks the tools in turn and uses them, and puts the fish in; the left stick chooses the part.
// PC extra: the keyboard does the same with Space or Enter and WASD or the arrows (Game::processEngineSabotage).
#pragma once
#include "events.h"
#include "gfx/spriteset.h"
#include "guiwnd.h"
#include <cstdint>
#include <functional>
#include <list>
#include <vector>

class Game;
struct HostPad;

// cPad's single tap (+0xE) of one button: it is let go within 7 frames of coming down
class PadTap {
public:
    void reset(bool down) { *this = PadTap{}; down_ = down; }
    bool update(bool down);
private:
    bool down_ = false, recent_ = false;   // +0, +0x10
    uint8_t timer_ = 0, hold_ = 0;         // +0x12, +0x2C
};

class EngineSabotageApp {
public:
    enum Set { kEngine, kOutlines, kTools, kSets };   // SS_EngineSabotage, SS_EngineSabotageOutlines, SS_EngineSabotageTools
    enum Tool { kHammer, kScrewdriver, kCutters, kFish, kNoTool = 0xFF };
    enum State { kChoose = 0, kPickPart = 1, kHammering = 2, kStabbing = 3, kCutting = 4, kFishing = 6, kDone = 7 };   // +0x434
    struct Sprite : Gui::Sprite {
        Set set = kEngine;
        int16_t rotation = 0;           // cSprite::SetSpriteRotation
        int inset[4] = {0, 0, 0, 0};    // +0x50: added to the four texture coordinates, 2048ths
    };

    // The constructor and Init; `complete` is the task's callback, called once
    void start(Game& g, const std::vector<SpriteDef> (&sets)[kSets], const CallBack& complete);
    void process(Game& g, const HostPad& pad);
    void stop(Game& g);   // DeInit, Shutdown; the callback is not called
    // cGenericPlayerMiniGameTask::CallTaskCompleteCallback
    void callTaskComplete();
    void render(int W, int H);   // cPda::Render with the app running

    bool active() const { return active_; }
    bool processing() const { return processing_; }
    int state() const { return state_; }
    int part() const { return part_; }
    bool done(int tool) const { return done_[tool]; }
    int hitsNeeded(int part) const { return need_[part]; }   // 0: smashed
    Gui::ContainerWnd* window() { return active_ ? &window_ : nullptr; }
    bool unload = false;   // asked to close while it was processing

    std::vector<SpriteDef> spriteData[kSets];
    uint16_t bgTexture = 0xFFFF;
    std::vector<uint8_t> sheetSlots;    // gGameDir[23]: a sprite sheet's slot to its texture id (entry slot + 1)
    std::function<unsigned(int id, int& w, int& h)> textureOf;   // the PAK's (Assets_Texture) unless set

private:
    friend struct EngineSabotageTestAccess;
    struct AppWindow : Gui::ContainerWnd {
        explicit AppWindow(EngineSabotageApp& app) : Gui::ContainerWnd(nullptr, 0, 0, 0x400, 0x300, 0x40), app(app) {}
        void onPress(const Gui::OnClickParams&) override {}   // (the app's own, which is empty)
        EngineSabotageApp& app;
    };
    // From cInteractiveSpriteWindow: a sprite dragged along the line from its place to a target (its mode 4, and mode 0,
    // where it does nothing; the only two the app gives it).
    struct DragSprite : Gui::Wnd {
        explicit DragSprite(EngineSabotageApp& app, Gui::Wnd* parent) : Gui::Wnd(parent, 0, 0, 0x400, 0x300), app(app) {}
        void onDragStart(const Gui::OnDragParams& p) override;
        void onDrag(const Gui::OnDragParams& p) override;
        void onDragEnd(const Gui::OnDragParams& p) override;
        void limitedDirectionInit(int activation, int targetTolerance, int tx, int ty);
        void moveTo(int nx, int ny);
        EngineSabotageApp& app;
        Sprite* sprite = nullptr;
        bool limited = false;               // +0x130: the mode, 4
        bool dragging = false;              // +0x134
        int32_t size[2] = {0, 0};           // +0x17C
        int32_t target[2] = {0, 0};         // +0x184
        int32_t grab[2] = {0, 0};           // +0x188
        int32_t pos[2] = {0, 0};            // +0x18C
        int32_t home[2] = {0, 0};           // +0x190
        int32_t tolerance = 0;              // +0x194: the same on the four sides
        int32_t targetTolerance = 0;        // +0x1A4
    };
    struct Debris {                         // cEngineSabotageDebris
        void emit(int x, int y, uint32_t now);
        bool update(uint32_t now);          // true: it has gone
        Sprite* sprite = nullptr;
        int32_t vel[2] = {0, 0};
        uint32_t start = 0;
    };

    Sprite* add(Set set, int data, int x, int y, bool shown, int list, bool pulse = false);
    void setData(Sprite& s, int data);
    void initSprites();
    void choose(Game& g, bool tap);
    void pickPart(bool tap, int32_t x, int32_t y);
    void hammering(bool tap);
    void stabbing(Game& g, bool tap);
    void cutting(Game& g, bool tap);
    void fishing(bool tap);
    void useHammer(Game& g);
    void toolDone(Game& g, Tool tool);   // back to the choice, the tools slid in, the next one the controller's
    void fishSabotageComplete();
    void readyFish();
    void slideTools();
    bool touchOnPart() const;
    uint32_t now() const;
    unsigned texture(int id, int& w, int& h) const;
    void renderLayer(unsigned i, int W, int H) const;
    void refreshSprite(Sprite& s) const;

    Game* game_ = nullptr;
    AppWindow window_{*this};
    DragSprite fish_{*this, &window_};      // +0x19B's window
    std::list<Sprite> sprites_;
    CallBack complete_;
    PadTap tap_;
    bool active_ = false, processing_ = false;
    int state_ = kChoose;
    int part_ = 0;                          // +0x430
    int hits_ = 0;                          // +0x409
    int need_[3] = {4, 2, 3};               // +0x43C
    bool done_[4] = {};                     // +0x438
    int slide_ = 1;                         // +0x42C: 0 at rest, 1 the tools come in, 2 they go
    uint32_t slideStart_ = 0;               // +0x41C
    uint32_t fishFrame_ = 0;                // +0x424
    bool stickHeld_ = false;                // +0x451
    int outlineDelay_ = 0x5A;               // +0x470
    int endTimer_ = 0;                      // +0x473
    int promptTimer_ = 0;                   // +0x477
    bool debrisOn_ = false;                 // +0x408
    Sprite* tool_[3] = {};                  // +0x198, +0x199, +0x19A
    Sprite* toolLine_[3] = {};              // +0x19C, +0x19D, +0x19E
    Sprite* fishLine_ = nullptr;            // +0x19F
    Sprite* fishDone_ = nullptr;            // +0x1A0
    Sprite* stab_ = nullptr;                // +0x1A1
    Sprite* stabLine_ = nullptr;            // +0x1A2
    Sprite* cut_ = nullptr;                 // +0x1A4
    Sprite* screwdriverIn_ = nullptr;       // +0x1A5
    Sprite* cutLine_ = nullptr;             // +0x1A6
    Sprite* fishTail_ = nullptr;            // +0x1A8
    Sprite* damage_[3] = {};                // +0x192..+0x194
    Sprite* partLine_[3] = {};              // +0x195..+0x197
    Sprite* prompt_[2] = {};                // +0x474, +0x475
    Sprite* stabPrompt_ = nullptr;          // +0x476
    Debris debris_[25];                     // +0x1B0
};
