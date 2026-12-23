// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cIPhonePad's controller instructions: a picture of the buttons for a move (a third of Additional.png), at the bottom of
// the screen for some seconds, when a controller is in use.
// Not ported: cIPhonePad::DeleteControllerInstructions (nothing in libGame.so calls it)
#pragma once
#include <string>

class ControllerInstructions {
public:
    enum Row { FlyingKick = 0, SearchDumpster = 1 };   // the left shoulder with A, with the D-pad's up
    // Not ported: the third row, the left shoulder with the stick and B: cHelpText::HandleHelpText (KEN_A04 is not in the port)
    ~ControllerInstructions();
    // cIPhonePad::ActivateControllerInstructions: nothing unless a controller is in use; now: OS_TimeAccurate
    void activate(int row, float seconds, double now);
    // The first half of cIPhonePad::RenderControllerInstructions: the alpha, once a frame (30 a second: the tick)
    void process(double now);
    // Its second half, the quad. PC extra: only while a controller is in use, and the letters only for the brand they are
    // the letters of, and the layout that has the kick there (the help's text names the others')
    void render(const std::string& dataDir, int width, int height);
    bool active() const { return active_; }
    bool visible() const;
    int row() const { return row_; }
    float alpha() const { return alpha_; }
    static void coords(int row, int v[2]);   // the picture's v from the top to the bottom of the quad (2048ths of the sheet)
private:
    void release();
    bool active_ = false;        // +0x600: the sprite set
    float last_ = 0.f;           // +0x60C
    float alpha_ = 0.f;          // +0x610
    float seconds_ = 0.f;        // +0x614
    int row_ = 0;                // +0x618
    unsigned texture_ = 0;
    bool loaded_ = false;
};
