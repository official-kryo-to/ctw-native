// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Hot-wiring (easy, medium, hard) won with the controller alone, the keyboard alone, the mouse alone and touch alone: the
// car's engine runs and the car is the player's. The help names the controls of the device in use.
#include "minigame_hands.h"

static bool won, over;

static void begin(Game& g, int cls) {
    g.cars.clear();
    g.cars.emplace_back();
    Vehicle& car = g.cars[0];
    car.uid = 77;
    car.hotwireClass = cls;
    car.carGenerated = true;
    g.playerCar = 0;
    g.playerSeat = 0;
    g.player.dead = false;
    g.exitCarDisabled = true;
    g.dataDir = "no-game-data";
    g.updateHotwire();   // the app's hooks; without data the app does not start, so its layout is started here
    car.engineOn = false;
    car.carGenerated = true;
    HotWiring& h = g.hotwiring;
    h.playSfx = nullptr;
    won = over = false;
    g.onHotwire = [](bool success) { won = success; over = true; };
    h.done_ = [&g, cls](bool success, bool quit) { g.hotwireOver(77, cls, success, quit); };
    h.mode_ = cls;
    h.ortho_ = cls == 2 ? 1 : 2;
    h.timer_ = false;
    if (cls == 1) h.startEasy({});
    else if (cls == 2) h.startMedium({});
    else h.startHard({});
    h.help_ = u"the original's text";
    h.helpShown_ = false;
    h.active_ = true;
}

static void result(Game& g) {
    check(over && won && !g.hotwiring.active(), "the app finished, hotwired");
    check(g.cars[0].engineOn && !g.cars[0].carGenerated, "the engine runs and the car needs no hotwiring any more");
}

static void easy(Hands& p) {
    HotWiring& h = p.g.hotwiring;
    check(p.wait([&] { return h.window() != nullptr; }), "the intro ends");
    p.frames(5);
    check(h.state_ == 0, "nothing pressed: the screwdriver stays where it is");
    if (p.points()) p.drag(624, 720, 752, 647, [&] { return h.state_ == 0; });
    else { p.act(true); p.frame(); p.act(false); }
    check(p.wait([&] { return h.state_ == 2; }), "the screwdriver is in the ignition lock");
    p.turn(840, 590, 1, [&, n = 0]() mutable { return ++n < 12; });
    check(h.state_ == 2, "turned the wrong way it stays");
    p.turn(840, 590, -1, [&] { return h.state_ == 2; });
    check(h.state_ == 3, "a full turn counterclockwise");
    p.turn(840, 590, 1, [&] { return h.state_ == 3; });
    check(h.state_ == 4, "and back");
    p.turn(840, 590, -1, [&] { return h.active(); });
}

static void medium(Hands& p) {
    HotWiring& h = p.g.hotwiring;
    static const float screws[4][2] = {{0x59, 0x215}, {0xC8, 0x216}, {0x57, 0x285}, {0xC7, 0x27E}};
    for (int i = 0; i < 4; ++i) {
        check(p.wait([&] { return h.mediumState_ == 2 && h.window(); }) && h.screw_ == i, "the next screw");
        p.turn(screws[i][0], screws[i][1], -1, [&] { return h.mediumState_ == 2; });
        check(h.screw_ == i + 1, "it is out");
    }
    check(p.wait([&] { return h.mediumState_ == 5; }), "the panel is off");
    check(!p.g.cars[0].engineOn, "the engine is still off");
    if (p.points()) {
        p.drag(124, 575, 174, 575, [&] { return h.mediumState_ == 5; });
        check(h.mediumState_ == 6, "the first wire is in place");
        p.drag(105, 575, 174, 575, [&] { return h.mediumState_ == 6; });
    } else {
        p.left(true);
        p.frames(3);
        check(h.mediumState_ == 5, "one shoulder alone does nothing");
        p.right(true);
        p.frames(3);
        p.release();
    }
    check(h.mediumState_ >= 7 && p.g.cars[0].engineOn, "both wires in place start the engine");
    check(p.wait([&] { return h.mediumState_ == 8; }), "then the twist");
    p.turn(167, 565, 1, [&] { return h.active(); });
}

