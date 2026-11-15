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
#include <vector>

namespace Gui {

enum WndMsg { MsgClick, MsgPress, MsgRelease, MsgDoubleClick, MsgHold, MsgDragStart, MsgDragEnd, MsgDrag, MsgSwipeLeft,
              MsgSwipeRight, MsgCount };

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

    std::vector<Wnd*> children;    // +0x110
    bool swiped = true;            // +0x11B: a swipe was taken since the last drag start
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
