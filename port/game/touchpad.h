// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// gIPhonePad: the on-screen touch controls (cIPhonePad, its thirteen cIPhoneButtons), in the HUD's space: 1024 x 768,
// 768 high, a wider screen's extra width half on each side (so x runs from -extra / 2).
//
// The left stick appears where a finger comes down in the left half's lower two thirds; its direction, one of eight
// (cIPhonePad::Process passes cPad::Update no angle but the scope's, so cPad::PadAngle takes the four direction bits), is
// the player's, and at 69 units or more he runs. The buttons stand at the places of the game's own "buttonConfig" file, moved as
// LoadInitialButtons moves them. In a vehicle there are the two pedals and, as the settings have it, two arrows or the
// stick. Accelerator to brake in one slide is the handbrake, brake to accelerator the burnout. The secondary weapon is
// thrown from a circle round the player: the drag gives the direction and the power.
//
// The pad has a cTouchScreen of its own, fed with every finger (Host_Touches), so that it does not get in the way of
// the PDA's, which follows the one pointer.
//
// Not ported: cIPhonePad::EnterMenuMode and cIPhonePad::ProcessMenuMode (mode 5: stick and buttons for the menus, which
//   the port's menus take as touches), and mode 3 (Pda +0x15A8 == 3, a minigame the port has not)
// Not ported: cIPhonePad::LoadAdjustableButtonPositions and the saved layouts 1 to 3 (cAdjustableHUDApp, the screen that
//   moves the buttons)
// Not ported: cPlayerOnFoot::HandlePlayerDive (the jump and dive roll): its button on foot, kAccelerate, is left out
// Not ported: turning the fire truck's hose with the finger (cFireTruck::SecondaryVehicleControl): it points ahead
// Not ported: the drive-by, so the weapon's button in a vehicle and throwing from one (cPlayerInVehicle::HandleDriveBy)
// Not ported: the lock-on of a double tap on the stick (action 8): the port's targeting has no locked target
// Not ported: the special vehicles' secondary weapons but the fire truck's (the tank 7, 0x25, 0x26 and the paramedic)
// Not ported: hiding the radar while the scope is up (cIPhonePad::UpdateMode's cRadar::Enabled(false))
// Not ported: the pad of JAO_B06, without weapon and pedals (cIPhonePad::UpdateWeaponSprite; the port has not the mission)
// Not ported: cIPhonePad::DisplaySelectButton (kSelect, for the multiplayer games) and cIPhonePad::SetAlpha (the HUD's fades)
#pragma once
#include "guitouch.h"
#include <cstdint>
#include <string>
#include <vector>

class Game;

class TouchPad {
public:
    enum { kStick, kBrake, kAccelerate, kLeft, kRight, kEnterExit, kSelect, kSecondary, kHorn, kSpare9, kPause, kWeapon,
           kZoom, kButtons };   // cIPhonePad +8 on: FlashButton's and EnableButton's numbers

    struct Sprite {              // what a button uses of its Gfx2d::cSprite
        int id = -1;             // in SS_AlwaysLoaded; -1: no sprite
        int x = 0, y = 0;
        float alpha = 0.f;
        int32_t scale = 0x1000;
    };
    struct Button {              // cIPhoneButton
        TouchScreen::Touch* touch = nullptr;   // +0
        int half = 0;                // +8: the config's size
        Sprite sprite, glow;         // +0x10, +0x18
        int16_t glowAt[2] = {0, 0};  // +0x20
        int16_t longHold = 0;        // +0x24
        uint16_t held = 0;           // +0x26: frames
        uint16_t flash = 0;          // +0x28: frames left to flash
        uint16_t state = 0;          // +0x2A: 1 held, 2 let go, 4 twice, 8 held long, 0x1000 thrice, 0x2000 a tap, 0x4000 lost
        int16_t box[4] = {0, 0, 0, 0};   // +0x2C: the fixed box
        int32_t priority = 0;        // +0x34
        float alphaScale = 1.f;      // +0x38
        bool anywhere = false;       // +0x40: letting go counts anywhere on the screen
        bool always = false;         // +0x41
        bool fixedBox = false;       // +0x42
        bool latched = false;        // +0x43
        bool needPress = false;      // +0x44: the finger has to come down on it; else one that slides on counts
        bool tellLost = false;       // +0x45
        bool wholeTouch = false;     // +0x46: tsIsRectOn (start or place), not tsIsRectRawOn (the place)
        bool wasOn = false;          // +0x47
        bool enabled = true;         // +0x48
        bool hudAlpha = true;        // +0x49
        bool pressed = false;        // +0x4A
        float idle = .5f, on = .9f, fade = .1f, press = .4f;   // +0x58..+0x64
        bool flashing = false, flashUp = false;                // +0x68, +0x69
    };
    struct Output {              // what the pad has pressed this frame (the actions it sets in cPad's bits)
        int direction = -1;      // the stick's, eighths clockwise from up; -1: not held
        bool run = false, fire = false, special = false, enterExit = false;
        bool accelerate = false, brake = false, handbrake = false, burnout = false, left = false, right = false;
        bool zoom = false;       // the scope's zoom, this frame
        float scope[2] = {0.f, 0.f};   // units a frame, x right and y up
        bool hose = false;       // the fire truck's
        bool thrown = false;     // the secondary weapon is let go: towards throwDir (x right, y up, 20.12), power 0..128
        int32_t throwDir[2] = {0, 0}, throwPower = 0;
        bool pausePanel = false, home = false, map = false, horn = false;   // (home, map: cTaskBar's)
    };

