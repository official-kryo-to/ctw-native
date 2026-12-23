// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "script/menupad.h"
#include "game.h"
#include "hud.h"
#include "inputprompt.h"
#include "pdamap.h"
#include "pdasettings.h"
#include "script/emailapp.h"
#include "weaponhud.h"
#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>

uint16_t PadBits(const HostPad& p) {
    return (uint16_t)((p.a ? kPadA : 0) | (p.b ? kPadB : 0) | (p.x ? kPadX : 0) | (p.y ? kPadY : 0) | (p.start ? kPadStart : 0) |
                      (p.back ? kPadBack : 0) | (p.lb ? kPadL : 0) | (p.rb ? kPadR : 0) | (p.up ? kPadUp : 0) |
                      (p.down ? kPadDown : 0) | (p.left ? kPadLeft : 0) | (p.right ? kPadRight : 0));
}

// ---- cOSWGamepad's pointer ----

int StickPointer::step(float v) {
    if (v == 0.f) return 0;
    const float a = v > 0.f ? v : -v;
    const float k = a < 0.35f ? a + a : std::fma(a, 0.46153849f, 0.53846151f);   // (0x3EEC4EC6, 0x3F09D89D)
    return (int)(v * 29.f * k);
}

// The screen's edges in the app's space (TransformTouches of its corners) are the PDA's 1024 x 768.
void StickPointer::process(int app, bool takesPad, uint16_t buttons, float x, float y) {
    if (app != app_) { x_ = 0x200; y_ = 0x180; app_ = app; }
    if (!appHasIt(app, takesPad)) { touching_ = false; return; }
    int dx = step(x), dy = step(y);
    if (app == 0x48) {   // the tattooing app: half as fast
        dx = (dx < 0 ? dx + 1 : dx) >> 1;
        dy = (dy < 0 ? dy + 1 : dy) >> 1;
    }
    if (!(buttons & kPadA)) {
        touching_ = false;
        x_ += dx;
        y_ += dy;
    } else {
        touching_ = true;
        if (app == 0x3A) { x_ = 0x200; y_ = 0x180; }   // the 2D sequence app
        else { x_ = std::max(0, x_ + dx); y_ = std::max(0, y_ + dy); }
    }
    x_ = std::clamp(x_, 0, 1024);
    y_ = std::clamp(y_, 0, 768);
}

// ---- the widget bar ----

// Not ported: the bar's sliding in and out, its buttons changing places and its submenus (cWidgetBar::ProcessTransitions)
// Not ported: the bar a help tip of the tutorial opens (cPdaHelpManager::ProcessTransitions, its state 2)
void PadWidgetBar::process(uint16_t pressed, uint16_t released, int buttons, bool resetClosed) {
    if (released & (kPadX | kPadBack)) open_ = !open_;   // (cPda::ProcessPadInput)
    const uint16_t now = pressed & (kPadL | kPadR), act = latch_ & (uint16_t)~now;
    latch_ = now;
    if (act & kPadL) index_ = index_ - 1 < 0 ? buttons - 1 : index_ - 1;
    if (act & kPadR) index_ = index_ + 1 > buttons - 1 ? 0 : index_ + 1;
    if (!open_ && (wasOpen_ || resetClosed)) index_ = 0;
    wasOpen_ = open_;
}

// ---- the menus ----

namespace {
bool gKeys = false;             // the keyboard's keys were used after the mouse
float gMouseX = -1, gMouseY = -1;

int originalApp(const Game& g) {   // ePdaApp, by the constructors of the apps
    if (!g.pdaOpen_) return 0x10;
    if (g.pda.homeOpen()) return 0;
    switch (g.pda.targetApp()) {
    case pda::kAppMap: return 0x12;
    case pda::kAppBrief: return 0x1A;
    case pda::kAppLoadSave: return 0x1C;
    case pda::kAppStats: return 0x1D;
    case pda::kAppContacts: return 0x21;
    case pda::kAppEmail: return 0x22;
    case pda::kAppSettings: return 0x29;
    case pda::kAppRadio: return 0x2A;
    case pda::kAppTradeStorage: return 0x36;
    case pda::kAppTrade: return 0x37;
    default: return 0;
    }
}

bool playing(const Game& g) {
    return !g.uiPaused && !g.cutscene && !g.sequence && !g.devMenu.open() && !g.hotwiring.active() && !g.sinkingCar.active() &&
           !g.dumpsterApp.active() && !g.engineSabotage.active() && !g.safeCrackOn_ && !g.drugVanSlash.active() && g.gameKeyboard();
}
}

