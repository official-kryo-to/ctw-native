// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Searching a dumpster: gDumpsterManager (cDumpsterManager), the dumpster the player opened, and the PDA app the search
// runs in (Gui::cDumpsterWeaponStashApp).
//
// A dumpster pickup (pickups.h) shows the help 0x36E while the player stands in front of it; touching that help box
// (HUDText::IsTextBoxBeingTouched, the player in control) turns him to the dumpster and launches the search
// (cDumpsterManager::LaunchDumpster): the manager keeps the pickup and the player, and ScriptPlayer::SetDumpsterStart
// gives the player the minigame task that runs the app. A dumpster searched again within 0xE10 frames (two minutes) at
// the same place keeps the trash count it had; any other starts with five bags of trash.
#pragma once
#include "guiwnd.h"
#include "gfx/spriteset.h"
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <string>
#include <vector>

class Game;
class Pickups;
struct DumpsterTables;

class DumpsterManager {
public:
    void reset();   // cDumpsterManager::Reset: nothing launched, no pickup, five bags, the first-time help not seen
    // cDumpsterManager::LaunchDumpster(player, pickup, pos) at gGameFrameCounter frame, for the player at playerPos
    void launch(Pickups& pickups, int playerId, uint32_t pickupUid, const int32_t pos[3], const int32_t playerPos[3],
                uint32_t frame);
    // cDumpsterManager::GetPickUp: what the dumpster holds (its pickup type), 8 with no pickup, 7 for the types 20..23
    // before mission 0x3B4 is passed
    int pickUp(const Pickups& pickups, bool mission3B4Passed) const;
    int randomPickupType(const Pickups& pickups) const;   // cDumpsterManager::GetRandomPickupType (10: none)
    int ammo(const Pickups& pickups) const;               // cDumpsterManager::GetAmmo: the pickup's Ammo
    void collectPickUp(Pickups& pickups) const;           // cDumpsterManager::CollectPickUp
    uint16_t dumpsterHeading(const Pickups& pickups) const;   // cDumpsterManager::GetDumpsterHeading

    bool launched = false;         // +0 (the app's DeInit clears it)
    uint32_t pickup = 0;           // +0x48: a weak pointer to the pickup (its uid here, 0 none)
    int playerId = 0;              // +0x50
    int32_t last[2] = {0, 0};      // +0x54: where the last dumpster was searched
    uint32_t lastFrame = 0;        // +0x5C
    uint8_t trash = 5;             // +0x60: the bags of trash left in it
    bool firstHelpSeen = false;    // +0x61
    // ScriptPlayer::SetDumpsterStart(callback, random stuff, heading): the game's minigame task for the app. The
    // callback (+8) is a script's; Reset leaves none and nothing in the port sets one.
    std::function<void(bool randomStuff, int16_t heading)> setDumpsterStart;
};

