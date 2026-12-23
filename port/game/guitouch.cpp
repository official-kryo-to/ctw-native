// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "guitouch.h"
#include "fixedmath.h"
#include <cmath>
#include <cstdlib>

// cTouchScreen::Begin: the first free touch takes the pointer; with none free only +0x30 is stamped
void TouchScreen::begin(uintptr_t handle, int x, int y) {
    for (Touch& t : touches) {
        if (t.active) continue;
        t.active = true;
        t.handle = handle;
        t.ended = false;
        t.tap = false;
        t.swipe = t.moveDir = 0;
        t.f2C = t.owner = 0;
        t.start[0] = (int16_t)x; t.start[1] = (int16_t)y;
        t.beginFrame = frontendFrame;
        t.cur[0] = t.prev[0] = (int16_t)x;
        t.cur[1] = t.prev[1] = (int16_t)y;
        t.held = t.wasHeld = false;
        break;
    }
    lastBegin = frontendFrame;
}

// cTouchScreen::Move: the pointer's touch (the first with its handle)
void TouchScreen::move(uintptr_t handle, int x, int y) {
    for (Touch& t : touches) {
        if (t.handle != handle) continue;
        t.prev[0] = t.cur[0]; t.prev[1] = t.cur[1];
        t.cur[0] = (int16_t)x; t.cur[1] = (int16_t)y;
        return;
    }
}

// cTouchScreen::End: every touch with the pointer's handle
void TouchScreen::end(uintptr_t handle, int x, int y) {
    const int sx = (int16_t)x, sy = (int16_t)y;
    for (Touch& t : touches) {
        if (t.handle != handle) continue;
        t.pos[0] = (int16_t)x; t.pos[1] = (int16_t)y;
        t.ended = true;
        const uint32_t since = frontendFrame - t.beginFrame;
        if ((since >> 3) <= 0x270) {
            // a tap: within 31 of where it came down (of the first tap, after one); the 15-frame window opens again
            const int16_t* ref = clicks == 0 ? t.start : clickAt;
            if ((uint32_t)std::abs(sx - ref[0]) <= 0x1F && (uint32_t)std::abs(sy - ref[1]) <= 0x1F) {
                if (clicks == 0) { clickAt[0] = (int16_t)x; clickAt[1] = (int16_t)y; }
                ++clicks;
                clickTimer = 15;
                t.tap = true;
            }
            if (since <= 4) {   // a quick touch: its swipe, the longer way, of 11 or more
                const int16_t dx = (int16_t)(t.pos[0] - t.start[0]), dy = (int16_t)(t.pos[1] - t.start[1]);
                const int adx = dx < 0 ? -dx : dx;
                const int16_t ady = (int16_t)(dy < 0 ? -dy : dy);
                if (ady < (int16_t)adx) {
                    if ((adx & 0xFFFF) >= 0xB) t.swipe = dx > 0xA ? 2 : 1;
                } else if (ady >= 0xB) {
                    t.swipe = dy > 0xA ? 4 : 3;
                }
            }
        }
        // the last move's direction: x past 8 / -5 (4 / 2), then y past 6 / -9 (0x10 / 8) in its place
        t.moveDir = 0;
        const int16_t mx = (int16_t)(t.cur[0] - t.prev[0]);
        if (mx >= 1) { if (mx > 8) t.moveDir = 4; }
        else if (mx <= -5) t.moveDir = 2;
        const int16_t my = (int16_t)(t.cur[1] - t.prev[1]);
        if (my >= 1) { if (my > 6) t.moveDir = 0x10; }
        else if (my <= -9) t.moveDir = 8;
    }
}

