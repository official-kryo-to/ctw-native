// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "hotwiring.h"
#include "hud.h"
#include "gfx/assets.h"
#include "os/gamefs.h"
#include "os/pak.h"
#include "text/gxt.h"
#include "random.h"
#include <glad/gl.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr float kTwoPi = 6.2831853f;   // 0x40C90FDB
constexpr StrokeVec kLineA{624, 720}, kLineB{752, 647}, kWinder{840, 590};   // dword_E05958, E05960, E05968
constexpr float kExitX = 0x2C0, kExitY = 0x1E8;                              // AddMinigameExitButton(0x2C0, 0x1E8)

uint16_t tableEntry(const std::vector<uint8_t>& t, int i) {
    uint16_t v = 0;
    if ((size_t)(i + 1) * 2 <= t.size()) std::memcpy(&v, t.data() + i * 2, 2);
    return v;
}

// cPdaApp::OrthoCorrectionBeforeRender, mode 2: x from -(width - 1024) to 1024, y 0 to 768 (the int maths kept)
float appLeft(int W, int H) {
    const int vw = (int)((unsigned)(W * 3 * 256) / (unsigned)(H ? H : 1));
    int t = vw - 0x400;
    if (t < 0) t = vw - 0x3FF;
    return (float)(-(t >> 1) * 2);
}
}

bool HotWiring::start(const std::string& dataDir, int hotwireClass, bool showTimer, std::function<void(bool, bool)> done) {
    stop();
    if (hotwireClass != 1 && hotwireClass != 3) return false;   // (medium mode is not ported)
    std::vector<uint8_t> directory, slots, backgrounds, defs, always;
    GameFs fs;
    if (!Assets_Pak().read(0, directory) || directory.size() < 27 * 2) return false;
    if (!Assets_Pak().read(tableEntry(directory, 23), slots) || !Assets_Pak().read(tableEntry(directory, 26), backgrounds))
        return false;
    // cHotWiringApp::Init: the sprites of the class (SS_HotWire_Easy.bin or SS_HotWire_Hard.bin)
    const bool hard = hotwireClass == 3;
    if (!fs.open(dataDir) || !fs.read(hard ? "SS_HotWire_Hard.bin" : "SS_HotWire_Easy.bin", defs) || !sprites_.parse(defs) ||
        sprites_.sprites().size() < (hard ? 31u : 11u))
        return false;
    if (!fs.read("SS_AlwaysLoaded.bin", always) || !always_.parse(always) || always_.sprites().size() < 94) return false;
    const int sheet = tableEntry(slots, sprites_.sprites()[0].sheetSlot + 1);
    const int alwaysSheet = tableEntry(slots, always_.sprites()[93].sheetSlot + 1);
    sheet_ = Assets_Texture(sheet);
    alwaysSheet_ = Assets_Texture(alwaysSheet);
    if (!sheet_ || !Assets_TextureSize(sheet, &sheetW_, &sheetH_) || !alwaysSheet_ ||
        !Assets_TextureSize(alwaysSheet, &alwaysW_, &alwaysH_))
        return false;
    // the timer's frame (meta 1) and bar (meta 0): each by its own sheet slot (a texture loaded or not: 0)
    auto textureOf = [&slots](const SpriteDef& d, Tex& out) {
        const int id = tableEntry(slots, d.sheetSlot + 1);
        out.gl = Assets_Texture(id);
        if (!Assets_TextureSize(id, &out.w, &out.h)) out.gl = 0;
    };
    textureOf(sprites_.sprites()[1], timerFrame_);
    textureOf(sprites_.sprites()[0], timerBar_);
    // the help text: e_hwire.gxt (InitAppText("HWIRE")), string 0x533 - 0x52F (hard mode: 0x537 - 0x52F)
    GxtFile hwire;
    if (!hwire.load(dataDir + "/e_hwire.gxt") || hwire.count() <= (hard ? 8u : 4u)) return false;
    std::u16string helpText = hwire.get(hard ? 8 : 4);
    mode_ = hotwireClass;
    if (hard) {
        done_ = std::move(done);
        timer_ = showTimer && sprites_.sprites().size() >= 2;
        if (!startHard(backgrounds)) return false;
        help_ = helpText;
        helpShown_ = false;
        active_ = true;
        return true;
    }
    exitX_ = kExitX;
    exitY_ = kExitY;
    timerLayer_ = 5;
    timerUp_ = false;
    dashboard_ = tableEntry(backgrounds, 0x4E);
    frameLine_ = tableEntry(backgrounds, 0x4F);
    done_ = std::move(done);
    // Init_EasyMode
    screwdriver_ = {5, 0x21C, 0x286, true, 1, 0, 3};
    glow_ = {8, 0x208, 0x272, true, 1, 0, 3};
    line_ = StrokeFatLine{};
    line_.initialise(kLineA, kLineB, 120.f, 120.f, 40.f);
    linePos_ = StrokeValue{};
    linePos_.max = std::sqrt((kLineB.y - kLineA.y) * (kLineB.y - kLineA.y) + (kLineB.x - kLineA.x) * (kLineB.x - kLineA.x));
    momentum_ = StrokeMomentum{&linePos_};
    momentum_.k = 0.8f;   // (0x3F4CCCCD)
    line_.reset();
    line_.unbindAll();
    line_.bind(&momentum_);
    glowMin_ = 0; glowMax_ = 1; glowStep_ = 1.f / 3.f; glowFade_ = 1;
    inserted_[0] = {6, 0x2CB, 0x246, false, 1, 0, 5};
    inserted_[1] = {7, 0x2CB, 0x246, false, 1, 0, 5};
    lock_ = {10, 0x333, 0x23C, false, 1, 0, 6};
    arrows_[0] = {3, kWinder.x, kWinder.y, false, 1, 0, 6};
    arrows_[1] = {2, kWinder.x, kWinder.y, false, 1, 0, 6};
    revCounter_ = {9, 0x42D - 0x19F, 0x335 - 0x172, false, 1, 0, 5};
    exit_ = {93, kExitX, kExitY, true, 0, 0, 0};
    exitAlpha_ = 0;
    wind_ = StrokeWinding{};
    turn_ = StrokeValue{};
    oneWay_ = StrokeOneWay{&turn_};
    arrowMin_ = 0.5f; arrowMax_ = 1.0f; arrowStep_ = 0.1f; arrowFade_ = 1; arrowIn_ = true;
    ratchetStep_ = 0;
    zoomA_[0] = zoomB_[0] = 374; zoomA_[1] = zoomB_[1] = 218; zoomScale_ = 1;   // g_EasyMode_NoZoom
    // the timer bar, when shown: 300 frames, at (700, 720) with the bar 14, 13 in (qword_47B778); +0x72C = 5
    timer_ = showTimer && sprites_.sprites().size() >= 2;
    timerFrames_ = 0; timerLimit_ = 0x12C;
    timerX_ = 0x2BC; timerY_ = 0x2D0; timerOffX_ = 0xE; timerOffY_ = 0xD;
    epilogue_ = false;
    state_ = 0;
    finished_ = false;
    touchDown_ = false;
    // the app's init (the intro, state 1), then the transition from (0x21E, 0) to (0, 0)
    pdaState_ = 1;
    transition_.set(0x21E, 0, 0, 0);
    help_ = helpText;
    helpShown_ = false;
    active_ = true;
    return true;
}