// Gui::cDumpsterWeaponStashApp, the search (PDA app 0x41, a 1024 x 768 container in ortho mode 4). Two layouts: the
// weapon dumpster (lid on the left) and the random stuff one (task +0x44: SetDumpsterStart's bool, on the right).
//   Init       the bags of trash (cThrowableItem, the manager's count), the pickup button at a random x, the yes / no
//              buttons, the flash, the texts; what the dumpster holds (GetPickUp, GetRandomPickupType) and its sprites
//              (dumpster_tables.bin); the minigame camera 10 units along the view's right (left for the weapon one)
//   intro      the screen slides in by 20 a frame from +-0x200 (ProcessIntro), then the app runs (state 2)
//   state 0    a drag up from the lid's half of the screen (DragMagnitude 0x29 or more) opens it (Top_OnDrag): help
//              0x19D (weapon) or 0x1A7 the first time / 0x1A8, sound 0x27E, the pickup's dumpster opened (state 3)
//   state 1    the contents (LoadDumpsterContents): the pickup's button and outline, a bag sprite each (one of three),
//              laid out by BuildDumpster's random layout, drawn nearest last
//   state 2    a bag pressed wobbles, dragged further than 8 it is thrown (Trash_Thrown: one bag less); a press on
//              the pickup not under a bag takes it (Pickup_Click -> GivePickupToPlayer)
//   state 3    the pickup's button glides to (0x5F, 0x35) / (0x2B2, 0x1C2) 15 a frame on each axis, the sprite palette
//              flashing every fifth frame; there and 30 / 60 frames on: finished
//   state 6    a weapon in the way: "swap?" help box; touched, the weapon is given in its place
// Leaving (the exit button, or the player 2 units or more from where he started) closes the dumpster and finishes.
// SetFinished: finished (+0x19C, code +0x19D), the minigame task's callback; the task then ends and the app goes
// (DeInit: the dumpster closed unless it was searched, the manager's launch cleared; Shutdown: the player's camera).
class DumpsterApp {
public:
    DumpsterApp() = default;
    DumpsterApp(const DumpsterApp&) = delete;   // (its windows point back at it)
    DumpsterApp& operator=(const DumpsterApp&) = delete;
    // the constructor, then Init. sprites: SS_Dumpster.bin's cSpriteData; randomStuff: the task's +0x44
    void start(Game& g, const std::vector<SpriteDef>& sprites, const DumpsterTables& tables, bool randomStuff);
    void process(Game& g);   // the PDA's frame for it: ProcessIntro while its state (+0x138) is 1, else Process
    void leave();            // cPdaApp::Process: the key 0 (Escape) clicks the exit button
    void stop(Game& g);      // the app unloaded (cPda::LoadApp): DeInit, then Shutdown
    bool active() const { return active_; }
    bool isFinished() const { return finished_; }    // IsFinished: +0x19C
    bool finishCode() const { return finishCode_; }  // FinishCode: +0x19D
    bool randomStuff() const { return random_; }     // +0x194
    int pdaState() const { return pdaState_; }       // cPdaApp +0x138: 1 the intro, 2 running
    int state() const { return state_; }             // +0x198
    int hudBottom() const { return hudBottom_; }     // cPdaApp +0x188 (40; 0x124 once the random stuff is opened)
    // the app's window with its children while it runs (the PDA's input waits for state 2)
    Gui::ContainerWnd* window() { return active_ && pdaState_ == 2 ? &window_ : nullptr; }
    // the sprites the PDA draws for it (cGlobalSpriteManager's lists: a list's sprites in the order they were added)
    const std::list<Gui::Sprite>& sprites() const { return sprites_; }
    std::vector<SpriteDef> spriteData;   // +0x130: SS_Dumpster.bin
    Gui::Button* pickupButton() { return pickup_; }
    Gui::ThrowableItem* trash(int i) { return items_[i]; }       // +0x1A8.. (the order Trash_Thrown keeps)
    int trashCount() const { return (int)count_; }               // +0x41C
    int pickupType() const { return type_; }                     // +0x208
    int stuff() const { return stuff_; }                         // +0x20C
    const Gui::Sprite* outline() const { return outline_; }      // +0x398
    const Gui::Sprite* flash() const { return flash_; }          // +0x380
    const Gui::Sprite* found() const { return found_; }          // +0x390: what the random stuff was
    bool brightPalette() const { return bright_; }               // +0x1FF: DumpsterPaletteSpritesBright.pal loaded
    int16_t slide() const { return (int16_t)slide_; }            // +0x434: the intro's offset
    bool exitPressed = false;   // cPdaApp::HasExitBeenPressed (vtable +0x130)
    bool hasTask = false;       // cPlayer::HasMiniGameTask: the minigame task that runs the app
    std::function<void()> taskComplete;   // the task's CallTaskCompleteCallback
    bool unload = false;        // cPda::LoadApp(0x10) asked for: no task any more, the game stops the app
    // cPda::Render with the app running, over the world: for each i 0..6 the app's Render(i), then the sprite list
    // 6 - i (RenderSpriteMask's outline first for the lists 2 to 4). The sprites' pulses and fades move as drawn.
    void render(int W, int H);
    const Gui::Sprite* exitSprite() const { return exit_; }      // AddMinigameExitButton's sprite
    uint16_t bgTexture = 0xFFFF;        // +0x210: the background's texture id (Init)
    std::vector<uint8_t> sheetSlots;    // gGameDir[23]: a sprite sheet's slot to its texture id (entry slot + 1)
    // a texture id's GL texture and size (cTexture: Width, +0x20); the PAK's (Assets_Texture) unless set
    std::function<unsigned(int id, int& w, int& h)> textureOf;

private:
    friend struct DumpsterAppTestAccess;
    unsigned texture(int id, int& w, int& h) const;
    void renderLayer(unsigned i) const;   // Render(i)
    void renderBg(uint32_t pos, uint32_t size, uint32_t uv, uint32_t uvEnd) const;   // RenderBg (Vec2d16s: x low)
    void renderSpriteMask() const;
    void refreshSprite(Gui::Sprite& s) const;   // the image path of a sprite's RefreshSprite
    struct AppWindow : Gui::ContainerWnd {   // cPdaApp's container: (0, 0), 1024 x 768, 0x40 children
        explicit AppWindow(DumpsterApp& app) : Gui::ContainerWnd(nullptr, 0, 0, 0x400, 0x300, 0x40), app(app) {}
        void onRelease(const Gui::OnClickParams& p) override;   // cDumpsterWeaponStashApp::OnRelease
        DumpsterApp& app;
    };
    // AddSpriteImpl for a cSpriteData (the data's size), or a text; added at the end of its list
    Gui::Sprite* addSprite(int data, int x, int y);
    Gui::Sprite* addText(const std::u16string& text, int x, int y, uint16_t width, uint8_t justify);
    void removeSprite(Gui::Sprite*& s);   // cGlobalSpriteManager::RemoveSprite
    void processIntro();
    void transitionSprites(int dx, int dy);
    void topOnDrag(Game& g);
    void processController(Game& g);
    void showHelp(Game& g, int id, const std::u16string& text, unsigned frames, int h, int v);
    void refreshHelp(Game& g);    // PC extra: the help says what to press on the device in use
    void loadDumpsterContents();
    void buildDumpster();
    void trashOnPress(const Gui::OnClickParams& p);
    void trashThrown(const Gui::MessageParams& p);
    void pickupClick(Game& g, int x, int y);
    void givePickupToPlayer(Game& g, bool fromTouch);
    void swapWeapon(Game& g);
    void rejectWeapon(Game& g);
    void setFinished(Game& g);
    void closeDumpster(Game& g);   // the manager's pickup's CloseDumpster, unless closed (+0x428) or searched (+0x42A)
    void onExitButtonPress();
    void collected();              // the palette bright, state 3, the counters 0 (GivePickupToPlayer's tail)