static void hard(Hands& p) {
    HotWiring& h = p.g.hotwiring;
    check(p.wait([&] { return h.window() != nullptr; }), "the intro ends");
    if (p.points()) p.drag(890, 720, 925, 670, [&] { return h.hardState_ == 0; });
    else { p.act(true); p.frame(); p.act(false); }
    check(h.hardState_ != 0 && p.wait([&] { return h.hardState_ == 2; }), "plugged in, the code is read");
    for (int d = 0; d < 4; ++d) {
        check(p.wait([&] { return h.hardState_ == 2 && h.current_ == d && h.hold_[d] == 9; }, 900), "the digit shows its code");
        if (p.points()) p.at(h.buttons_[d].x + 50.f, h.buttons_[d].y + 50.f);
        else p.act(true);
        p.frame();
        check(h.locked_[d], "a press locks it");
        p.release();
        p.frame();
    }
    check(p.wait([&] { return !h.active(); }), "the starter turns");
}

static void hints(Hands& p) {
    HotWiring& h = p.g.hotwiring;
    begin(p.g, 1);
    p.take(Hand::Touch);
    const auto shows = [&](const char16_t* part) {
        const std::u16string* s = p.g.hudText.currentHelp();
        return s && s->find(part) != std::u16string::npos;
    };
    check(shows(u"the original's text"), "touch: the original's text");
    p.take(Hand::Keys);
    check(shows(u"Enter") && shows(u"Drag"), "keyboard and mouse: both ways");
    Host_TestDevice(InputDevice::Gamepad, PadBrand::PlayStation);
    p.frame();
    check(shows(u"Cross") && !shows(u"Enter"), "a PlayStation pad's button");
    Host_TestDevice(InputDevice::Gamepad, PadBrand::Xbox);
    p.frame();
    check(shows(u"Press A "), "an Xbox pad's");
    // leaving: Escape or Backspace, not the key that acts
    p.take(Hand::Keys);
    check(p.wait([&] { return h.window() != nullptr; }) && p.g.minigameKey(SDL_SCANCODE_RETURN) && h.active(), "Enter does not leave");
    p.frame();
    check(h.state_ == 1, "it acts, though it came and went between two steps");
    check(p.g.minigameKey(SDL_SCANCODE_ESCAPE) && !h.active() && over && !won && p.g.cars[0].immobiliserFired &&
          !p.g.cars[0].engineOn, "Escape gives up: the immobiliser fires, the engine stays off");
    begin(p.g, 1);
    p.take(Hand::Pad);
    check(!p.g.minigameKey(SDL_SCANCODE_ESCAPE) && h.active(), "a controller's Start is not Escape");
    check(p.g.minigameKey(SDL_SCANCODE_BACKSPACE) && !h.active(), "its right button leaves");
}

int main() {
    Game& g = TheGame();
    Hands p(g);
    for (Hand hand : kHands)
        for (int cls = 1; cls <= 3; ++cls) {
            p.take(hand);
            begin(g, cls);
            if (cls == 1) easy(p);
            else if (cls == 2) medium(p);
            else hard(p);
            result(g);
            g.hotwiring.stop();
            p.release();
            p.frames(3);
        }
    // two fingers: the first leads, the second does not pull the screwdriver away
    p.take(Hand::Touch);
    begin(g, 1);
    p.wait([&] { return g.hotwiring.window() != nullptr; });
    p.at(624, 720);
    p.frame();
    const float x = g.hotwiring.touchX_;
    p.touches.push_back({999, 5, 5, true, false});
    p.frame();
    check(g.hotwiring.touchDown_ && g.hotwiring.touchX_ == x, "a second finger leaves the first one's drag alone");
    g.hotwiring.stop();
    p.release();
    p.frames(3);
    hints(p);
    if (!failures) std::puts("hotwire devices: ok");
    return failures != 0;
}