    bool load(const std::string& dataDir);        // cIPhonePad::LoadInitialButtons, once the screen has a size
    // The fingers since the last call. Once a frame at least, more often than the game's ticks: a quick tap is kept for
    // the next tick. Not live (a menu, a cutscene): fingers that are down do nothing until they are lifted.
    void gather(bool live, int W, int H);
    const Output& process(Game& g, bool live, int W, int H);   // cIPhonePad::Process
    void render(const Game& g, int W, int H) const;
    void flashButton(int button, int times);      // cIPhonePad::FlashButton
    bool enableButton(int button, bool on);       // cIPhonePad::EnableButton: what it was
    const Button& button(int i) const { return buttons_[i]; }
    const Output& output() const { return out_; }
    int mode() const { return mode_; }
    // cIPhonePad::RenderSecondWeaponPowerArc's direction on the screen and power; false: no arc
    bool arc(const Game& g, int32_t dir[2], int32_t& power) const;

private:
    struct Finger {
        long long id;
        uintptr_t handle;
        int x, y;
        bool sent = false;       // the touch screen has it
        bool ended = false;      // lifted
        bool dead = false;       // came down in a menu, or is done with
    };
    struct Config { int id = 0, x = 0, y = 0; float size = 0.f; };
    std::vector<Finger> fingers_;
    uintptr_t handles_ = 0;
    bool mouseWas_ = false;
    TouchScreen screen_;
    Config file_[20], config_[20];                // gButtonConfigs, before and after the move
    bool ready_ = false;
    int extra_ = 0;                               // the screen's width over 1024, halved
    int screenW_ = 0, screenH_ = 0;
    int zone_[4] = {0, 0, 0, 0};                  // the stick's: x, y, and x + width, y + height

    Button buttons_[kButtons];
    Sprite thumb_;                                // +0x5B8
    int mode_ = 0;                                // +0: 0 none, 1 on foot, 2 in a vehicle, 4 the scope
    bool away_ = true;                            // +0x5F1
    bool special_ = false;                        // +0x630
    int icons_ = 3;                               // +0x5DE: 1 the fire truck's, 3 the weapons'
    bool pressedOther_ = false;                   // a new press of fire or enter last frame (cPad +6): no throw
    bool lastHandbrake_ = false;                  // the handbrake's bit of +0x5D8
    Output out_;
    bool burnout_ = false;                        // gBurnoutButton
    // the secondary weapon
    const Button* secondary_ = nullptr;           // +0x628: the button the throw began on
    bool aiming_ = false, released_ = false;      // +0x632, +0x633
    int32_t dir_[2] = {0, 0};                     // +0x61C
    int32_t power_ = 0;                           // +0x638
    // the scope
    bool scopeDrag_ = false, zoomed_ = false;     // +0x668, +0x670
    int32_t scopeLast_[2] = {0, 0}, scopeStep_[2] = {0, 0}, scopeSpeed_[2] = {0, 0};   // +0x658, +0x660, cScrollMomentum +8
    std::u16string ammo_;                         // +0x5D0

    void configure(int W, int H);
    void init(Button& b, int sprite, int config);
    void initGlow(Button& b, int dx, int dy, int sprite);
    void remove(Button& b);
    static void setPos(Button& b, int x, int y);
    void processButton(Button& b, float idle);
    void clearButtons();
    void leave();
    void setGeneral(Game& g, bool inCar);
    void setupAccelerateBrakeButtons(bool inCar);
    void updateMode(Game& g);
    void updateWeaponSprite(Game& g);
    void updateAmmo(Game& g);
    void enableVirtualStick();
    int processVirtualStick(bool inCar);
    void processHandbrake(const Game& g);
    void checkSecondaryPressed(Game& g, Button& b);
    bool secondaryOnPress(const Game& g);
    void secondaryOnClick(const Game& g);
    void calculatePower(int x, int y, int x0, int y0);
    void processSniper();
    void processTaskBar(int W, int H);
    bool over(int x, int y) const;
    int32_t id(const Button& b) const { return (int32_t)(&b - buttons_) + 1; }
};
