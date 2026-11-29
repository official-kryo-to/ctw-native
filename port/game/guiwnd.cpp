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

TouchScreen* gTouchScreen = nullptr;
std::function<void(int, int)> PlayHudSfx;
std::function<void(int, int)> PlaySfx;

// cContainerWnd::Process (cWnd::Process first, which does nothing)
void ContainerWnd::process() {
    for (size_t i = 0; i < children.size(); ++i)
        if (children[i]) children[i]->process();
}

void ContainerWnd::addChildControl(Wnd* wnd) {   // cContainerWnd::AddChildControl
    for (Wnd*& slot : children)
        if (!slot) {
            slot = wnd;
            ++childCount;
            return;
        }
}

bool ContainerWnd::removeChildControl(Wnd* wnd) {   // cContainerWnd::RemoveChildControl
    for (Wnd*& slot : children)
        if (slot && slot == wnd) {
            slot = nullptr;
            --childCount;
            return true;
        }
    return false;
}

// cButton::OnPress: a callback for the press and +0x141 start the 0x14-frame cooldown (+0x140) unless it runs
void Button::onPress(const OnClickParams& p) {
    if (enableState != 1) return;
    if (!cooldown && callbacks[MsgPress] && useCooldown) cooldown = 0x14;
    Wnd::onPress(p);
    if (pressSfx != -1 && sfxOn && PlayHudSfx) PlayHudSfx(pressSfx, 0x7F);
    pressed = true;
}

// cButton::OnClick: the same for the click, then the frame of the click (gFrontendFrameCounter)
void Button::onClick(const OnClickParams& p) {
    if (enableState != 1) return;
    if (!cooldown && callbacks[MsgClick] && useCooldown) cooldown = 0x14;
    Wnd::onClick(p);
    if (clickSfx != -1 && sfxOn && PlayHudSfx) PlayHudSfx(clickSfx, 0x7F);
    clickFrame = gTouchScreen ? gTouchScreen->frontendFrame : 0;
}

void Button::onRelease(const OnClickParams& p) {   // cButton::OnRelease
    if (enableState != 1) return;
    Wnd::onRelease(p);
    if (highlight) released = true;
}

// cButton::Process: the cooldown counts down, the sprite (else the highlight) white while it does and after.
// Not ported: the PDA theme's colour (cPda +0x17C0, cPda::DeletePdaTheme's) and the overlay app's grey 0xFF787878
// (cPda +0x2D0) while the cooldown runs: the port has neither PDA themes nor overlay apps, so the colour is white.
// Not ported: cPda::RunningAppType 0x2B's highlight alpha 0 (cSprite::SetAlphaValue): no app of type 0x2B is on this
// layer.
void Button::process() {
    if (cooldown) {
        --cooldown;
        Sprite* s = sprite ? sprite : highlight;
        if (s) s->colour = 0xFFFFFFFF;
    }
    if (pressed) processHeld();
}

// cButton::ProcessHeld: while a touch is on the button (cTouchScreen::tsIsRectOn of its screen rectangle) its hold
// ticks come every 0x14 >> rate frames (OnHoldTick at the touch's start, in client space, message 0xB), the rate up
// one every four ticks to 3; no touch on it: not pressed, the counts back to 0.
void Button::processHeld() {
    int16_t o[2];
    chainOrigin(this, o);
    TouchScreen::Touch* t = gTouchScreen ? gTouchScreen->isRectOn(o[0], o[1], (int)w, (int)h, 0, 0) : nullptr;
    if (!t) pressed = false;
    if (!t || !pressed) {
        holdFrames = 0;
        holdTicks = 0;
        holdRate = 0;
        return;
    }
    ++holdFrames;
    const uint32_t every = 0x14u >> holdRate;
    if (holdFrames % every) return;
    ++holdTicks;
    if (holdRate <= 2 && holdTicks == 4) {
        holdTicks = 0;
        ++holdRate;
    }
    holdFrames = 0;
    int16_t c[2];
    screenToClient(t->start, c);
    OnClickParams p;
    p.type = 0xB;
    p.wnd = this;
    p.x = c[0]; p.y = c[1];
    onHoldTick(p);
}

void Button::setPosition(int nx, int ny) {   // cButton::SetPosition (cWnd::SetPosition: the window has no label)
    x = nx; y = ny;
    int16_t o[2];
    chainOrigin(this, o);
    for (Sprite* s : {sprite, highlight, back})
        if (s) s->setPos(spriteOff[0] + o[0], spriteOff[1] + o[1]);
}

void Button::setSprite(Sprite* s, bool resize) {   // cButton::SetSprite
    sprite = s;
    if (!s) return;
    s->b1F = 6;
    int16_t o[2];
    chainOrigin(this, o);
    s->setPos(spriteOff[0] + o[0], spriteOff[1] + o[1]);
    if (resize) { w = s->w; h = s->h; }   // (cWnd::SetDimensions)
}

int8_t ThrowableItem::failedMoveSfxLimit = 0;
int8_t ThrowableItem::moveSfxLimit = 0;

// cThrowableItem's constructor (through cButton's with no sprite data, justification 4, no callback)
ThrowableItem::ThrowableItem(Wnd* parent, int x, int y, uint8_t index, int16_t moveSfx, int16_t throwSfx)
    : Button(parent, 0, 0, 0, 0, -1, -1), index(index), moveSfx(moveSfx), throwSfx(throwSfx) {
    setPosition(x, y);
    failedMoveSfxLimit = 0;
    moveSfxLimit = 0;
}