// cTouchScreen::inputRead
void TouchScreen::inputRead() {
    dragStarted = released = false;
    if (!enabled) return;
    for (Touch& t : touches) {
        const bool wasDown = t.down;
        t.down = false;
        t.b15 = false;
        t.wasDown = wasDown;
        if (!t.active) continue;
        if (t.ended && wasDown) released = true;
        else if (t.beginFrame == frontendFrame - 1) dragStarted = true;
        swipe = t.swipe;
        if (t.handle) {
            t.pos[0] = t.cur[0]; t.pos[1] = t.cur[1];
            if (!t.ended) t.down = true;
            else if (!wasDown) t.handle = 0;   // released last frame: free the frame after
        } else {
            t.active = false;
        }
        t.wasHeld = t.held;
        if ((int32_t)(frontendFrame - t.beginFrame) >= 0x15) { t.held = true; t.tap = false; }
    }
    // the newest touch (the latest begin frame; the first's 0 frame counts as none), and the counts
    int sel = -1;
    uint32_t best = 0;
    if (touches[0].active) { best = touches[0].beginFrame; sel = best == 0 ? -1 : 0; }
    for (int i = 1; i < 5; ++i)
        if (touches[i].active && touches[i].beginFrame > best) { sel = i; best = touches[i].beginFrame; }
    held = 0;
    last[0] = touches[0].pos[0]; last[1] = touches[0].pos[1];
    count = 0;
    newest = sel == -1 ? nullptr : &touches[sel];
    for (const Touch& t : touches) {
        if (!t.active) continue;
        ++count;
        if (!t.ended) ++held;
    }
}

// cTouchScreen::Update (its bool is not read)
void TouchScreen::update() {
    swipe = 0;
    inputRead();
    if (clickTimer && --clickTimer == 0) clicks = 0;
    const int32_t n = count;
    if (n == 0 && (int32_t)(frontendFrame - lastBegin) >= 3) {
        dragStart[0] = dragStart[1] = dragEnd[0] = dragEnd[1] = 0;
    }
    if (dragStarted) { dragStart[0] = last[0]; dragStart[1] = last[1]; }
    if (n != 0) {
        dragEnd[0] = last[0]; dragEnd[1] = last[1];
        if (mode == 2) {
            f24[0] = (uint16_t)last[0]; f24[1] = (uint16_t)last[1];
            f2C = true;
        }
    }
}

// UpdateTouch's step for one pointer (TouchBegin / TouchMove / TouchEnd).
// Not ported: TouchBegin's centred-PDA offset (cPda +0x17D8: the port draws the PDA full screen)
// Not ported: cOSWGamepad::SetIsGamepadActive, the on-screen gamepad's mouse (cOSWGamepad +1: the port has none)
void TouchScreen::pointer(uintptr_t handle, int state, int x, int y) {
    if (state == 2) begin(handle, x, y);
    if (state == 3) move(handle, x, y);
    if (state == 0) end(handle, x, y);
}

bool TouchScreen::dragEnded() const {   // cTouchScreen::DragEnded
    if (!released) return false;
    if (!dragNeedsMove) return true;
    return dragStart[0] != dragEnd[0] || dragStart[1] != dragEnd[1];
}

bool TouchScreen::isBeingDragged() const {   // cTouchScreen::IsBeingDragged
    if (count != 1 || held != 1) return false;
    if (!dragNeedsMove) return true;
    return dragStart[0] != dragEnd[0] || dragStart[1] != dragEnd[1];
}

// The drag's vector, start less end, in 20.12; the controller's (+0xC) while that is in use.
void TouchScreen::dragVector(int32_t out[2]) const {   // cTouchScreen::DragVector
    if (gamepad) { out[0] = padVector[0]; out[1] = padVector[1]; return; }
    if (dragStart[0] == dragEnd[0] && dragStart[1] == dragEnd[1]) { out[0] = out[1] = 0; return; }
    out[0] = (int32_t)((uint32_t)(dragStart[0] - dragEnd[0]) << 12);
    out[1] = (int32_t)((uint32_t)(dragStart[1] - dragEnd[1]) << 12);
}

void TouchScreen::debounce() { for (Touch& t : touches) t.active = false; }   // cTouchScreen::Debounce

