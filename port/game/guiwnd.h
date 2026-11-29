// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The PDA's windows (Gui::cWnd, Gui::cContainerWnd) and how a touch reaches them.
//
// Each frame the PDA hands every touch that is on to the running app (a cContainerWnd, vtable +0xE0). The container
// gives it to itself when it has no parent, then to each enabled child (+0xE4), then lets the child containers do the
// same. cContainerWnd::WindowProcessInput, for one window, when the touch is inside both the container's and the
// window's screen rectangles (their positions summed up the parent chain, 16-bit):
//   came down this frame   OnDoubleClick first if it is the second tap, then OnPress (a touch already given to a
//                          window of a group, +0x100, only goes to that group's windows)
//   came up this frame     OnClick if it was a tap, then OnRelease
//   on for 0x15 frames     OnHold, once
// in the window's client space; and from the touch screen's drag (cTouchScreen): OnDragStart at the drag's start,
// OnDragEnd at its end, OnDrag while one touch is dragged, with a swipe (OnSwipeLeft / OnSwipeRight, once a drag)
// when the drag is wider than 1/16 of the screen and less than 1/12 high. cWnd's handlers call the window's message
// callback (+0x20, one for each eWndMsg) if it has one.
#pragma once
#include "guitouch.h"
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Gui {

// (MsgThrown: cThrowableItem::SetFlying's callback, +0x70; MsgHoldTick: cWnd::OnHoldTick's, +0x78)
enum WndMsg { MsgClick, MsgPress, MsgRelease, MsgDoubleClick, MsgHold, MsgDragStart, MsgDragEnd, MsgDrag, MsgSwipeLeft,
              MsgSwipeRight, MsgThrown, MsgHoldTick, MsgCount };

// Gfx2d::cSprite: the fields of a 2D sprite that the windows and apps read and set (the app that owns it draws it).
// cSprite's constructor through AddSpriteImpl: shown, render list 0, at its position, offset 0, +0x30 0x100 each,
// +0x64 1.0, +0x6C 0.0 and +0x70 0.2, colour -1. (+0x10, a sprite's child, is none for every sprite here: AddSpriteImpl
// is given none.)
struct Sprite {
    int data = -1;                 // its cSpriteData: an index in its owner's sprite set (-1: none)
    bool shown = true;             // +0x18
    uint8_t list = 0;              // +0x1E: its render list (SetPriority)
    uint8_t b1F = 0;               // +0x1F (AddSpriteImpl's last argument)
    uint16_t w = 0, h = 0;         // GetSpriteWidth (the data's +0xC), +0x24 (the data's +0xE)
    int16_t pos[2] = {0, 0};       // +0x28
    int16_t off[2] = {0, 0};       // +0x2C
    int16_t scale[2] = {0x100, 0x100};   // +0x30, +0x32: SetSpriteScale's cFixed 20.12 >> 4
    float alpha = 1.f;             // +0x64
    bool b68 = false;              // +0x68: the alpha pulses (RefreshSprite)
    float f6C = 0.f;               // +0x6C: the pulse's phase
    float f70 = 0.2f;              // +0x70: the pulse's step, and a fade's
    uint32_t colour = 0xFFFFFFFF;  // +0x74
    float target = 1.f;            // +0x7C: the alpha a fade goes to
    bool fading = false;           // +0x80
    bool alwaysLoaded = false;     // its data is SS_AlwaysLoaded's (cTaskBar::GetSpriteDataAllwaysLoaded), not its owner's
    // a text sprite (AddSpriteImpl's text form, a cTextSprite): its string, eFont, width and eJustification
    std::u16string text;
    uint8_t font = 0;
    uint16_t textWidth = 0;
    uint8_t justify = 0;
    void show(bool on) { shown = on; }                                           // cSprite::ShowSprite
    void setPos(int x, int y) { pos[0] = (int16_t)x; pos[1] = (int16_t)y; }      // cSprite::SetSpritePos
    void setOffset(int x, int y) { off[0] = (int16_t)x; off[1] = (int16_t)y; }   // cSprite::SetSpriteOffset
    // cSprite::SetPriority: another list, and cGlobalSpriteManager::ChangeRenderList puts it last in that list
    void setPriority(unsigned p) {
        if (list == p) return;
        list = (uint8_t)p;
        order = next();
    }
    uint32_t order = 0;            // its place in its list: the lists draw their sprites as added (or moved) there
    static uint32_t next() { static uint32_t n = 0; return ++n; }
};

class Wnd;
struct MessageParams {             // cMessageParams
    int32_t type = 0;              // +0 (cOnClickParams: 0; the drags: their eWndMsg)
    Wnd* wnd = nullptr;            // +8
};
struct OnClickParams : MessageParams {   // cOnClickParams
    int32_t x = 0, y = 0;          // +0x10, +0x14 (client space)
    bool doubleClick = false;      // +0x18
    bool b19 = false;              // +0x19
};
struct OnDragParams : MessageParams {    // cOnDragStartParams (start only), cOnDragEndParams, cOnDragParams, the swipes'
    int16_t start[2] = {0, 0};     // +0x10
    int16_t end[2] = {0, 0};       // +0x14
    int32_t dir[2] = {0, 0};       // +0x18 (20.12)
    int32_t magnitude = 0;         // +0x20
};
using Callback = std::function<void(const MessageParams&)>;

class Wnd {
public:
    Wnd(Wnd* parent, int x, int y, uint32_t w, uint32_t h) : parent(parent), x(x), y(y), w(w), h(h) {}
    virtual ~Wnd() = default;
    virtual bool isContainerWnd() const { return false; }   // vtable +0x68
    virtual void onClick(const OnClickParams& p) { call(MsgClick, p); }               // +0x70 cWnd::OnClick
    virtual void onHold(const OnClickParams& p) { call(MsgHold, p); }                 // +0x78 cWnd::OnHold
    virtual void onPress(const OnClickParams& p) { call(MsgPress, p); }               // +0x80 cWnd::OnPress
    virtual void onRelease(const OnClickParams& p) { call(MsgRelease, p); }           // +0x88 cWnd::OnRelease
    virtual void onDoubleClick(const OnClickParams& p) { call(MsgDoubleClick, p); }   // +0x90 cWnd::OnDoubleClick
    virtual void onDragStart(const OnDragParams& p) { call(MsgDragStart, p); }        // +0x98 cWnd::OnDragStart
    virtual void onDragEnd(const OnDragParams& p) { call(MsgDragEnd, p); }            // +0xA0 cWnd::OnDragEnd
    virtual void onDrag(const OnDragParams& p) { call(MsgDrag, p); }                  // +0xA8 cWnd::OnDrag
    // +0xB0 cWnd::OnSwipeLeft, +0xB8 cWnd::OnSwipeRight: whether the window has the callback
    virtual bool onSwipeLeft(const OnDragParams& p) { return call(MsgSwipeLeft, p); }
    virtual bool onSwipeRight(const OnDragParams& p) { return call(MsgSwipeRight, p); }
    virtual void processInput(TouchScreen&, TouchScreen::Touch&) {}   // +0xE0 (a container's)
    virtual void process() {}                                         // +0x10 (cWnd::Process does nothing)
    void onHoldTick(const OnClickParams& p) { call(MsgHoldTick, p); }   // cWnd::OnHoldTick (no ForceUnload)

    void setMessageCallback(WndMsg m, Callback cb) { callbacks[m] = std::move(cb); }   // cWnd::SetMessageCallback
    void rectScreenSpace(int32_t r[4]) const;                         // cWnd::RectScreenSpace: x, y, w, h
    void screenToClient(const int16_t p[2], int16_t out[2]) const;   // cWnd::ConvertScreenSpaceToClientSpace

    Callback callbacks[MsgCount];  // +0x20
    Wnd* parent = nullptr;         // +0xD8
    int32_t enableState = 1;       // +0xE4
    int32_t x = 0, y = 0;          // +0xE8, +0xEC
    uint32_t w = 0, h = 0;         // +0xF0, +0xF4
    int32_t group = 0;             // +0x100

private:
    // (all but OnDrag wrap the callback in cOverlayMgr::ForceUnload: none here, the port loads no code overlays)
    bool call(WndMsg m, const MessageParams& p) {
        if (!callbacks[m]) return false;
        callbacks[m](p);
        return true;
    }
};

class ContainerWnd : public Wnd {
public:
    // slots children (+0x119); +0x11B starts set, as the constructor leaves it
    ContainerWnd(Wnd* parent, int x, int y, uint32_t w, uint32_t h, int slots)
        : Wnd(parent, x, y, w, h), children(slots, nullptr) {}
    bool isContainerWnd() const override { return true; }   // cContainerWnd::IsContainerWnd
    // cContainerWnd::ProcessInput (cPdaApp::ProcessInput branches to it)
    void processInput(TouchScreen& ts, TouchScreen::Touch& t) override;
    void windowProcessInput(Wnd* wnd, TouchScreen& ts, TouchScreen::Touch& t);   // cContainerWnd::WindowProcessInput
    void process() override;                       // cContainerWnd::Process: each child's Process
    void addChildControl(Wnd* wnd);                // cContainerWnd::AddChildControl: the first free slot, if any
    // cContainerWnd::RemoveChildControl: its slot freed (true if it was there). (A window's +0x1C, delete it with its
    // slot, is clear for every window here: their owner keeps them.)
    bool removeChildControl(Wnd* wnd);

    std::vector<Wnd*> children;    // +0x110
    uint8_t childCount = 0;        // +0x118
    bool swiped = true;            // +0x11B: a swipe was taken since the last drag start
};

// The touch screen the windows' own steps read (gTouchScreen): PdaProcessInput keeps the one it is given.
extern TouchScreen* gTouchScreen;
// cAudioManager::PlayHudSfx(sample, volume), and PlaySfx(sample, volume, 4, 2, 0, false): the game's sound
extern std::function<void(int sample, int volume)> PlayHudSfx;
extern std::function<void(int sample, int volume)> PlaySfx;

// Gui::cButton: a window with a sprite (+0x110) that follows it. Its constructors leave +0x130 0, +0x13C 0xFF, +0x138 1,
// +0x140 / +0x141 0, +0x142 1 and the hold counts 0; the one with sprite data adds the sprite (render list 0, +0x1F 6)
// at the window's screen position and takes its size, then SetPosition(x, y) and the click callback.
// Not ported: cWnd's label sprite (+0x10, SetLabel through vtable +0x40): no button on this layer has a label.
class Button : public Wnd {
public:
    Button(Wnd* parent, int x, int y, uint32_t w, uint32_t h, int16_t clickSfx, int16_t pressSfx)
        : Wnd(parent, x, y, w, h), clickSfx(clickSfx), pressSfx(pressSfx) {}
    void onClick(const OnClickParams& p) override;     // cButton::OnClick
    void onPress(const OnClickParams& p) override;     // cButton::OnPress
    void onRelease(const OnClickParams& p) override;   // cButton::OnRelease
    void process() override;                           // cButton::Process
    void processHeld();                                // cButton::ProcessHeld
    virtual void setPosition(int x, int y);            // cButton::SetPosition (vtable +0x18)
    void setSprite(Sprite* s, bool resize);            // cButton::SetSprite (its old sprite's RemoveSprite: the owner's)

    Sprite* sprite = nullptr;      // +0x110
    Sprite* highlight = nullptr;   // +0x118
    Sprite* back = nullptr;        // +0x120
    int16_t spriteOff[2] = {0, 0}; // +0x128
    bool released = false;         // +0x12C
    uint32_t clickFrame = 0;       // +0x130
    int16_t clickSfx = -1;         // +0x134
    int16_t pressSfx = -1;         // +0x136
    bool sfxOn = true;             // +0x138
    uint8_t cooldown = 0;          // +0x140
    bool useCooldown = false;      // +0x141
    bool pressed = false;          // +0x143
    uint32_t holdFrames = 0;       // +0x144
    uint32_t holdTicks = 0;        // +0x148
    uint32_t holdRate = 0;         // +0x14C
};

// Gui::cThrowableItem: a button that wobbles while pressed and is thrown by a drag (its sprite flies up the screen
// and falls away). Its constructor: no sprite data, sfx -1 both, +0x158 / +0x159 clear, state 0, threshold 8, +0x170
// (the list's count) 0, +0x174 0x3000, index (+0x18C), move and throw samples (+0x18E, +0x190), and both sound limits 0.
class ThrowableItem : public Button {
public:
    ThrowableItem(Wnd* parent, int x, int y, uint8_t index, int16_t moveSfx, int16_t throwSfx);
    void onPress(const OnClickParams& p) override;   // cThrowableItem::OnPress
    void onDrag(const OnDragParams& p) override;     // cThrowableItem::OnDrag
    void process() override;                         // cThrowableItem::Process
    void setFlying();                                // cThrowableItem::SetFlying
    int numPressed() const;                          // cThrowableItem::NumPressed: the list's pressed items

    bool selected = false;         // +0x158
    bool held = false;             // +0x159
    int32_t state = 0;             // +0x15C: 0 still, 1 wobbling, 2 flying
    uint32_t threshold = 8;        // +0x160: the drag's magnitude that throws it
    std::vector<ThrowableItem*>* list = nullptr;   // +0x168 / +0x170: the items it counts as pressed with it
    int32_t lift = 0x3000;         // +0x174
    int32_t wobble = 0;            // +0x178
    int32_t wobbleStep = 0;        // +0x17C
    int32_t wobbles = 0;           // +0x180
    int32_t vel[2] = {0, 0};       // +0x184 (20.12)
    uint8_t index = 0;             // +0x18C
    int16_t moveSfx = -1;          // +0x18E
    int16_t throwSfx = -1;         // +0x190
    static int8_t failedMoveSfxLimit;   // the static mFailedMoveSfxLimit of cThrowableItem
    static int8_t moveSfxLimit;         // the static mMoveSfxLimit of cThrowableItem
};

// The running PDA app's touch input, each frame after the touch screen's update: every touch that is on goes to the
// app. The rest of the PDA's step:
// Not ported: cPda::Enable's flag +0x1735 and cPda::DelayInput's count +0x1730 (the port's PDA is always on, no delay)
// Not ported: the app's +0x168 and +0x1718's check (no app on this layer sets them). The app's state 2 (+0x138) is
// in each app's window(): the hotwiring app's once its intro is done, the sinking car's always (no intro here).
// Not ported: cTaskBar::ProcessInput, cTaskBar::ProcessHomeButtonInput (the port has no task bar)
// Not ported: the overlay app +0x15A0 and +0x2D0 (the port has no overlay apps)
// Not ported: cPda::ProcessPadInput (the pad does not drive the PDA's windows here)
void PdaProcessInput(TouchScreen& ts, ContainerWnd* app);

}  // namespace Gui