// cPdaApp::SetTransitionOffset(Vec2d16 a, Vec2d16 b): start and current at a, the target at b, the ease from 0
void HotWiring::Transition::set(int16_t ax, int16_t ay, int16_t bx, int16_t by) {
    active = true;
    start[0] = cur[0] = ax;
    start[1] = cur[1] = ay;
    target[0] = bx;
    target[1] = by;
    t = 0;
}

// The intro's step. The ease is 3u^2 - 2u^3 with u = t / 4096 in 12 bits; each axis moves
// start + trunc(ease x (target - start)) (the product's bits 12 and up, as the original's LSR #12 takes them).
bool HotWiring::Transition::step() {
    if (!active) return true;
    if (cur[0] == target[0] && cur[1] == target[1]) return true;
    const int64_t p = (int64_t)t * t;                               // SMULL X11, W10, W10
    const int32_t a = (int32_t)(p >> 12);                          // SBFX X12, X11, #0xC, #0x20 (= LSR #0xC, low 32)
    const int64_t q = (((int64_t)t * a) << 1) & 0xFFFFFFFE000LL;   // SMULL, LSL #1, AND with the 44-bit mask
    const int64_t r = (int64_t)a * 0x3000 - q;                     // SMULL X11, W11, W13 (0x3000) then SUB
    const uint32_t s = (uint32_t)((uint64_t)r >> 12);              // LSR #0xC: the ease, 0..4096
    const int32_t dx = (int32_t)target[0] - start[0];
    const int32_t dy = (int32_t)target[1] - start[1];
    const int32_t nx = start[0] + (int32_t)((s * (uint32_t)dx) >> 12);   // MUL, ADD ... LSR#12 (32-bit)
    const int32_t ny = start[1] + (int32_t)((s * (uint32_t)dy) >> 12);
    cur[0] = (int16_t)nx;   // STRH to +0x17A
    cur[1] = (int16_t)ny;   // STRH to +0x17C
    t = (int32_t)((uint32_t)t + 0xCC);
    // cContainerWnd::SetPosition(cur): the container's offset is cur; drawnPosition reads it for every window
    return false;
}

void HotWiring::stop() {
    active_ = false;
    done_ = nullptr;
}

void HotWiring::toApp(int x, int y, int W, int H, float& ax, float& ay) const {
    const float left = appLeft(W, H);
    ax = left + x * (1024.f - left) / W;
    ay = y * 768.f / H;
}

void HotWiring::touch(bool down, int x, int y, int W, int H) {
    if (!active_ || W <= 0 || H <= 0) return;
    if (down) toApp(x, y, W, H, touchX_, touchY_);
    touchDown_ = down;
}

void HotWiring::click(int x, int y, int W, int H) {   // the exit button's window (84 x 84 about its centre)
    if (!active_ || finished_ || W <= 0 || H <= 0) return;
    float ax, ay;
    toApp(x, y, W, H, ax, ay);
    if (ax >= exitX_ - 42 && ax < exitX_ + 42 && ay >= exitY_ - 42 && ay < exitY_ + 42) finish(false, true);   // OnExitButtonPress
}