static uint32_t length(const int32_t v[2]) {   // FSQRT of the unsigned 64-bit square, FCVTZU
    const int64_t l2 = (int64_t)v[0] * v[0] + (int64_t)v[1] * v[1];
    return (uint32_t)std::sqrt((double)(uint64_t)l2);
}

TouchScreen::Touch* TouchScreen::isRectOn(int x, int y, int w, int h, int owner, int f2C) {   // cTouchScreen::tsIsRectOn
    for (Touch& t : touches) {
        if (!t.down) continue;
        const bool start = (uint32_t)(t.start[0] - x) < (uint32_t)w && (uint32_t)(t.start[1] - y) < (uint32_t)h;
        if (!start && !((uint32_t)(t.pos[0] - x) < (uint32_t)w && (uint32_t)(t.pos[1] - y) < (uint32_t)h)) continue;
        if (t.owner != 0 && t.owner != owner) continue;
        t.owner = owner;
        if (t.f2C == 0) t.f2C = f2C;
        return &t;
    }
    return nullptr;
}

int32_t TouchScreen::dragMagnitude() const {   // cTouchScreen::DragMagnitude
    int32_t v[2];
    dragVector(v);
    return (int32_t)length(v) >> 12;
}

void TouchScreen::dragDirection(int32_t out[2]) const {   // cTouchScreen::DragDirection
    dragVector(out);
    if (length(out) >= 0x1000) Normalise2(out);
}

float PdaExtraWidth(int W, int H) { return H > 0 && (float)W / (float)H > 1.8f ? 200.f : 0.f; }   // IsVeryWideScreen

bool TransformTouch(int ortho, int W, int H, int& x, int& y) {
    const uint32_t h = (uint32_t)H > 1 ? (uint32_t)H : 1u;
    if (ortho >= 0) {
        if (ortho & 2) {   // mode 2: 768 high, aligned right, the extra width on the left
            const float sx = (float)(((uint32_t)x * 3 << 8) / h);
            const uint32_t vw = ((uint32_t)W * 3 << 8) / (H ? (uint32_t)H : 1u);
            int32_t t = (int32_t)(vw - 0x400);
            if (t < 0) t = (int32_t)(vw - 0x3FF);
            x = (int)std::fmaf((float)(t >> 1), -2.f, sx);
            y = (int)(((uint32_t)y * 3 << 8) / h);
            return true;
        }
        if (ortho & 1) {   // mode 1: 768 high, aligned left
            x = (int)(((uint32_t)x * 3 << 8) / h);
            y = (int)(((uint32_t)y * 3 << 8) / h);
            return true;
        }
        if (ortho & 4) {   // mode 4: the 1024 x 768 stretched over the screen
            x = W ? (int)(((uint32_t)x << 10) / (uint32_t)W) : 0;
            y = (int)(((uint32_t)y * 3 << 8) / h);
            return true;
        }
        if (ortho & 0x20) {   // mode 0x20: 1024 across (less 200 pixels on a very wide screen, cPdaApp +0x12C), centred
            const float k = 1024.f / ((float)W - PdaExtraWidth(W, H));
            x = (int)std::fmaf((float)x - (float)W * 0.5f, k, 512.f);
            y = (int)std::fmaf((float)y - (float)H * 0.5f, k, 384.f);
            return true;
        }
        if (ortho & (0x40 | 0x80 | 0x100 | 0x400)) return false;
        if (ortho & 0x200) return true;   // +0x129 bit 1: as the OS has it
    }
    // the HUD's: 768 high, the extra width split about the middle
    const uint32_t vw = ((uint32_t)W * 3 << 8) / (H ? (uint32_t)H : 1u);
    int32_t t = (int32_t)(vw - 0x400);
    if (t < 0) t = (int32_t)(vw - 0x3FF);
    x = (int)(((uint32_t)x * 3 << 8) / h) - (t >> 1);
    y = (int)(((uint32_t)y * 3 << 8) / h);
    return true;
}
