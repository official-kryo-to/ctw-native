// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "guiwnd.h"
#include "os/os.h"
#include <cstdlib>

namespace Gui {

namespace {
// the window chain's position: each step's 16-bit x and y summed
void chainOrigin(const Wnd* w, int16_t o[2]) {
    int32_t ox = (int16_t)w->x, oy = (int16_t)w->y;
    for (const Wnd* p = w->parent; p; p = p->parent) {
        ox = (int16_t)p->x + (int16_t)ox;
        oy = (int16_t)p->y + (int16_t)oy;
    }
    o[0] = (int16_t)ox; o[1] = (int16_t)oy;
}

bool inside(const int32_t r[4], int32_t px, int32_t py) {   // WindowProcessInput's test (left and top in)
    return r[0] <= px && r[0] + r[2] > px && r[1] <= py && r[1] + r[3] > py;
}
}

void Wnd::rectScreenSpace(int32_t r[4]) const {   // cWnd::RectScreenSpace (its bool is not read)
    int16_t o[2];
    chainOrigin(this, o);
    r[0] = o[0]; r[1] = o[1];
    r[2] = (int32_t)w; r[3] = (int32_t)h;
}

void Wnd::screenToClient(const int16_t p[2], int16_t out[2]) const {   // cWnd::ConvertScreenSpaceToClientSpace
    int16_t o[2];
    chainOrigin(this, o);
    out[0] = (int16_t)(p[0] - o[0]);
    out[1] = (int16_t)(p[1] - o[1]);
}

// cContainerWnd::ProcessInput
void ContainerWnd::processInput(TouchScreen& ts, TouchScreen::Touch& t) {
    if (!parent) windowProcessInput(this, ts, t);
    for (size_t i = 0; i < children.size(); ++i)
        if (children[i] && children[i]->enableState != 0) windowProcessInput(children[i], ts, t);
    for (size_t i = 0; i < children.size(); ++i)
        if (children[i] && children[i]->enableState != 0 && children[i]->isContainerWnd()) children[i]->processInput(ts, t);
}

// cContainerWnd::WindowProcessInput.
// Not ported: the static mbDisableInputWhileScrolling of cWnd (no list on this layer scrolls)
// Not ported: cPda::RunningAppType 0x10 with cHudApp::IsWeaponSelectClosed / cHudApp::IsWeaponSelectAnimating false,
// the HUD app's weapon select taking touches anywhere (the port's HUD app is not on this layer)
void ContainerWnd::windowProcessInput(Wnd* wnd, TouchScreen& ts, TouchScreen::Touch& t) {
    int32_t self[4], rect[4];
    rectScreenSpace(self);
    wnd->rectScreenSpace(rect);
    if (inside(self, t.pos[0], t.pos[1]) && inside(rect, t.pos[0], t.pos[1])) {
        int16_t c[2];
        wnd->screenToClient(t.pos, c);
        OnClickParams p;
        p.wnd = wnd;
        p.x = c[0]; p.y = c[1];
        if (!t.wasDown && t.down && (t.owner == 0 || t.owner == wnd->group)) {
            if (ts.doubleClicked()) {
                p.doubleClick = true;
                wnd->onDoubleClick(p);
            }
            wnd->onPress(p);
            t.owner = wnd->group != 0;
        }
        if (!t.down && t.wasDown) {
            OnClickParams r;
            r.wnd = wnd;
            r.x = c[0]; r.y = c[1];
            if (t.tap) wnd->onClick(r);
            wnd->onRelease(r);
        }
        if (t.held && !t.wasHeld) {
            OnClickParams r;
            r.wnd = wnd;
            r.x = c[0]; r.y = c[1];
            wnd->onHold(r);
        }
    }
    if (ts.dragStarted) {   // cTouchScreen::DragStarted
        rectScreenSpace(self);
        wnd->rectScreenSpace(rect);
        if (inside(self, ts.dragStart[0], ts.dragStart[1]) && inside(rect, ts.dragStart[0], ts.dragStart[1])) {
            OnDragParams p;
            p.type = MsgDragStart;
            p.wnd = wnd;
            wnd->screenToClient(ts.dragStart, p.start);
            wnd->onDragStart(p);
            swiped = false;
        }
    }
    if (ts.dragEnded()) {
        rectScreenSpace(self);
        wnd->rectScreenSpace(rect);
        if (inside(self, ts.dragEnd[0], ts.dragEnd[1]) && inside(rect, ts.dragEnd[0], ts.dragEnd[1])) {
            OnDragParams p;
            p.type = MsgDragEnd;
            p.wnd = wnd;
            ts.dragDirection(p.dir);
            p.magnitude = ts.dragMagnitude();
            wnd->screenToClient(ts.dragStart, p.start);
            wnd->screenToClient(ts.dragEnd, p.end);
            wnd->onDragEnd(p);
        }
    }
    if (!ts.isBeingDragged()) return;
    const int16_t start[2] = {ts.dragStart[0], ts.dragStart[1]}, end[2] = {ts.dragEnd[0], ts.dragEnd[1]};
    rectScreenSpace(self);
    wnd->rectScreenSpace(rect);
    if (!inside(self, end[0], end[1]) || !inside(rect, end[0], end[1])) return;
    OnDragParams p;   // (in screen space)
    p.type = MsgDrag;
    p.wnd = wnd;
    ts.dragDirection(p.dir);
    p.magnitude = ts.dragMagnitude();
    p.start[0] = start[0]; p.start[1] = start[1];
    p.end[0] = end[0]; p.end[1] = end[1];
    wnd->onDrag(p);
    // a swipe: wider than the screen's width / 16, less high than its height / 12, the first since the drag began
    const int32_t dx = p.end[0] - p.start[0], dy = p.end[1] - p.start[1];
    const uint32_t W = OS_ScreenGetWidth();
    const uint32_t H = OS_ScreenGetHeight();
    if (!((float)W / 1024.f * 64.f < (float)std::abs(dx))) return;
    if (!((float)H / 768.f * 64.f > (float)std::abs(dy))) return;
    if (swiped) return;
    OnDragParams s;
    s.type = dx >= 1 ? MsgSwipeRight : MsgSwipeLeft;
    s.wnd = wnd;
    ts.dragDirection(s.dir);
    s.magnitude = ts.dragMagnitude();
    s.start[0] = p.start[0]; s.start[1] = p.start[1];
    s.end[0] = p.end[0]; s.end[1] = p.end[1];
    const bool taken = dx >= 1 ? wnd->onSwipeRight(s) : wnd->onSwipeLeft(s);
    if (taken) swiped = true;
}

// Gui::cPda's touch step (its loop over the five touches)
void PdaProcessInput(TouchScreen& ts, ContainerWnd* app) {
    if (!app) return;
    for (TouchScreen::Touch& t : ts.touches)
        if (t.active) app->processInput(ts, t);
}

}  // namespace Gui