void HotWiring::finish(bool success, bool quit) {
    finished_ = true;
    auto done = std::move(done_);
    stop();
    if (done) done(success, quit);
}

// states 2..4: the region, the arrow's fade and its turn (+0x804, +0x810)
void HotWiring::winding(int sprite) {
    wind_.update(touchDown_, !touchDown_, touchX_, touchY_);
    arrowFade_ = arrowIn_ ? std::min(arrowFade_ + arrowStep_, 1.f) : std::max(arrowFade_ - arrowStep_, 0.f);
    Sprite& a = arrows_[sprite];
    a.rotation = (uint16_t)(int16_t)(int32_t)(turn_.value / -6.2831807f * 65536.f);   // (0xC0C90FD0, 16 fraction bits)
    a.alpha = (arrowMax_ - arrowMin_) * arrowFade_ + arrowMin_;
}

void HotWiring::process(uint32_t frame, float timeOfDay) {
    (void)frame;
    if (!active_ || finished_) return;
    // the intro (state 1) until it is done; the 2-frame input delay after it is not ported (see the header)
    if (pdaState_ == 1 && transition_.step()) pdaState_ = 2;
    // the help text, once: the original's DisplayHelp(text, 0, 0, false, true, false, true, null, 2, 3). Its
    // justifications are not used by the port's HUD, and its brief entry is not ported (see the header)
    if (!helpShown_ && !help_.empty()) {
        if (hud) hud->displayHelp(help_, 0, false, true);
        helpShown_ = true;
    }
    exitAlpha_ = std::min(exitAlpha_ + 0.2f, 1.f);   // (the exit button fades in: cSprite +0x70 0.2 towards +0x7C 1)
    exit_.alpha = exitAlpha_;
    // cHotWiringApp::Process: the timer counts until the epilogue; when it runs out the alarm goes off, the engine
    // stops, and the app finishes with code 1 (0x101), which cPlayerInVehicleHotwire::OnFinished takes as hotwired
    if (!epilogue_ && timer_) {
        if (++timerFrames_ >= timerLimit_) {
            if (timedOut) timedOut();
            if (hud) hud->deleteCurrentHelp();   // the help's DeleteCurrentHelp, before the finish
            finish(true, false);
            return;
        }
    }
    if (mode_ == 3) {   // cHotWiringApp::Process: Process_HardMode for the class
        processHard();
        return;
    }
    switch (state_) {
    case 0: {
        line_.update(touchDown_, !touchDown_, touchX_, touchY_);
        momentum_.update();
        const StrokeVec p = line_.position(linePos_.value);
        const int sx = (int)(p.x + (float)(0x21C - (int)kLineA.x)), sy = (int)(p.y + (float)(0x286 - (int)kLineA.y));
        screwdriver_.x = (float)sx;
        screwdriver_.y = (float)sy;
        const bool moving = momentum_.isMoving();
        glowFade_ = moving ? std::max(glowFade_ - glowStep_, 0.f) : std::min(glowFade_ + glowStep_, 1.f);
        glow_.x = (float)(sx - 0x14);
        glow_.y = (float)(sy - 0x14);
        glow_.alpha = (glowMax_ - glowMin_) * glowFade_ + glowMin_;
        const float dy = p.y - kLineB.y, dx = p.x - kLineB.x;
        if (!(std::sqrt(dy * dy + dx * dx) < 3.0f)) break;
        // in the ignition
        screwdriver_.shown = glow_.shown = false;
        inserted_[0].shown = true;
        lock_.shown = true;
        if (playSfx) playSfx(0x2EB, 0x7F);
        state_ = 1;
        zoomTo_[0] = zoomTo_[2] = 374; zoomTo_[1] = zoomTo_[3] = 218; zoomTo_[4] = 2;   // g_EasyMode_ZoomedIn
        zoomT_ = 0;
        zoomStep_ = 0.0333333351f;   // qword_479660: t 0, step 1/30
        break;
    }
    case 1: {   // the zoom: t towards 1, then the winder
        // (this frame's rectangle is the start zoom moved towards the target by t; the start becomes the target
        // at the end. Easy mode does not draw zoomed, so the rectangle is not used here.)
        zoomT_ = zoomT_ + zoomStep_ > 1.f ? 1.f : zoomT_ + zoomStep_;
        if (zoomT_ != 1.f) break;
        zoomA_[0] = zoomTo_[0]; zoomA_[1] = zoomTo_[1]; zoomB_[0] = zoomTo_[2]; zoomB_[1] = zoomTo_[3];
        zoomScale_ = zoomTo_[4];
        wind_.initialise(kWinder, 0.f, 100.f);
        arrowFade_ = 1; arrowIn_ = true;
        turn_.value = std::min(std::max(turn_.value, -kTwoPi), 0.f);   // (the old range's clamp, then the new)
        turn_.min = -kTwoPi; turn_.max = 0;
        oneWay_.mode = 2;
        arrows_[0].shown = true;
        arrows_[0].alpha = (arrowMax_ - arrowMin_) * arrowFade_ + arrowMin_;
        wind_.reset();
        wind_.unbindAll();
        wind_.bind(&oneWay_);
        state_ = 2;
        break;
    }
    case 2:
    case 4: {
        winding(0);
        if (std::fabs(turn_.value + kTwoPi) < 1e-4f) {
            if (state_ == 2) {   // a full turn: back the other way
                arrows_[0].shown = false;
                wind_.reset();
                wind_.unbindAll();
                arrowFade_ = 1; arrowIn_ = true;
                turn_.min = -kTwoPi; turn_.max = 0;
                oneWay_.mode = 0;
                arrows_[1].shown = true;
                arrows_[1].alpha = (arrowMax_ - arrowMin_) * arrowFade_ + arrowMin_;
                wind_.bind(&oneWay_);
                state_ = 3;
                ratchet();
                break;
            }
            // the second full turn: started
            arrows_[0].shown = false;
            inserted_[0].shown = inserted_[1].shown = false;
            if (playSfx) playSfx(0x191, 0x7F);   // the starter motor (BeginEpilogue)
            epilogue_ = true;                          // (+0x738)
            if (timeOfDay < 7.f || timeOfDay >= 20.f) revCounter_.shown = true;
            state_ = 5;
            break;
        }
        ratchet();
        break;
    }
    case 3: {
        winding(1);
        if (std::fabs(turn_.value) < 1e-4f) {   // back to the start: round again
            arrows_[1].shown = false;
            wind_.reset();
            wind_.unbindAll();
            arrowFade_ = 1; arrowIn_ = true;
            turn_.min = -kTwoPi; turn_.max = 0;
            oneWay_.mode = 2;
            arrows_[0].shown = true;
            arrows_[0].alpha = (arrowMax_ - arrowMin_) * arrowFade_ + arrowMin_;
            wind_.bind(&oneWay_);
            state_ = 4;
        }
        ratchet();
        break;
    }
    case 5:   // UpdateEpilogue: +0x750 = 0x101, done and started
        finish(true, false);
        return;
    }
}