bool Menu_FocusShown() {
    const InputDevice device = Host_ActiveDevice();
    return device == InputDevice::Gamepad || (device == InputDevice::KeyboardMouse && gKeys);
}
void Menu_KeyUsed() { gKeys = true; }
void Menu_PointerUsed(float x, float y, bool down) {
    if (gMouseX < 0) { gMouseX = x; gMouseY = y; }
    if (!down && std::fabs(x - gMouseX) + std::fabs(y - gMouseY) < 6.f) return;
    gMouseX = x;
    gMouseY = y;
    gKeys = false;
}

void MenuPad::update(Game& g, double seconds) {
    if (Host_ActiveDevice() == InputDevice::Gamepad) seen_ |= PadBits(Host_Pad());
    time_ = std::min(time_ + seconds, 0.2);
    for (; time_ >= 1.0 / 30.0; time_ -= 1.0 / 30.0) tick(g);
}

// The direction key to send: cContainerWnd::ProcessPadInput's order and its 0.88 of the stick, with the eight frames
// cListBox::Pad_OnDown leaves between two rows. The D-pad's first press is a key already (padKey).
int MenuPad::direction(uint16_t pressed, float x, float y, bool stick) {
    if (!stick) x = y = 0.f;
    uint16_t arrows = held_;
    if (Host_ActiveDevice() == InputDevice::KeyboardMouse) {   // PC extra: a key held repeats as the D-pad does
        const Uint8* ks = SDL_GetKeyboardState(nullptr);
        arrows = (uint16_t)((ks[SDL_SCANCODE_UP] ? kPadUp : 0) | (ks[SDL_SCANCODE_DOWN] ? kPadDown : 0) |
                            (ks[SDL_SCANCODE_LEFT] ? kPadLeft : 0) | (ks[SDL_SCANCODE_RIGHT] ? kPadRight : 0));
    }
    const int dir = arrows & kPadUp || y < -0.88f ? SDL_SCANCODE_UP : arrows & kPadDown || y > 0.88f ? SDL_SCANCODE_DOWN
                  : arrows & kPadLeft || x < -0.88f ? SDL_SCANCODE_LEFT : arrows & kPadRight || x > 0.88f ? SDL_SCANCODE_RIGHT : 0;
    const bool dpad = (pressed & (kPadUp | kPadDown | kPadLeft | kPadRight)) != 0;
    if (dir != dir_ || dpad) {
        dir_ = dir;
        delay_ = 8;
        return dpad || arrows & (kPadUp | kPadDown | kPadLeft | kPadRight) ? 0 : dir;
    }
    if (!dir || --delay_) return 0;
    delay_ = 8;
    return dir;
}