    AppWindow window_{*this};
    Gui::Wnd exitWnd_{&window_, 0, 0, 0x54, 0x54};   // AddMinigameExitButton's window (cPdaApp +0x124)
    std::list<Gui::Sprite> sprites_;
    std::vector<std::unique_ptr<Gui::Wnd>> windows_;
    std::vector<Gui::ThrowableItem*> itemList_;       // cThrowableItem's list (+0x168, the count +0x170)
    Game* game_ = nullptr;                            // (the callbacks' cPda::RunningApp)
    const DumpsterTables* tables_ = nullptr;          // dumpster_tables.bin
    bool active_ = false;
    int pdaState_ = 0;
    bool random_ = false;              // +0x194
    int lastShoulder_ = 0;             // +0x190
    int state_ = 0;                    // +0x198
    bool finished_ = false, finishCode_ = false;   // +0x19C, +0x19D
    Gui::Button* pickup_ = nullptr;    // +0x1A0
    Gui::ThrowableItem* items_[5] = {};   // +0x1A8
    bool pressLock_ = false;           // +0x1FD
    bool anyHeld_ = false;             // +0x1FE
    bool bright_ = false;              // +0x1FF
    int32_t pressAt_[2] = {0, 0};      // +0x200
    int type_ = 7, stuff_ = 10;        // +0x208, +0x20C
    Gui::Sprite* splatA_[8] = {};      // +0x238
    Gui::Sprite* splatB_[8] = {};      // +0x278
    Gui::Sprite* splatC_[8] = {};      // +0x2C0
    Gui::Sprite* splatD_[8] = {};      // +0x300
    Gui::Sprite* flash_ = nullptr;     // +0x380
    Gui::Sprite* text195_ = nullptr;   // +0x388
    Gui::Sprite* found_ = nullptr;     // +0x390
    Gui::Sprite* outline_ = nullptr;   // +0x398
    Gui::Sprite* exit_ = nullptr;      // the sprite of cPdaApp +0x124's sprite window
    Gui::Button* yes_ = nullptr;       // +0x3A0
    Gui::Button* no_ = nullptr;        // +0x3A8
    uint8_t nextId_ = 0x59;            // +0x3B0
    Gui::Sprite* trashOutline_[5] = {};   // +0x3C8
    int32_t selected_ = 0;             // +0x3F0
    uint32_t blink_ = 0;               // +0x3F4
    bool blinkOn_ = false;             // +0x3F8
    uint32_t counter_ = 0;             // +0x408
    uint32_t swaps_ = 0;               // +0x40C
    int sprite_ = 0, outlineSprite_ = 0, palette_ = 0;   // +0x410, +0x414, +0x418
    uint32_t count_ = 0;               // +0x41C
    int32_t startPos_[2] = {0, 0};     // +0x420
    bool closed_ = true;               // +0x428
    bool collectAt4_ = false;          // +0x429
    bool searched_ = false;            // +0x42A
    uint8_t flashTimer_ = 0;           // +0x42E
    bool flashOn_ = false;             // +0x42F
    int32_t slide_ = 0;                // +0x434
    bool firstVisible_ = true;         // +0x438
    int hudBottom_ = 40;               // cPdaApp +0x188
    // PC extra: the help the original shows (its text, frames and place) and what the box was given last
    int helpId_ = 0, helpH_ = 2, helpV_ = 2;
    unsigned helpFrames_ = 999999999u;
    std::u16string help_, helpShown_;
};