int ThrowableItem::numPressed() const {   // cThrowableItem::NumPressed
    int n = 0;
    if (list)
        for (const ThrowableItem* t : *list) n += t->held;
    return n;
}

// cThrowableItem::OnPress: a still item starts wobbling (with the move sample, 100, at most every 0x14 frames, if its
// sprite is shown) and is held, unless two or more of its list are held already
void ThrowableItem::onPress(const OnClickParams& p) {
    Button::onPress(p);
    if (state != 0) return;
    if (list && !list->empty() && (uint32_t)numPressed() > 1) return;
    wobbles = 0;
    wobble = 0;
    wobbleStep = 0;
    state = 1;
    if (!failedMoveSfxLimit && sprite && sprite->shown) {
        failedMoveSfxLimit = 0x14;
        if (PlaySfx) PlaySfx(moveSfx, 0x64);
    }
    held = true;
}

// cThrowableItem::OnDrag: a selected item dragged further than its threshold flies; a held one not wobbling starts to
void ThrowableItem::onDrag(const OnDragParams& p) {
    Wnd::onDrag(p);
    if (state == 2) return;
    if ((uint32_t)p.magnitude > threshold && selected) {
        setFlying();
        return;
    }
    if (state == 1 || !held) return;
    wobbles = 0;
    wobble = 0;
    wobbleStep = 0;
    state = 1;
    if (!failedMoveSfxLimit && sprite && sprite->shown) {
        failedMoveSfxLimit = 0x14;
        if (PlaySfx) PlaySfx(moveSfx, 0x64);
    }
}

// cThrowableItem::SetFlying: across by the drag's side (gTouchScreen's DragVector x: 1.0 its way, or 0), up by +0x174 +
// 1.0, the throw sample (100, at most every 0x14 frames, if shown), then its message 0xA callback
void ThrowableItem::setFlying() {
    if (state == 2) return;
    wobbleStep = 0;
    int32_t v[2] = {0, 0};
    if (gTouchScreen) gTouchScreen->dragVector(v);
    vel[0] = v[0] > 0 ? 0x1000 : v[0] < 0 ? -0x1000 : 0;
    vel[1] = lift + 0x1000;
    state = 2;
    if (!moveSfxLimit && sprite && sprite->shown) {
        moveSfxLimit = 0x14;
        if (PlaySfx) PlaySfx(throwSfx, 0x64);
    }
    if (callbacks[MsgThrown]) {
        MessageParams m;
        m.type = MsgThrown;
        m.wnd = this;
        callbacks[MsgThrown](m);
    }
}

// cThrowableItem::Process: the sprite centred on its window (offset half its width, less half its height), cButton's
// step, both sound limits down one; then, on the 1024 x 768 screen: wobbling, the offset x steps 0, then +-the step,
// every second frame turning, still after four turns; flying, it moves by 5/2048 of its speed (x its way, y always up,
// less 11), x speed x 0xF9A / 0x1000 and y x 0xE66 / 0x1000 a frame, drawn behind (render list 2) once it rises 10 or
// less a frame, and hidden and still once above -0x5D or off the screen.
void ThrowableItem::process() {
    if (!sprite) return;   // (never: the app adds an item to its windows once it has a sprite)
    sprite->setOffset((int)sprite->w / 2, -(sprite->h >> 1));
    Button::process();
    if (failedMoveSfxLimit - 1 >= 0) --failedMoveSfxLimit;
    if (moveSfxLimit - 1 >= 0) --moveSfxLimit;
    auto out = [this](int bottom) {
        return sprite->pos[0] > 0x400 || sprite->pos[0] < -(int)sprite->w || sprite->pos[1] > bottom;
    };
    if (out(0x300)) return;
    if (state == 1) {
        int32_t o;
        if ((uint32_t)++wobbleStep < 2) {
            o = wobble ? wobbleStep : -wobbleStep;
        } else {
            if ((uint32_t)++wobbles >= 4) state = 0;
            wobbleStep = 0;
            sprite->setOffset((int)sprite->w / 2, -(sprite->h >> 1));
            if (wobble) { wobble = 0; o = -wobbleStep; } else { wobble = 1; o = wobbleStep; }
        }
        sprite->setOffset(o + (int)sprite->w / 2, -(sprite->h >> 1));
        return;
    }
    if (state != 2) return;
    const int32_t dx = (int32_t)(uint32_t)((uint64_t)((int64_t)vel[0] * 5) >> 11);
    const int32_t sy = (int32_t)(uint32_t)((uint64_t)((int64_t)vel[1] * 5) >> 11);
    const int32_t dy = sy < 0 ? -sy : sy;
    sprite->setPos(sprite->pos[0] - dx, sprite->pos[1] - dy + 0xB);
    vel[0] = (int32_t)(uint32_t)((uint64_t)((int64_t)vel[0] * 0xF9A) >> 12);
    vel[1] = (int32_t)(uint32_t)((uint64_t)((int64_t)vel[1] * 0xE66) >> 12);
    if (dy - 0xC <= -2) sprite->setPriority(2);
    if (sprite->pos[1] <= -0x5D) {
        state = 0;
        sprite->show(false);
    }
    if (out(0x300)) {
        state = 0;
        sprite->show(false);
    }
}

// Gui::cPda's touch step (its loop over the five touches)
void PdaProcessInput(TouchScreen& ts, ContainerWnd* app) {
    gTouchScreen = &ts;
    if (!app) return;
    for (TouchScreen::Touch& t : ts.touches)
        if (t.active) app->processInput(ts, t);
}

}  // namespace Gui