// loc_808B2C: RatchetSfx::TriggerRatchetSfx (a click whenever the turn passes a quarter) and the inserted
// screwdriver's two frames, alternating every eighth of a turn
void HotWiring::ratchet() {
    const int step = (int)std::floor(turn_.value / 1.5707964f);
    if (step != ratchetStep_) {
        if (playSfx) playSfx(0x22D, 0x7F);
        ratchetStep_ = step;
    }
    const int eighth = (int)((double)turn_.value / 0.7853981633974483);   // (qword_47B328, pi / 4)
    inserted_[0].shown = (eighth & 1) == 0;
    inserted_[1].shown = (eighth & 1) != 0;
}

// ---- hard mode ------------------------------------------------------------------------------------------------

namespace {
constexpr StrokeVec kCableA{860, 690}, kCableB{895, 640};   // dword_E0598C, dword_E05994
}

void HotWiring::Glow::update() {   // cPromptAlpha's step (as Process_HardMode inlines it)
    prev = flag;
    if (flag) {
        t = t + step;
        if (t > 1.f) t = 1.f;
    } else {
        t = t - step;
        if (t < 0.f) t = 0.f;
    }
}

bool HotWiring::DigitButton::isOver(float px, float py) const {   // cRectButtonRegion::IsOver: [x, x + w) x [y, y + h)
    const int ix = (int)px, iy = (int)py;
    return x <= ix && x + w > ix && y <= iy && y + h > iy;
}

// cButtonRegion_OnDown::UpdateButtonRegion: 0 and 3 wait for no touch (then 1); 1 takes a touch that comes down on
// the button (2, highlighted: the press) or elsewhere (3); 2 follows it until it lifts (1) or leaves (3).
// The touch screen's count and the last touch's lifted flag are the app's touch state (touchDown_), as easy mode has it.
bool HotWiring::DigitButton::update(bool down, float px, float py) {
    switch (state) {
    case 0:
    case 3:
        if (!down) state = 1;
        setHighlight(false);
        return false;
    case 1:
        if (!down) { setHighlight(false); return false; }
        if (isOver(px, py)) { state = 2; setHighlight(true); return true; }
        state = 3;
        setHighlight(false);
        return false;
    case 2:
        if (!down) { state = 1; setHighlight(false); return false; }
        if (isOver(px, py)) { setHighlight(true); return false; }
        state = 3;
        setHighlight(false);
        return false;
    }
    return false;
}

StrokeVec HotWiring::sliderPoint(float lamda) const {   // cLinearSlider::ComputePoint: dir x lamda + start
    return {sliderDir_.x * lamda + sliderStart_.x, sliderDir_.y * lamda + sliderStart_.y};
}

// cLinearSlider::ReturnClosestPointParameter: the projection on the slot, kept between MinLamda (0) and MaxLamda (its
// length)
float HotWiring::sliderClosest(float px, float py) const {
    const float v = (px - sliderStart_.x) * sliderDir_.x + (py - sliderStart_.y) * sliderDir_.y;
    if (0.f > v) return 0.f;
    if (sliderLength_ < v) return sliderLength_;
    return v;
}

void HotWiring::nubSignal(int signal) {   // CableNub::ReceiveSignal
    if (signal == 1) { nubGlow_.flag = false; nubGrabbed_ = true; }
    else if (signal == 2) { nubGlow_.flag = true; nubGrabbed_ = false; }
    else { nubGlow_.t = 1.f; nubGlow_.flag = true; nubGrabbed_ = false; }
}