void MenuPad::tick(Game& g) {
    const bool inUse = Host_ActiveDevice() == InputDevice::Gamepad;
    const HostPad pad = inUse ? Host_Pad() : HostPad{};
    const uint16_t now = (uint16_t)(PadBits(pad) | (inUse ? seen_ : 0));
    seen_ = 0;
    const uint16_t pressed = now & (uint16_t)~held_, released = held_ & (uint16_t)~now;
    held_ = now;
    if (!inUse) bar_.close();
    const float x = pad.lx, y = -pad.ly;
    const bool confirm = pressed & kPadA && Host_GetControllerLayout() == 0;   // (padKey has a key for the classic A)
    if (g.pdaOpen_ && !g.pauseOpen && !g.mapScreen.isOpen()) { pdaTick(g, pad, pressed, released); return; }
    app_ = -1;
    pointer_.process(originalApp(g), false, 0, 0.f, 0.f);
    if (WeaponHud_WheelOpen()) {
        WeaponHud_PadSelect(g, x, y);
        if (wheelHeld_ && !(held_ & (kPadUp | kPadBack))) { wheelHeld_ = false; WeaponHud_SetWheel(g, false); }
        return;
    }
    wheelHeld_ = false;
    if (g.pauseOpen) {
        if (const int k = direction(pressed, x, y, true)) g.key(k);
        if (confirm) g.key(SDL_SCANCODE_KP_ENTER);
    } else if (g.mapScreen.isOpen()) {   // (without the PDA's art)
        if (x != 0.f || y != 0.f) g.mapScreen.pan(-x * 24.f, -y * 24.f);
        if (pad.rt > 0.5f || pad.lt > 0.5f) g.mapScreen.zoomBy(pad.rt > pad.lt ? 1.05f : 1.f / 1.05f);
    } else if (g.radio.appOpen()) {
        // cRadioApp::ProcessDpad: the stick counts when it is let go; the D-pad, L and R come as keys
        const float lx = pad.lx, ly = -pad.ly;
        const int to = lx > 0.15f ? SDL_SCANCODE_RIGHT : lx < -0.15f ? SDL_SCANCODE_LEFT
                     : ly < -0.15f ? SDL_SCANCODE_UP : ly > 0.15f ? SDL_SCANCODE_DOWN : 0;
        if (to) radioStick_ = to;
        else if (radioStick_) { const int k = radioStick_; radioStick_ = 0; g.key(k); }
    } else playTick(g, pressed, released);
    if (!g.radio.appOpen()) radioStick_ = 0;
}

// cIPhonePad::CheckForToggleWeaponSelect's part for a gamepad: Select or the D-pad's up open the wheel unless L is held
// (PC extra: not Select in the classic layout, where it is the map), and it is open for as long as they are
void MenuPad::playTick(Game& g, uint16_t pressed, uint16_t released) {
    if (!playing(g)) return;
    const uint16_t opens = Host_GetControllerLayout() == 0 ? kPadUp | kPadBack : kPadUp;
    if (pressed & opens && !(held_ & kPadL)) {
        WeaponHud_SetWheel(g, true);
        wheelHeld_ = WeaponHud_WheelOpen();
        if (wheelHeld_) return;
    }
    // cHudWeaponSelect::ProcessGamepad with the wheel closed: the D-pad let go to a side is the car radio's next or last
    // station, or without a radio the next or last weapon
    const int step = released & kPadRight ? 1 : released & kPadLeft ? -1 : 0;
    if (step && !g.radio.stepInCar(step, g) && !(held_ & kPadR)) WeaponHud_PadCycle(g, step);
}

// Not ported: the score lists' own menu (cPauseStatsApp::Scores_OnClick); the first of the lists opens
// Not ported: the list of the filters over the mails (cEmailApp::Pad_OnFilterList); its button goes to the next filter
StatsCategory MenuPad::statsCategory(int button) {
    static const StatsCategory k[4] = {StatsCategory::General, StatsCategory::Crime, StatsCategory::Money, StatsCategory::Races};
    return k[button & 3];
}

