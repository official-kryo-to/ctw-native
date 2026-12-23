// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The sinking car escaped with the controller alone, the keyboard alone, the mouse alone and touch alone: the player is out
// of the car and alive. The help names the controls of the device in use.
#include "minigame_hands.h"

static std::u16string shown;
static int ended;

static void begin(Game& g) {
    g.cars.clear();
    const int32_t at[3] = {0, 0, 0};
    Vehicle car;
    car.init(VehicleInfo{}, 0, at, 0, 0);
    car.uid = 902;
    car.seatUser[0] = -2;
    g.cars.push_back(car);
    g.playerCar = 0;
    g.player.dead = false;
    g.player.hidden = true;
    g.player.health = 88;
    SinkingCar& s = g.sinkingCar;
    s.stop();
    s.style_ = 0;
    s.hits_ = 0;
    s.needed_ = 4;
    s.tapsLeft_ = 1;
    s.bigCracks_ = 0;
    s.off_[0] = -0x28000; s.off_[1] = 0x184000;
    s.shakeLeft_ = 0;
    s.lastShoulder_ = 0;
    s.crackList_.clear();
    s.state_ = s.counter_ = s.air_ = 0;
    s.warned_ = false;
    s.fade = nullptr;
    s.fading = nullptr;
    s.splash = nullptr;
    ended = 0;
    s.done_ = [&g](bool escaped) {
        ended = escaped ? 1 : -1;
        if (escaped) g.pullPlayerOutOfCar();
    };
    s.active_ = true;
    shown.clear();
    s.setHelp(u"Tap the window", [](const std::u16string& text) { shown = text; });
}

int main() {
    Game& g = TheGame();
    Hands p(g);
    for (Hand hand : kHands) {
        p.take(hand);
        begin(g);
        SinkingCar& s = g.sinkingCar;
        p.frame();
        check(s.state_ == 2 && s.hits_ == 0, "playing, the window whole");
        const char16_t* const says = hand == Hand::Pad ? u"LB" : hand == Hand::Touch ? u"Tap the window" : u"Click";
        check(shown.find(says) != std::u16string::npos, "the help for the device");
        if (!p.points()) {   // the same shoulder over and over counts once
            for (int i = 0; i < 6; ++i) { p.left(true); p.frame(); p.left(false); p.frames(4); }
            check(s.hits_ == 1, "one shoulder alone cracks it once");
            p.left(true); p.frame(); p.right(true); p.frame(); p.release(); p.frames(4);
            check(s.lastShoulder_ == 0x200, "nor the other while the first is held");
        }
        for (int i = 0; i < 40 && s.state_ == 2; ++i) {
            if (p.points()) p.at(200.f + i, 560.f);
            else if (i & 1) p.left(true);
            else p.right(true);
            p.frame();
            p.release();
            p.frames(4);
        }
        check(s.hits_ == 4 && s.state_ >= 3, "the window is smashed");
        check(p.wait([&] { return ended != 0; }) && ended == 1, "escaped");
        check(g.playerCar == -1 && !g.player.hidden && g.player.health == 88 && !g.player.dead, "the player is out, unhurt");
    }
    // the help follows the device, and with no input the player drowns
    p.take(Hand::Pad);
    begin(g);
    check(shown.find(u"LB and RB") != std::u16string::npos, "a controller's shoulders");
    p.take(Hand::Keys);
    check(shown.find(u"Q and E") != std::u16string::npos, "then the keys");
    p.take(Hand::Touch);
    check(shown == u"Tap the window", "then the original's text");
    check(p.wait([&] { return ended != 0; }, 600) && ended == -1 && g.playerCar == 0, "no input: drowned");
    if (!failures) std::puts("sinking car devices: ok");
    return failures != 0;
}