bool HotWiring::nubOver(float px, float py) const {   // CableNub::IsOver: its 60 x 60 rectangle at its position
    const int ix = (int)nubPos_.x, iy = (int)nubPos_.y;
    const int left = (int)(0.f + (float)ix), right = left + (int)(60.f - 0.f);
    const int top = (int)(0.f + (float)iy), bottom = top + (int)(60.f - 0.f);
    const int x = (int)px, y = (int)py;
    return left <= x && right > x && top <= y && bottom > y;
}

// cSlider::UpdateSlider (ModifyNewParamameter is cSlider's: the parameter unchanged)
void HotWiring::updateSlider() {
    const float tx = touchX_, ty = touchY_;
    auto grabIfOver = [&] {
        if (!nubOver(tx, ty)) return;
        const StrokeVec p = sliderPoint(lamda_);
        grab_ = {tx - p.x, ty - p.y};
        nubSignal(1);
        sliderState_ = 1;
    };
    if (sliderState_ == 0) {
        if (touchDown_) grabIfOver();
    } else if (sliderState_ == 1) {
        if (!touchDown_) { nubSignal(2); sliderState_ = 0; return; }
        lamda_ = sliderClosest(tx - grab_.x, ty - grab_.y);
        const StrokeVec p = sliderPoint(lamda_);
        nubPos_ = p;   // CableNub::SetPosition
        if (nubOver(tx, ty)) grab_ = {tx - p.x, ty - p.y};
        else { nubSignal(2); sliderState_ = 2; }
    } else if (sliderState_ == 2) {
        if (!touchDown_) { sliderState_ = 0; return; }
        grabIfOver();
    }
}

void HotWiring::setDigit(int i, int glyph) { buttons_[i].digit.index = 0x13 + glyph; }   // cSprite::SetSpriteData

// ResetPanelDigitAnimation: a random digit shown at half alpha, a random delay of 1 to 3 frames, unlocked
void HotWiring::resetPanelDigitAnimation(int i) {
    entered_[i] = (uint8_t)Rand16NonCritical(10);
    setDigit(i, entered_[i]);
    buttons_[i].digit.alpha = 0.5f;
    delay_[i] = 0;
    do delay_[i] = (uint8_t)Rand16NonCritical(4);
    while (delay_[i] == 0);
    hold_[i] = 0;
    locked_[i] = false;
}

// AnimatePanelDigits(hold): each unlocked digit steps on (9 to 0) every 4 frames; with hold, the digit being entered
// stays 10 frames on its code digit
void HotWiring::animatePanelDigits(bool hold) {
    for (int i = 0; i < 4; ++i) {
        if (locked_[i]) continue;
        if (hold_[i]) { --hold_[i]; continue; }
        if (--delay_[i] != 0) continue;
        entered_[i] = entered_[i] + 1 == 10 ? 0 : (uint8_t)(entered_[i] + 1);
        setDigit(i, entered_[i]);
        if (entered_[i] == code_[i] && hold && i == current_) hold_[i] = 10;
        delay_[i] = 4;
    }
}

// ResetEnteringDigits(reset): every button back to its start (its region reset, its ring up and fading in), the
// lights out, unlocked (with reset, the locked digits spin again); the first digit next, its ring alone shown.
// cSprite::SetAlpha(true) on the digit is the flag byte's bit 2, which no routine in the listing tests: the port draws
// the digit at its alpha value throughout.
void HotWiring::resetEnteringDigits(bool reset) {
    for (int i = 0; i < 4; ++i) {
        if (reset && locked_[i]) resetPanelDigitAnimation(i);
        DigitButton& b = buttons_[i];
        b.state = 0;   // cButtonRegion_OnDown::ResetButtonRegion
        b.glow.t = 1.f;
        b.glow.flag = true;
        b.ring.shown = i == 0;   // only the first digit's ring: the next one shows as it comes
        lights_[i].shown = false;
        locked_[i] = false;
    }
    current_ = 0;
}