void MenuPad::pdaTick(Game& g, const HostPad& pad, uint16_t pressed, uint16_t released) {
    const int app = originalApp(g);
    if (app != app_) {
        app_ = app;
        dpad_ = false;
        wait_ = held_;
        bar_.close();
    }
    wait_ &= held_;
    released &= (uint16_t)~wait_;
    const float x = pad.lx, y = -pad.ly;
    const bool pointerApp = StickPointer::appHasIt(app, false);
    if (pressed & (kPadUp | kPadDown | kPadLeft | kPadRight)) dpad_ = true;
    else if (x != 0.f || y != 0.f) dpad_ = false;
    const bool wasTouching = pointer_.touching();
    pointer_.process(app, false, dpad_ ? 0 : held_ & (uint16_t)~wait_, dpad_ ? 0.f : x, dpad_ ? 0.f : y);
    if (pointer_.touching() && !wasTouching) pressed_ = true;

    auto* map = dynamic_cast<MapPdaApp*>(g.pda.app());
    auto* mail = dynamic_cast<EmailPdaApp*>(g.pda.app());
    const bool stats = app == 0x1D, help = g.pda.helpShown();
    if (map) {
        const Uint8* ks = SDL_GetKeyboardState(nullptr);   // PC extra: arrow keys held are the stick
        const auto held = [ks](int a, int b) { return Host_ActiveDevice() == InputDevice::KeyboardMouse && (ks[a] || ks[b]); };
        map->padFrame(x + held(SDL_SCANCODE_RIGHT, SDL_SCANCODE_D) - held(SDL_SCANCODE_LEFT, SDL_SCANCODE_A),
                      y + held(SDL_SCANCODE_DOWN, SDL_SCANCODE_S) - held(SDL_SCANCODE_UP, SDL_SCANCODE_W));
        if (!help && released & kPadA) map->setWaypoint();
        if (!help && pressed & kPadX) map->toggleCentre();
        if (pad.rt > 0.5f || pad.lt > 0.5f) map->zoom(pad.rt > pad.lt ? 1.05f : 1.f / 1.05f);   // PC extra
        if (!help) { dir_ = 0; return; }
    }
    bool act = (pressed & kPadA) != 0;
    if ((mail || stats) && !help && !(mail && mail->asking())) {
        bar_.process(pressed, released, mail ? 2 : 4, stats);
        if (act && bar_.open()) {
            act = false;
            if (stats) g.pdaStats.setCategory(statsCategory(bar_.index()));   // cPauseStatsApp::Pad_OnSelect
            else if (bar_.index()) mail->deleteOrRestore();                   // cEmailApp::Pad_OnDelete
            else mail->setFilter((mail->filter() + 1) % EmailPdaApp::kFilters);
        }
    }
    if (act && !(pointerApp && !dpad_)) g.key(SDL_SCANCODE_KP_ENTER);
    if (!g.pdaOpen_) return;
    const int k = direction(pressed, x, y, !pointerApp);
    if (k && !(bar_.open() && (mail || stats) && !(mail && mail->asking()))) g.key(k);
}

bool MenuPad::swallows(const Game& g, int k) const {
    if (Host_ActiveDevice() != InputDevice::Gamepad || !g.pdaOpen_ || g.pauseOpen) return false;
    if (k == SDL_SCANCODE_SPACE || k == SDL_SCANCODE_KP_ENTER) return true;   // X; A
    const int app = originalApp(g);
    if (g.pda.helpShown()) return false;
    if (app != 0x1D && app != 0x22) return false;
    return k == SDL_SCANCODE_Q || k == SDL_SCANCODE_E || k == SDL_SCANCODE_TAB ||
           (k == SDL_SCANCODE_M && Host_GetControllerLayout() == 1) ||
           (bar_.open() && (k == SDL_SCANCODE_UP || k == SDL_SCANCODE_DOWN || k == SDL_SCANCODE_LEFT || k == SDL_SCANCODE_RIGHT));
}

bool MenuPad::pointerShown(const Game& g) const {
    return g.pdaOpen_ && Host_ActiveDevice() == InputDevice::Gamepad && !dpad_ && StickPointer::appHasIt(originalApp(g), false);
}

pda::Touch MenuPad::pointerTouch() {
    pda::Touch t;
    t.down = pointer_.touching();
    t.pressed = pressed_;
    t.x = (float)pointer_.x();
    t.y = (float)pointer_.y();
    pressed_ = false;
    return t;
}

// cPda::Render: the pointer is the always loaded sprite 0x79 at twice its size, in front of the app; cPda::ProcessPadInput
// has it red, green while a button is down
void MenuPad::render(const Game& g) const {
    if (!pointerShown(g)) return;
    g.pda.drawFrameSprite(0x79, (float)pointer_.x(), (float)pointer_.y(), 2.f, held_ ? 0x00FF00FFu : 0xFF0000FFu);
}

