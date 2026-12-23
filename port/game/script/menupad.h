// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The menus' side of the controls (docs/controls-design.md): the controller's pointer (cOSWGamepad::EmulateMouse), the
// buttons the original's apps read from a pad, and, as PC extras, what keyboard, mouse and touch need on top so that
// every menu is used from start to end with any one of them.
#pragma once
#include "os/os.h"
#include "pda.h"
#include "pdastats.h"
#include <cstdint>
#include <string>

class Game;

// The pad's buttons as cOSWGamepad::UpdateGamepad packs them
enum PadBit : uint16_t {
    kPadA = 1, kPadB = 2, kPadBack = 4, kPadStart = 8, kPadRight = 0x10, kPadLeft = 0x20, kPadUp = 0x40, kPadDown = 0x80,
    kPadR = 0x100, kPadL = 0x200, kPadX = 0x400, kPadY = 0x800,
};
uint16_t PadBits(const HostPad& pad);

// cOSWGamepad::EmulateMouse: the left stick moves a pointer in the running app's space and A is its finger
class StickPointer {
public:
    // The apps that have it, by the original's ePdaApp; takesPad: the app reads the pad itself (cPdaApp +0x18C)
    static bool appHasIt(int app, bool takesPad) { return (app > 0x33 || app == 0x23 || app == 0x2B) && !takesPad; }
    static int step(float v);   // the pixels a frame at this push (-1..1)
    // One 30 Hz frame; y is positive downwards
    void process(int app, bool takesPad, uint16_t buttons, float x, float y);
    bool touching() const { return touching_; }
    int x() const { return x_; }
    int y() const { return y_; }
private:
    bool touching_ = false;       // +0
    int x_ = 0x200, y_ = 0x180;   // +4, +8
    int app_ = -1;                // the app of the frame before
};

// The widget bar (cWidgetBar) of the email and stats apps, as cEmailApp::ProcessGamepad and
// cPauseStatsApp::ProcessGamepad drive it: X or Back let go opens and closes it, L and R choose a button, A presses it
class PadWidgetBar {
public:
    bool open() const { return open_; }
    int index() const { return index_; }
    void close() { open_ = false; index_ = 0; }
    // resetClosed: the choice goes back to the first button on every frame the bar is closed (the stats app)
    void process(uint16_t pressed, uint16_t released, int buttons, bool resetClosed);
private:
    bool open_ = false, wasOpen_ = false;
    int index_ = 0;
    uint16_t latch_ = 0;          // L and R act the frame after they go down
};

class MenuPad {
public:
    void update(Game& g, double seconds);   // every display frame: runs tick at 30 Hz
    void tick(Game& g);
    void wheel(Game& g);                    // PC extra: the mouse's wheel in the open menu
    // The key a controller's button sent (padKey) is not for the menu: tick has that button
    bool swallows(const Game& g, int scancode) const;
    bool pointerShown(const Game& g) const;   // the stick's pointer is on screen and has the A button
    // The pointer as the PDA's finger; pressed: since the last call
    pda::Touch pointerTouch();
    static StatsCategory statsCategory(int button);   // the stats bar's four
    void render(const Game& g) const;       // the pointer, over the PDA (1024 x 768)
    const StickPointer& pointer() const { return pointer_; }
    PadWidgetBar& bar() { return bar_; }
    const PadWidgetBar& bar() const { return bar_; }

private:
    void pdaTick(Game& g, const HostPad& pad, uint16_t pressed, uint16_t released);
    void playTick(Game& g, uint16_t pressed, uint16_t released);
    int direction(uint16_t pressed, float x, float y, bool stick);

    StickPointer pointer_;
    PadWidgetBar bar_;
    double time_ = 0;
    uint16_t seen_ = 0, held_ = 0;   // since the last tick; at it
    uint16_t wait_ = 0;              // held since before this app: not its press
    int app_ = -1;
    int dir_ = 0, delay_ = 0;        // the held direction and the frames to its repeat
    bool dpad_ = false;              // PC extra: in an app with the pointer, the D-pad was used after the stick
    bool pressed_ = false;
    bool wheelHeld_ = false;         // the weapon wheel is open for as long as the button is held
    int radioStick_ = 0;             // cRadioApp::ProcessDpad: where the stick was pushed, until it is let go
};

// PC extra: the focus is seen while a controller or the keyboard's keys drive the menu, never with mouse or touch
bool Menu_FocusShown();
void Menu_KeyUsed();
void Menu_PointerUsed(float x, float y, bool down);

// PC extra: a line that says what the device in use does here. {A} {B} {X} {Y} {LB} {RB} {LT} {RT} {RS} {Back} in it are
// the controller's buttons by the names of its brand
std::string Menu_Tip(const char* keyboardMouse, const char* pad, const char* touch);
void Menu_TipBar(const std::string& text, bool notice = false);   // the bar at the PDA's bottom