// Init_HardMode. Not ported: the PDA's zoom rectangle (+0x17AC from g_NoZoom: the whole 1024 x 768, so nothing is
// zoomed) and its layer masks (+0x179C, +0x179D 0x7C); cPdaApp +0x188 (0x300 less the panel's height).
bool HotWiring::startHard(const std::vector<uint8_t>& backgrounds) {
    hardPanel_ = tableEntry(backgrounds, 0x50);
    hardLine_ = tableEntry(backgrounds, 0x51);
    // the four panel digits: buttons 104 square from (604, 547), 105 apart; their sprites 20 to the right
    for (int i = 0; i < 4; ++i) {
        DigitButton& b = buttons_[i];
        b = DigitButton{};
        b.glow.step = 0.25f;
        b.x = 0x25C + i * 0x69;
        b.y = 547;
        b.w = 104;
        b.h = 0x68;
        const float px = (float)(b.x + 0x14), py = 0x237;
        b.digit = {0x13, px, py, true, 0.5f, 0, 4};
        b.ring = {2, px - 20, py - 20, false, 1, 0, 4};
    }
    for (int i = 0; i < 4; ++i) {
        code_[i] = (uint8_t)Rand16NonCritical(10);
        resetPanelDigitAnimation(i);
    }
    for (int i = 0; i < 5; ++i) lights_[i] = {4 + i, 0x28A, 0x190, true, 1, 0, 0};
    // the scanner's four digits (sprite 9) from (650, 680), 29 apart; they and the first four lights are hidden
    for (int k = 0; k < 4; ++k) {
        scanner_[k] = {9, (float)(0x28A + k * 0x1D), 0x2A8, false, 1, 0, 5};
        lights_[k].priority = 5;
        lights_[k].shown = false;
    }
    lights_[4].priority = 6;
    // the cable in its slot: cLinearSlider::Initialise, its nub bound and reset
    const float dx = kCableB.x - kCableA.x, dy = kCableB.y - kCableA.y;
    const float inv = 1.f / std::sqrt(dx * dx + dy * dy);
    sliderStart_ = kCableA;
    sliderDir_ = {dx * inv, dy * inv};
    sliderLength_ = std::sqrt(dy * dy + dx * dx);
    nubGlow_ = Glow{};   // cHotWiringApp::cHotWiringApp: 0.5 to 1 by 0.1
    sliderState_ = 0;    // cSlider::Reset
    nubSignal(0);
    lamda_ = 0;
    nubPos_ = sliderPoint(0);
    cable_[0] = {0x1D, (float)(int)kCableA.x, (float)(int)kCableA.y, true, 1, 0, 5};
    cable_[1] = {3, (float)((int)kCableA.x - 8), (float)((int)kCableA.y - 13), true, nubGlow_.alpha(), 0, 5};
    plug_ = {0x1E, 0x39D, 0x28A, false, 1, 0, 5};
    // the timer bar, when shown: bottom to top, 450 frames, at (980, 390), the bar 4, 7 in; drawn in layer 4
    timerLayer_ = 4;
    timerUp_ = true;
    timerFrames_ = 0; timerLimit_ = 0x1C2;
    timerX_ = 980; timerY_ = 390; timerOffX_ = 4; timerOffY_ = 7;
    hardState_ = 0;
    current_ = 0;
    scanPos_ = scanDigit_ = 0;
    // AddMinigameExitButton(0x29E, 0x348 - 448)
    exitX_ = 0x29E;
    exitY_ = 0x348 - 448;
    exit_ = {93, exitX_, exitY_, true, 0, 0, 0};
    exitAlpha_ = 0;
    epilogue_ = false;
    state_ = 0;
    finished_ = false;
    touchDown_ = false;
    pdaState_ = 1;
    transition_.set(0x200, 0, 0, 0);
    return true;
}

// Process_HardMode.
// Not ported: the pad's +0xE bit 0 (cPlayer::GetPad), which takes the cable and the digits as well as a touch (the
// port's input has no such bit); cAudioManager::PlaySfx's fifth argument (minus the digit, for the digit sounds:
// the port's HUD sound takes a sample and a volume); and state 5's cAudioManager +0x2D00 (0x46).
void HotWiring::processHard() {
    switch (hardState_) {
    case 0: {   // the cable
        animatePanelDigits(false);
        updateSlider();
        nubGlow_.update();
        cable_[0].x = (float)(int)nubPos_.x;   // cMultiSprite::SetPosition at the nub
        cable_[0].y = (float)(int)nubPos_.y;
        cable_[1].x = cable_[0].x - 8;
        cable_[1].y = cable_[0].y - 13;
        cable_[1].alpha = nubGlow_.alpha();
        if (!(std::fabs(lamda_ - sliderLength_) < 3.f)) break;
        cable_[0].shown = cable_[1].shown = false;
        plug_.shown = true;
        if (playSfx) playSfx(0x2B9, 0x7F);
        scanPos_ = scanDigit_ = 0;   // (one STRH over +0x4BC and +0x4BD)
        for (Sprite& s : scanner_) s.shown = true;
        hardState_ = 1;
        break;
    }
    case 1: {   // the scanner: its digits spin until each shows its code digit
        animatePanelDigits(false);
        scanDigit_ = scanDigit_ + 1 > 9 ? 0 : scanDigit_ + 1;
        for (int k = scanPos_; k < 4; ++k) scanner_[k].index = 9 + scanDigit_;
        if (code_[scanPos_] != scanDigit_) break;
        if (playSfx) playSfx(0x144, 0x7F);
        if (++scanPos_ != 4) break;
        resetEnteringDigits(false);
        hardState_ = 2;
        break;
    }
    case 2:
    case 3:
    case 4: {   // a digit: its button, its ring's fade
        animatePanelDigits(true);
        DigitButton& b = buttons_[current_];
        const bool pressed = b.update(touchDown_, touchX_, touchY_);
        b.glow.update();
        b.ring.alpha = b.glow.alpha();
        if (hardState_ == 2) {
            if (!pressed) break;
            if (entered_[current_] == code_[current_]) {
                if (playSfx) playSfx(0x144, 0x7F);
                locked_[current_] = true;
                b.digit.alpha = 1.f;
                lights_[current_].shown = true;
                hardState_ = 3;
            } else {
                if (playSfx) playSfx(0x239, 0x7F);
                if (current_ != 0) hardState_ = 4;
            }
            break;
        }
        if (!b.glow.flag) break;   // the finger is still down
        if (hardState_ == 4) {     // a wrong digit: the panel is put back
            resetEnteringDigits(true);
            hardState_ = 2;
            break;
        }
        b.ring.shown = false;
        if (current_ == 3) {   // the last: the starter (BeginEpilogue)
            if (hud) hud->deleteCurrentHelp();
            if (playSfx) playSfx(0x191, 0x7F);
            epilogue_ = true;
            hardState_ = 5;
            break;
        }
        ++current_;
        buttons_[current_].ring.shown = true;
        hardState_ = 2;
        break;
    }
    case 5:   // +0x750 = 0x101: done and started
        finish(true, false);
        return;
    }
}

