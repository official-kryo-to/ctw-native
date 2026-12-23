// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// gTouchScreen: the game's touch state (cTouchScreen), from the OS's pointer events to what the PDA's windows read.
//
// Five touches (sTouch, 0x38 bytes from +0x48). The OS layer (UpdateTouch, once a frame, for pointers 1..5) turns each
// pointer's button state into Begin (pressed this frame), Move (held) or End (released this frame), at the pointer's
// position in the running app's space (TransformTouches). cGame::Process then counts gFrontendFrameCounter up and
// calls Update: inputRead turns the events into each touch's down (+2) and was-down (+1) flags, a touch released this
// frame keeps its handle one frame more and is freed the frame after; Update keeps the drag: its start (+0x34) the
// first touch's position the frame after a touch began, its end (+0x38) that position while any touch is on.
// End counts taps (a release within 31 of where the touch, or the first tap, came down, the touch begun fewer than
// 0x271 x 8 frames ago): +0x1C, which Update clears 15 frames after the last one; and a swipe (+4: 1/2 left/right,
// 3/4 up/down) of a quick touch (4 frames or fewer) that moved 11 or more.
//
// The host's left mouse button is pointer 1 (Game::tick: down the frame it goes down, or the frame the host saw a click,
// then up the frame after it comes up).
#pragma once
#include <cstdint>

struct TouchScreen {
    struct Touch {                  // sTouch
        bool active = false;        // +0
        bool wasDown = false;       // +1 (+2 of the frame before)
        bool down = false;          // +2
        bool ended = false;         // +3 (End)
        uint8_t swipe = 0;          // +4
        uint8_t moveDir = 0;        // +5 (End: the last move's direction, 2/4 x, 8/0x10 y)
        int16_t start[2] = {0, 0};  // +6
        int16_t pos[2] = {0, 0};    // +0xA
        uint32_t beginFrame = 0;    // +0x10
        bool tap = false;           // +0x14
        bool b15 = false;           // +0x15
        uintptr_t handle = 0;       // +0x18 (the OS pointer)
        int16_t cur[2] = {0, 0};    // +0x20
        int16_t prev[2] = {0, 0};   // +0x24
        bool held = false;          // +0x28 (on for 0x15 frames or more)
        bool wasHeld = false;       // +0x29
        int32_t f2C = 0;            // +0x2C
        int32_t owner = 0;          // +0x30 (cContainerWnd::WindowProcessInput: the pressed window's +0x100 != 0)
    };

    int16_t last[2] = {0, 0};       // +0 (the first touch's +0xA)
    bool dragStarted = false;       // +4
    bool released = false;          // +5
    int32_t padVector[2] = {0, 0};  // +0xC: the drag's vector while the controller is in use (a minigame sets it)
    bool gamepad = false;           // (gOSWGamepad +1: the controller is in use)
    int32_t mode = 0;               // +0x14
    bool b18 = false;               // +0x18
    int32_t clicks = 0;             // +0x1C
    int16_t clickAt[2] = {0, 0};    // +0x20
    int32_t f24[2] = {0, 0};        // +0x24
    bool f2C = false;               // +0x2C
    uint32_t lastBegin = 0xFFFFFFFF; // +0x30 (Init: -1)
    int16_t dragStart[2] = {0, 0};  // +0x34
    int16_t dragEnd[2] = {0, 0};    // +0x38
    uint8_t swipe = 0;              // +0x3D
    uint8_t clickTimer = 0;         // +0x3E
    bool dragNeedsMove = true;      // +0x3F
    Touch touches[5];               // +0x48
    Touch* newest = nullptr;        // +0x160
    int32_t count = 0;              // +0x16C: touches on
    int32_t held = 0;               // +0x170: of them not released
    bool enabled = true;            // +0x174
    uint32_t frontendFrame = 0;     // gFrontendFrameCounter (cGame::Process counts it before Update)
    // (the first values are those Init leaves: all off but +0x3F and +0x174, +0x30 -1)

    void begin(uintptr_t handle, int x, int y);   // cTouchScreen::Begin
    void move(uintptr_t handle, int x, int y);    // cTouchScreen::Move
    void end(uintptr_t handle, int x, int y);     // cTouchScreen::End
    void inputRead();                             // cTouchScreen::inputRead
    void update();                                // cTouchScreen::Update
    // UpdateTouch for one pointer: its LIB_PointerGetButton state (2 pressed, 3 held, 0 released, 1 up)
    void pointer(uintptr_t handle, int state, int x, int y);

    void debounce();                              // cTouchScreen::Debounce: the touches that are on are used up
    bool dragEnded() const;                       // cTouchScreen::DragEnded
    bool isBeingDragged() const;                  // cTouchScreen::IsBeingDragged
    bool doubleClicked() const { return released && clicks == 2; }   // cTouchScreen::DoubleClicked
    void dragVector(int32_t out[2]) const;        // cTouchScreen::DragVector (20.12)
    int32_t dragMagnitude() const;                // cTouchScreen::DragMagnitude
    void dragDirection(int32_t out[2]) const;     // cTouchScreen::DragDirection (20.12, a unit vector if 1 or longer)
    // cTouchScreen::tsIsRectOn: the first touch that is down whose start, or else its position, is in the rectangle
    // (unsigned compares from x, y) and that no other owner holds; it takes owner (+0x30) and, if its +0x2C is 0, f2C.
    Touch* isRectOn(int x, int y, int w, int h, int owner, int f2C);
};

// TransformTouches: a window pixel to the running app's space for its ortho mode (cPdaApp +0x128 and +0x129 as one
// 16-bit value; -1 with no app running: the HUD's 1024 x 768 widened to the screen's aspect). False for the modes whose
// branches are not ported:
// Not ported: TransformTouches' ortho modes 0x40, 0x80, 0x100 and 0x400 (no app on the window layer runs in them)
// Not ported: the centred PDA's scale (cPda +0x17D8, cGlInterface::GetDevicePDAScale: the port draws the PDA full screen)
float PdaExtraWidth(int W, int H);   // cPdaApp +0x12C, pixels: 200 on a screen wider than 1.8 to 1
bool TransformTouch(int ortho, int W, int H, int& x, int& y);