void MenuPad::wheel(Game& g) {
    if (!g.mapScreen.isOpen() && !g.pdaOpen_) return;
    while (const int w = Host_PopWheel()) {
        const int down = w > 0 ? -1 : 1;
        const float zoom = w > 0 ? 1.2f : 1.f / 1.2f;
        if (g.mapScreen.isOpen()) { g.mapScreen.zoomBy(zoom); continue; }
        if (g.pda.homeOpen()) { g.pda.galleryInput(down > 0 ? SDL_SCANCODE_RIGHT : SDL_SCANCODE_LEFT); continue; }
        if (auto* m = dynamic_cast<MapPdaApp*>(g.pda.app())) m->zoom(zoom);
        else if (auto* s = dynamic_cast<SettingsPdaApp*>(g.pda.app())) s->scroll(down);
        else if (auto* b = dynamic_cast<BriefPdaApp*>(g.pda.app())) b->scroll(down);
        else if (auto* e = dynamic_cast<EmailPdaApp*>(g.pda.app())) e->scroll(down);
        else if (g.pda.targetApp() == pda::kAppStats)
            g.pdaStats.input(down > 0 ? PdaStatsApp::Input::ScrollDown : PdaStatsApp::Input::ScrollUp);
    }
}

std::string Menu_Tip(const char* keyboardMouse, const char* pad, const char* touch) {
    const InputDevice device = Host_ActiveDevice();
    if (device != InputDevice::Gamepad) return device == InputDevice::Touch ? touch : keyboardMouse;
    static const std::pair<const char*, InputAction> kButtons[] = {
        {"{A}", InputAction::Confirm}, {"{B}", InputAction::Back}, {"{X}", InputAction::Horn}, {"{Y}", InputAction::EnterExit},
        {"{LB}", InputAction::PreviousWeapon}, {"{RB}", InputAction::NextWeapon}, {"{LT}", InputAction::Brake},
        {"{RT}", InputAction::Accelerate}, {"{RS}", InputAction::ScopeZoom}, {"{Back}", InputAction::Map}};
    std::string out = pad;
    for (const auto& [name, action] : kButtons)   // (the modern layout's actions, each one's own button)
        for (size_t at; (at = out.find(name)) != std::string::npos;)
            out.replace(at, std::string(name).size(), InputPrompt(action, PcSettings{}, InputNames{}));
    return out;
}

void Menu_TipBar(const std::string& text, bool notice) {
    Hud_Rect(44.f, 684.f, 936.f, 44.f, 0x0A0E14DCu);
    Hud_Rect(44.f, 684.f, 936.f, 2.f, 0xC01820D0u);
    const float scale = std::min(0.98f, 0.98f * 910.f / std::max(1.f, Hud_TextWidth(text, 0.98f)));
    Hud_Text(512.f - Hud_TextWidth(text, scale) * 0.5f, 697.f, scale, notice ? 0xF2C230FFu : 0xDCE2E8FFu, text);
}

bool pda::MenuFinger::process(const Touch& t, float pitch, int& rows, int* across) {
    rows = 0;
    if (across) *across = 0;
    if (Host_ActiveDevice() != InputDevice::Touch) {
        down_ = false;
        x = t.x; y = t.y;
        return t.pressed;
    }
    if (t.pressed || (t.down && !down_)) {
        down_ = true;
        moved_ = false;
        x = fromX_ = t.x; y = fromY_ = t.y;
        if (t.down) return false;   // (else a whole tap between two frames)
    }
    if (!down_) return false;
    if (!t.down) { down_ = false; return !moved_; }
    if (std::fabs(t.x - x) + std::fabs(t.y - y) > 14.f) moved_ = true;
    if (!moved_) return false;
    rows = (int)((fromY_ - t.y) / pitch);
    fromY_ -= rows * pitch;
    if (across) { *across = (int)((fromX_ - t.x) / 150.f); fromX_ -= *across * 150.f; }
    return false;
}