void HotWiring::drawBackground(int texture, float x, float y, int W, int H) const {   // cBg::Render
    const auto at = drawnPosition(x, y);   // the window tree moves with the container's offset
    x = at.first;
    y = at.second;
    int tw = 1, th = 1;
    const unsigned gl = texture ? Assets_Texture(texture) : 0;
    if (!gl || !Assets_TextureSize(texture, &tw, &th)) return;
    const float left = appLeft(W, H), kx = W / (1024.f - left), ky = H / 768.f;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, gl);
    glColor4f(1, 1, 1, 1);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f((x - left) * kx, y * ky);
    glTexCoord2f(1, 0); glVertex2f((x + tw - left) * kx, y * ky);
    glTexCoord2f(1, 1); glVertex2f((x + tw - left) * kx, (y + th) * ky);
    glTexCoord2f(0, 1); glVertex2f((x - left) * kx, (y + th) * ky);
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

void HotWiring::drawSprite(const SpriteSet& set, unsigned tex, int tw, int th, const Sprite& s, int W, int H) const {
    if (!s.shown || s.index < 0 || s.index >= (int)set.sprites().size() || s.alpha <= 0) return;
    const SpriteDef& d = set.sprites()[s.index];
    const float left = appLeft(W, H), kx = W / (1024.f - left), ky = H / 768.f;
    const float w = d.w + 1.f, h = d.h + 1.f;
    const float a = s.rotation * 6.2831853f / 65536.f, c = std::cos(a), sn = std::sin(a);
    const float vx[4] = {-(float)d.offX, w - d.offX, w - d.offX, -(float)d.offX};
    const float vy[4] = {-(float)d.offY, -(float)d.offY, h - d.offY, h - d.offY};
    const float u[4] = {(float)d.x, d.x + w, d.x + w, (float)d.x};
    const float v[4] = {(float)d.y, (float)d.y, d.y + h, d.y + h};
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex);
    glColor4f(1, 1, 1, s.alpha);
    glBegin(GL_QUADS);
    for (int i = 0; i < 4; ++i) {
        const float px = vx[i] * c + vy[i] * sn, py = -vx[i] * sn + vy[i] * c;
        glTexCoord2f(u[i] / tw, v[i] / th);
        const auto at = drawnPosition(s.x + px, s.y + py);   // the sprite window's offset (cContainerWnd::SetPosition)
        glVertex2f((at.first - left) * kx, at.second * ky);
    }
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

// MiniGameTimerBar::Render(ox, oy): the frame and the bar are drawn only when both textures are loaded (the state 5
// check). The frame is a strip of four vertices at the timer's position: (tx, ty), (tx, ty + h), (tx + w, ty),
// (tx + w, ty + h), with the frame's texture coordinates. MiniGameTimerBar_LeftToRight::RenderBar then draws the bar
// at the position + offset, trunc(bar w x frames / limit) wide, the same way. Every vertex is 16 bits (STRH) and
// SendVertices adds the offset. The original stores y as 0x300 - oy - y (GL's y goes up); here y runs down, so y + oy
// is the same place. The texture coordinates are 2048 / width (integer division) in 1/2048 of the sheet.
void HotWiring::drawTimer(int ox, int oy, int W, int H) const {
    if (!timer_ || finished_ || !timerFrame_.gl || !timerBar_.gl) return;
    struct Vtx { uint16_t x, y, u, v; };
    const SpriteDef& frame = sprites_.sprites()[1];
    const SpriteDef& bar = sprites_.sprites()[0];
    const float left = appLeft(W, H), kx = W / (1024.f - left), ky = H / 768.f;
    // MiniGameTimerBar::SendVertices: the four vertices of a strip, the offset added, the texture coordinates scaled
    auto send = [&](const Vtx (&v)[4], const Tex& tex) {
        const int su = 0x800 / std::max(1, tex.w), sv = 0x800 / std::max(1, tex.h);
        glBindTexture(GL_TEXTURE_2D, tex.gl);
        glBegin(GL_TRIANGLE_STRIP);
        for (const Vtx& p : v) {
            const int16_t x = (int16_t)(uint16_t)(p.x + ox), y = (int16_t)(uint16_t)(p.y + oy);
            const uint16_t u = (uint16_t)(p.u * su), vv = (uint16_t)(p.v * sv);
            glTexCoord2f((int16_t)u / 2048.f, (int16_t)vv / 2048.f);
            glVertex2f((x - left) * kx, y * ky);
        }
        glEnd();
    };
    const int16_t tx = timerX_, ty = timerY_;
    const uint16_t fw = frame.w, fh = frame.h, fu = frame.x, fv = frame.y;
    const Vtx framed[4] = {
        {(uint16_t)tx, (uint16_t)ty, fu, fv},
        {(uint16_t)tx, (uint16_t)(ty + fh), fu, (uint16_t)(fv + fh)},
        {(uint16_t)(tx + fw), (uint16_t)ty, (uint16_t)(fu + fw), fv},
        {(uint16_t)(tx + fw), (uint16_t)(ty + fh), (uint16_t)(fu + fw), (uint16_t)(fv + fh)}};
    // RenderBar: fraction = frames / limit (float), width = trunc(bar w x fraction), clamped to int16
    const float fraction = (float)timerFrames_ / (float)timerLimit_;
    if (timerUp_) {
        // MiniGameTimerBar_BottomToTop::RenderBar: the bar's bottom edge at its full height, its top at
        // trunc(h - fraction x h) (clamped to int16): it fills upwards as the frames pass
        const int16_t hs = (int16_t)bar.h;
        const int top = std::clamp((int)((float)hs - fraction * (float)bar.h), -0x8000, 0x7FFF);
        const uint16_t bx = (uint16_t)(tx + timerOffX_), by = (uint16_t)(ty + timerOffY_);
        const uint16_t bw = bar.w, bh = bar.h, bu = bar.x, bv = bar.y;
        const Vtx up[4] = {
            {bx, (uint16_t)(by + bh), bu, (uint16_t)(bv + bh)},
            {(uint16_t)(bx + bw), (uint16_t)(by + bh), (uint16_t)(bu + bw), (uint16_t)(bv + bh)},
            {bx, (uint16_t)(by + top), bu, (uint16_t)(bv + top)},
            {(uint16_t)(bx + bw), (uint16_t)(by + top), (uint16_t)(bu + bw), (uint16_t)(bv + top)}};
        glEnable(GL_TEXTURE_2D);
        glColor4f(1, 1, 1, 1);
        send(framed, timerFrame_);
        send(up, timerBar_);
        glDisable(GL_TEXTURE_2D);
        return;
    }
    const int bw = std::clamp((int)((float)bar.w * fraction), -0x8000, 0x7FFF);
    const uint16_t bx = (uint16_t)(tx + timerOffX_), by = (uint16_t)(ty + timerOffY_);
    const uint16_t bh = bar.h, bu = bar.x, bv = bar.y;
    const Vtx barv[4] = {
        {bx, by, bu, bv},
        {bx, (uint16_t)(by + bh), bu, (uint16_t)(bv + bh)},
        {(uint16_t)(bx + bw), by, (uint16_t)(bu + bw), bv},
        {(uint16_t)(bx + bw), (uint16_t)(by + bh), (uint16_t)(bu + bw), (uint16_t)(bv + bh)}};
    glEnable(GL_TEXTURE_2D);
    glColor4f(1, 1, 1, 1);   // (xmmword_46AB40)
    send(framed, timerFrame_);
    send(barv, timerBar_);
    glDisable(GL_TEXTURE_2D);
}

void HotWiring::render(int W, int H) const {
    if (!active_ || W <= 0 || H <= 0) return;
    Hud_Begin(W, H);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    // cPda::Render, layers 6 down to 0: each layer's background, then its sprites
    if (mode_ == 3) {   // hard mode's windows: the panel (0x50, layer 6) and its frame (0x51, layer 1)
        std::vector<const Sprite*> all;
        for (const DigitButton& b : buttons_) { all.push_back(&b.digit); all.push_back(&b.ring); }
        for (const Sprite& s : lights_) all.push_back(&s);
        for (const Sprite& s : scanner_) all.push_back(&s);
        all.push_back(&cable_[0]);
        all.push_back(&cable_[1]);
        all.push_back(&plug_);
        for (int layer = 6; layer >= 0; --layer) {
            if (layer == 6) drawBackground(hardPanel_, 0x400 - 0x245, 0x300 - 0x140, W, H);
            if (layer == 1) drawBackground(hardLine_, 0x400 - 0x245, 0x300 - 0x140, W, H);
            if (layer == timerLayer_) drawTimer(transition_.cur[0], transition_.cur[1], W, H);
            for (const Sprite* s : all)
                if (s->priority == layer) drawSprite(sprites_, sheet_, sheetW_, sheetH_, *s, W, H);
            if (layer == 0) drawSprite(always_, alwaysSheet_, alwaysW_, alwaysH_, exit_, W, H);
        }
        Hud_End();
        return;
    }
    const Sprite* all[] = {&screwdriver_, &glow_, &inserted_[0], &inserted_[1], &arrows_[0], &arrows_[1], &lock_, &revCounter_};
    for (int layer = 6; layer >= 0; --layer) {
        if (layer == 6) drawBackground(dashboard_, 0x400 - 0x19F, 0x300 - 0x172, W, H);
        if (layer == 1) drawBackground(frameLine_, 0x400 - 0x1A2, 0x300 - 0x17A, W, H);
        if (layer == 5) drawTimer(transition_.cur[0], transition_.cur[1], W, H);   // RenderPostBGPreSprites(+0x72C)
        for (const Sprite* s : all)
            if (s->priority == layer) drawSprite(sprites_, sheet_, sheetW_, sheetH_, *s, W, H);
        if (layer == 0) drawSprite(always_, alwaysSheet_, alwaysW_, alwaysH_, exit_, W, H);
    }
    Hud_End();
}
