// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "hotwiring.h"
#include "minigameinput.h"
#include "hud.h"
#include "gfx/assets.h"
#include "os/gamefs.h"
#include "os/pak.h"
#include "text/gxt.h"
#include "devicetext.h"
#include "random.h"
#include <glad/gl.h>
#include <algorithm>
#include <cfloat>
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

// cPdaApp::OrthoCorrectionBeforeRender (no notch): mode 2 (bit 1) x from -(width - 1024) to 1024, mode 1 (bit 0) x
// from 0 to 1024 + (width - 1024); y 0 to 768 (the int maths kept)
void appSpan(int mode, int W, int H, float& left, float& right) {
    const int vw = (int)((unsigned)(W * 3 * 256) / (unsigned)(H ? H : 1));
    int t = vw - 0x400;
    if (t < 0) t = vw - 0x3FF;
    if (mode == 1) {
        left = 0.f;
        right = (float)(t >> 1) * 2.f + 1024.f;
        return;
    }
    left = (float)(-(t >> 1)) * 2.f;
    right = 1024.f;
}
}

bool HotWiring::start(const std::string& dataDir, int hotwireClass, bool showTimer, std::function<void(bool, bool)> done) {
    stop();
    if (hotwireClass < 1 || hotwireClass > 3) return false;
    std::vector<uint8_t> directory, slots, backgrounds, defs, always;
    GameFs fs;
    if (!Assets_Pak().read(0, directory) || directory.size() < 27 * 2) return false;
    if (!Assets_Pak().read(tableEntry(directory, 23), slots) || !Assets_Pak().read(tableEntry(directory, 26), backgrounds))
        return false;
    // cHotWiringApp::Init: the sprites of the class (SS_HotWire_Easy.bin, SS_HotWire_Med.bin or SS_HotWire_Hard.bin)
    const bool hard = hotwireClass == 3, medium = hotwireClass == 2;
    const char* set = hard ? "SS_HotWire_Hard.bin" : medium ? "SS_HotWire_Med.bin" : "SS_HotWire_Easy.bin";
    if (!fs.open(dataDir) || !fs.read(set, defs) || !sprites_.parse(defs) ||
        sprites_.sprites().size() < (hard ? 31u : medium ? 28u : 11u))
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
    // the help text: e_hwire.gxt (InitAppText("HWIRE")), string 0x533 - 0x52F (medium 0x535, hard 0x537)
    GxtFile hwire;
    const unsigned helpId = hard ? 8u : medium ? 6u : 4u;
    if (!hwire.load(dataDir + "/e_hwire.gxt") || hwire.count() <= helpId) return false;
    std::u16string helpText = hwire.get(helpId);
    DeviceText::Add("hwire", hwire);
    mode_ = hotwireClass;
    ortho_ = medium ? 1 : 2;   // (+0x128, as +0x75C, DisplayHelp's horizontal justification: unused by the port's HUD)
    if (medium) {
        done_ = std::move(done);
        timer_ = showTimer && sprites_.sprites().size() >= 2;
        startMedium(backgrounds);
        help_ = helpText;
        helpShown_ = false;
        active_ = true;
        return true;
    }
    if (hard) {
        done_ = std::move(done);
        timer_ = showTimer && sprites_.sprites().size() >= 2;
        if (!startHard(backgrounds)) return false;
        help_ = helpText;
        helpShown_ = false;
        active_ = true;
        return true;
    }
    done_ = std::move(done);
    timer_ = showTimer && sprites_.sprites().size() >= 2;
    startEasy(backgrounds);
    help_ = helpText;
    helpShown_ = false;
    active_ = true;
    return true;
}

// Init_EasyMode
void HotWiring::startEasy(const std::vector<uint8_t>& backgrounds) {
    exitX_ = kExitX;
    exitY_ = kExitY;
    timerLayer_ = 5;
    timerUp_ = false;
    dashboard_ = tableEntry(backgrounds, 0x4E);
    frameLine_ = tableEntry(backgrounds, 0x4F);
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
    addExitButton();
    exitAlpha_ = 0;
    wind_ = StrokeWinding{};
    turn_ = StrokeValue{};
    oneWay_ = StrokeOneWay{&turn_};
    arrowMin_ = 0.5f; arrowMax_ = 1.0f; arrowStep_ = 0.1f; arrowFade_ = 1; arrowIn_ = true;
    ratchetStep_ = 0;
    zoomA_[0] = zoomB_[0] = 374; zoomA_[1] = zoomB_[1] = 218; zoomScale_ = 1;   // g_EasyMode_NoZoom
    // the timer bar, when shown: 300 frames, at (700, 720) with the bar 14, 13 in (qword_47B778); +0x72C = 5
    timerFrames_ = 0; timerLimit_ = 0x12C;
    timerX_ = 0x2BC; timerY_ = 0x2D0; timerOffX_ = 0xE; timerOffY_ = 0xD;
    epilogue_ = false;
    state_ = 0;
    finished_ = false;
    touchDown_ = false;
    // the app's init (the intro, state 1), then the transition from (0x21E, 0) to (0, 0)
    pdaState_ = 1;
    transition_.set(0x21E, 0, 0, 0);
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
    float left, right;
    appSpan(ortho_, W, H, left, right);
    ax = left + x * (right - left) / W;
    ay = y * 768.f / H;
}

void HotWiring::touch(bool down, int x, int y, int W, int H) {
    if (!active_ || W <= 0 || H <= 0) return;
    if (down) toApp(x, y, W, H, touchX_, touchY_);
    touchDown_ = down;
}

// AddMinigameExitButton's sprite window at (x - 0x2A, y - 0x2A), 0x54 x 0x54, in the app's first free slot; a tap
// released on it (cWnd::OnClick) calls OnExitButtonPress
void HotWiring::addExitButton() {
    exitWnd_.x = (int)exitX_ - 0x2A;
    exitWnd_.y = (int)exitY_ - 0x2A;
    exitWnd_.setMessageCallback(Gui::MsgClick, [this](const Gui::MessageParams&) { onExitButtonPress(); });
    app_.children[0] = &exitWnd_;
}

// the help goes (HUDImpl::DeleteCurrentHelp); a running app finishes, given up (+0x753); +0x750 finished
void HotWiring::onExitButtonPress() {
    if (hud) hud->deleteCurrentHelp();
    if (!finished_) finish(false, true);
}

void HotWiring::finish(bool success, bool quit) {
    finished_ = true;
    auto done = std::move(done_);
    stop();
    if (done) done(success, quit);
}

StrokePad HotWiring::strokePad() const {
    const MinigameInput& in = TheMinigameInput();
    StrokePad pad;
    pad.active = in.gamepad;
    pad.x = in.stick[0];
    pad.y = in.stick[1];
    if (!pad.active && in.turn != 0 && !touchDown_) {
        // PC extra: a key held turns as the stick does, at half its speed (about two and a half turns a second)
        pad.active = pad.keys = true;
        pad.turn = (float)in.turn * std::asin(0.9f) * 0.5f;
    }
    return pad;
}

std::u16string HotWiring::hint() const {
    std::u16string how;
    const auto turn = [this](bool clockwise, bool screw) {
        const std::string way = clockwise ? "clockwise" : "counterclockwise", key = clockwise ? "D" : "A";
        const std::string what = !screw ? "the wires" : mode_ == 1 ? "the screwdriver" : "each screw";
        return MinigameText(("Turn {stick} " + way + ".").c_str(),
                            ("Turn " + what + " " + way + " with the mouse, or hold " + key + ".").c_str());
    };
    if (mode_ == 1) {
        if (state_ <= 1) how = MinigameText("Press {act} to put the screwdriver in the ignition lock. {leave} gives up.",
                                            "Drag the screwdriver to the ignition lock, or press {act}. {leave} gives up.");
        else how = turn(state_ == 3, true);
        return how.empty() ? help_ : how;
    }
    if (mode_ == 2) {
        if (mediumState_ <= 2) how = turn(false, true);
        else if (mediumState_ <= 6) how = MinigameText("Hold {left} and {right} to put the wires in place.",
                                                       "Drag each wire to its place, or press {act}.");
        else how = turn(true, false);
    } else if (hardState_ == 0) {
        how = MinigameText("Press {act} to plug the cable in. {leave} gives up.", "Drag the cable to its socket, or press {act}. {leave} gives up.");
    } else {
        how = MinigameText("Press {act} when the marked number shows its digit of the code.",
                           "Click the marked number when it shows its digit of the code, or press {act}.");
    }
    if (how.empty()) return help_;
    std::u16string text = help_;
    while (!text.empty() && text.back() == 0) text.pop_back();   // (e_hwire.gxt's string 8 ends with one)
    return text + u" " + how;
}

// states 2..4: the region, the arrow's fade and its turn (+0x804, +0x810)
void HotWiring::winding(int sprite) {
    wind_.update(touchDown_, !touchDown_, touchX_, touchY_, strokePad());
    arrowFade_ = arrowIn_ ? std::min(arrowFade_ + arrowStep_, 1.f) : std::max(arrowFade_ - arrowStep_, 0.f);
    Sprite& a = arrows_[sprite];
    a.rotation = (uint16_t)(int16_t)(int32_t)(turn_.value / -6.2831807f * 65536.f);   // (0xC0C90FD0, 16 fraction bits)
    a.alpha = (arrowMax_ - arrowMin_) * arrowFade_ + arrowMin_;
}

void HotWiring::process(uint32_t frame, float timeOfDay) {
    (void)frame;
    if (!active_ || finished_) return;
    // the intro (state 1) until it is done; the 2-frame input delay after it is not ported (see the header)
    if (pdaState_ == 1) {
        if (transition_.step()) pdaState_ = 2;
        app_.x = transition_.cur[0];   // (cContainerWnd::SetPosition: the app's window moves with it)
        app_.y = transition_.cur[1];
    }
    // the help text, once: the original's DisplayHelp(text, 0, 0, false, true, false, true, null, 2, 3). Its
    // justifications are not used by the port's HUD, and its brief entry is not ported (see the header)
    // PC extra: again when the device in use changes, and at each step with a keyboard or a controller
    if (!help_.empty() && !epilogue_) {
        const std::u16string text = hint();
        if (!helpShown_ || text != hintShown_) {
            if (hud) hud->displayHelp(text, 0, helpShown_, true);
            hintShown_ = text;
        }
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
    if (mode_ == 2) {   // Process_MediumMode
        processMedium();
        return;
    }
    switch (state_) {
    case 0: {
        line_.update(touchDown_, !touchDown_, touchX_, touchY_, strokePad());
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
        // (or the pad's +0xE bit 0, cPlayer::GetPad: the lower button puts it in)
        if (!(std::sqrt(dy * dy + dx * dx) < 3.0f) && !(TheMinigameInput().pressed & MinigameInput::kAct)) break;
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

bool HotWiring::nubOver(float px, float py) const {   // CableNub::IsOver: its rectangle (+0x28) at its position
    const int ix = (int)nubPos_.x, iy = (int)nubPos_.y;
    const int left = (int)(nubRect_[0] + (float)ix), right = left + (int)(nubRect_[2] - nubRect_[0]);
    const int top = (int)(nubRect_[1] + (float)iy), bottom = top + (int)(nubRect_[3] - nubRect_[1]);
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
    addExitButton();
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
// The pad's lower button (cPlayer::GetPad, +0xE bit 0) plugs the cable in and enters the digit as a touch does.
// Not ported: cAudioManager::PlaySfx's fifth argument (minus the digit, for the digit sounds:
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
        if (!(std::fabs(lamda_ - sliderLength_) < 3.f) && !(TheMinigameInput().pressed & MinigameInput::kAct)) break;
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
            if (!pressed && !(TheMinigameInput().pressed & MinigameInput::kAct)) break;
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

// ---- medium mode ----------------------------------------------------------------------------------------------

namespace {
// g_NoZoom (a (96, 676), b (96, 676), scale 1), which sub_80B534 copies to g_ZoomAfterPanelRemoval and
// g_ZoomTwistingWires: a point p is shown at (p - a) x scale + b
constexpr float kZoomA[2] = {96.f, 676.f}, kZoomB[2] = {96.f, 676.f}, kZoomScale = 1.f;
constexpr float kZoomStep = 0.0666666701f;            // qword_47FF28: t 0, step 1/15
constexpr float kSixPi = 18.849556f;                  // 0x4196CBE4: three turns
constexpr int32_t kGravity = 0x2000;                  // UpdateFallingWotsits, while byte_105CB74 is set
constexpr int kScrews[4][2] = {{0x59, 0x215}, {0xC8, 0x216}, {0x57, 0x285}, {0xC7, 0x27E}};   // xmmword_4690C0 ...
// the wires' parts (cMultiSprite::AddElement): the wire, its end, its glow, at these offsets
constexpr int kWireParts[2][3][3] = {{{0x19, 0, 0}, {0xE, 1, -20}, {0x11, -8, -15}},      // +0x3C0
                                     {{0x1A, 0, 0}, {0xF, 0, -20}, {0x1B, -17, -15}}};    // +0x3A8

// CalculateSpriteRotation (and the arrows' turn, Process_MediumMode's own copy): v / 0xC0C90FD0 (-6.28318024) with 16
// fraction bits, the low 16 (0xFFFF)
uint16_t rotationOf(float v) {
    return (uint16_t)(int32_t)(v / -6.28318024f * 65536.f);
}

float clampZero(const StrokeValue& v) {   // ActualVariable::SetValue(0) in the old range, before the new one is set
    if (v.min > 0.f) return v.min;
    return v.max < 0.f ? v.max : 0.f;
}
}

void HotWiring::Pulser::update() {   // cGlowPulser::Update
    angle = (int16_t)(uint16_t)((uint16_t)angle + (uint16_t)delta);
    const float s = std::sin((float)angle * 6.28318024f * 1.52587891e-05f);   // (0x40C90FD0, 0x37800000)
    const float s2 = s * s;
    alpha = std::fma((max - min) * s2, s2, min);
}

void HotWiring::arrowFadeStep() {   // +0x800 (the flag's last value) is not read
    arrowFade_ = arrowIn_ ? std::min(arrowFade_ + arrowStep_, 1.f) : std::max(arrowFade_ - arrowStep_, 0.f);
}

float HotWiring::arrowAlpha() const { return std::fma(arrowMax_ - arrowMin_, arrowFade_, arrowMin_); }

void HotWiring::ratchetSfx(float v) {   // RatchetSfx::TriggerRatchetSfx
    const int n = (int)std::floor(v / ratchet_.step);
    if (n == ratchet_.last) return;
    if (ratchet_.sfx != -1 && playSfx) playSfx(ratchet_.sfx, ratchet_.volume);
    ratchet_.last = n;
}

bool HotWiring::zoomStep() {
    zoomT_ = zoomStep_ + zoomT_ > 1.f ? 1.f : zoomStep_ + zoomT_;
    return zoomT_ == 1.f;
}

void HotWiring::placeWire(int wire, int x, int y) {
    for (int k = 0; k < 3; ++k) {
        wires_[wire][k].x = (float)(x + kWireParts[wire][k][1]);
        wires_[wire][k].y = (float)(y + kWireParts[wire][k][2]);
    }
}

// cLinearSlider::Initialise from (x, y) to (159, y) (0x431F0000), each through g_ZoomAfterPanelRemoval; cSlider::BindNub
// (the nub is CableNub +0x428) and cSlider::Reset
void HotWiring::initWireSlider(float x, float y) {
    const StrokeVec a{(x - kZoomA[0]) * kZoomScale + kZoomB[0], (y - kZoomA[1]) * kZoomScale + kZoomB[1]};
    const StrokeVec b{(159.f - kZoomA[0]) * kZoomScale + kZoomB[0], a.y};
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float inv = 1.f / std::sqrt(std::fma(dx, dx, dy * dy));
    sliderStart_ = a;
    sliderDir_ = {dx * inv, dy * inv};
    sliderLength_ = std::sqrt(std::fma(b.x - a.x, b.x - a.x, (b.y - a.y) * (b.y - a.y)));
    sliderState_ = 0;
    nubSignal(0);
    lamda_ = 0;
    nubPos_ = sliderPoint(0);
}

// cHotWiringApp::BeginUnscrewing: the turn about the screw (10 to 100 out, 0x42C80000), its arrow, the ratchet
void HotWiring::beginUnscrewing(Wotsit& w) {
    wind_.reset();
    wind_.unbindAll();
    wind_.initialise({(float)(w.x >> 12), (float)(w.y >> 12)}, 10.f, 100.f);
    screwTurn_.value = clampZero(screwTurn_);
    screwTurn_.min = -kSixPi;   // (0xC196CBE4: -6 pi)
    screwTurn_.max = 0.f;
    wind_.bind(&screwVar_);
    arrowFade_ = 1.f;
    arrowIn_ = true;
    turn_.value = clampZero(turn_);
    turn_.min = -FLT_MAX;   // (0xFF7FFFFF)
    turn_.max = 0.f;
    prompt_.mode = 2;
    wind_.bind(&prompt_);
    screwArrow_.x = (float)(w.x >> 12);
    screwArrow_.y = (float)(w.y >> 12);
    screwArrow_.alpha = arrowAlpha();
    screwArrow_.shown = true;
    ratchet_ = {0x153, 0x50, 4.f, 0};   // RatchetSfx::SetRatchetSfx(0x153, 0x50, 2, 4): the last step back to 0
}

// cHotWiringApp::UpdateFallingWotsits: a let-go wotsit's delay runs out (its sound), then it falls (gravity 0x2000, half
// a pixel a frame) until it is below the screen (0x300) by its height
bool HotWiring::updateFallingWotsits() {
    bool done = true;
    for (Wotsit& w : wotsits_) {
        if (w.state == 2) {
            w.x = (int32_t)((uint32_t)w.x + (uint32_t)w.vx);
            w.y = (int32_t)((uint32_t)w.y + (uint32_t)w.vy);
            w.vy = (int32_t)((uint32_t)w.vy + (uint32_t)kGravity);
            w.sprite.x = (float)(w.x >> 12);
            w.sprite.y = (float)(w.y >> 12);
            const int idx = w.sprite.index;
            const int h = idx >= 0 && idx < (int)sprites_.sprites().size() ? sprites_.sprites()[idx].h : 0;   // cSprite +0x24
            if ((w.y >> 12) > h + 0x300) w.state = 3;
            else done = false;
        } else if (w.state == 1) {
            if (--w.delay < 0) {
                if (w.sfx != -1 && playSfx) playSfx(w.sfx, w.volume);
                w.state = 2;
            }
            done = false;
        }
    }
    return done;
}

// cHotWiringApp::Init_MediumMode. The minigame camera (cMinigameCam, scale -10, cCamera::SwitchToCam) is
// Game::updateHotwire's; the PDA's zoom (+0x17A8 set, +0x17AC from g_NoZoom) is the rectangle processMedium describes;
// the sprite windows are the members, each by its sprite (the set's +0x10 entries), 1024 x 768, in layers 4 to 6.
// Not ported: the depth mask of layers 2 to 6 (+0x179C, +0x179D 0x7C: the app's RenderBGMaskForLayer and
// RenderSpriteMask clip them to the panel's outline; the port's 2D pass has no depth test), cPdaApp +0x188 (0x300 less
// the frame's height) and the glow windows' screen restriction 3 (the port's sprite windows have none).
bool HotWiring::startMedium(const std::vector<uint8_t>& backgrounds) {
    mediumBg_ = tableEntry(backgrounds, 0x52);
    mediumFrame_ = tableEntry(backgrounds, 0x53);
    under_[0] = {0x12, 0x4E, 0x1F9, true, 1, 0, 6};
    for (int i = 0; i < 2; ++i) {
        for (int k = 0; k < 3; ++k) wires_[i][k] = {kWireParts[i][k][0], 0, 0, k != 2, 1, 0, 6};
        placeWire(i, i == 0 ? 0x72 : 0x5F, 0x235);
    }
    wireGlow_[1] = {0x1B, 0x8E, 0x22B, false, 1, 0, 6};
    wireGlow_[0] = {0x11, 0x97, 0x22B, false, 1, 0, 6};
    under_[1] = {9, 0x51, 0x208, true, 1, 0, 6};
    for (int k = 0; k < 4; ++k) twisted_[k] = {0xA + k, 0x9F, 0x221, false, 1, 0, 6};
    // the panel (xmmword_467B00, xmmword_467EB0) and the screws (xmmword_4690C0, 4674A0, 468E70, 466A20; their sound
    // qword_47B780, xmmword_469D80, xmmword_467EB0: 0x282 at 127)
    Wotsit& panel = wotsits_[4];
    panel = Wotsit{};
    panel.sprite = {0x13, 0x3B, 0x1F9, true, 1, 0, 5};
    panel.x = 0x3B << 12;
    panel.y = 0x1F9 << 12;
    panel.sfx = 0x282;
    panel.volume = 0x7F;
    screwArrow_ = {7, 0x59, 0x215, false, 1, 0, 5, 4};   // (its cSprite +0x50: xmmword_467440)
    twistArrow_ = {6, 0xA7, 0x235, false, 1, 0, 4, 4};
    for (int i = 0; i < 4; ++i) {
        Wotsit& w = wotsits_[i];
        w = Wotsit{};
        w.sprite = {0x14, (float)kScrews[i][0], (float)kScrews[i][1], true, 1, 0, 5};
        w.x = kScrews[i][0] << 12;
        w.y = kScrews[i][1] << 12;
        w.sfx = 0x282;
        w.volume = 0x7F;
    }
    // the starter's sparks: three frames at (0xAB, 0x235), a step of 1 in 3
    for (int k = 0; k < 3; ++k) sparks_[k] = {0x15 + k, 0xAB, 0x235, false, 1, 0, 5};
    sparkAcc_ = 0;
    sparkStep_ = 1;
    sparkPeriod_ = 3;
    sparkIdx_ = 0;
    sparkLoops_ = 0;
    sparkOn_ = false;
    // the constructor's: the nub (cHotWiringApp::cHotWiringApp: 0.5 to 1 by 0.1), the pulser, the arrows' glow, the
    // variables' ranges
    nubGlow_ = Glow{};
    pulser_ = Pulser{};
    arrowMin_ = 0.5f; arrowMax_ = 1.f; arrowStep_ = 0.1f; arrowFade_ = 1.f; arrowIn_ = true;   // (qword_47AF58)
    screwTurn_ = {0.f, -FLT_MAX, FLT_MAX};
    turn_ = {0.f, -FLT_MAX, FLT_MAX};
    twists_ = 0;
    // the zoom towards the first screw (scale 2): only its t is kept (see processMedium)
    zoomT_ = 0.f;
    zoomStep_ = kZoomStep;
    mediumState_ = 0;
    screw_ = 0;
    // the timer bar, when shown (MiniGameTimerBar_LeftToRight, +0x20 0x1C20000: 0 of 450 frames): at (0, 720), the bar
    // 14, 13 in (qword_47BBD8); layer 2
    timerLayer_ = 2;
    timerUp_ = false;
    timerFrames_ = 0; timerLimit_ = 0x1C2;
    timerX_ = 0; timerY_ = 0x2D0; timerOffX_ = 0xE; timerOffY_ = 0xD;
    // AddMinigameExitButton(g_MediumBGFrameDimensions 0x16D + 0x26, 0x2D6)
    exitX_ = 0x16D + 0x26;
    exitY_ = 0x2D6;
    exit_ = {93, exitX_, exitY_, true, 0, 0, 0};
    addExitButton();
    exitAlpha_ = 0;
    epilogue_ = false;
    state_ = 0;
    finished_ = false;
    touchDown_ = false;
    pdaState_ = 1;
    transition_.set(-0x200, 0, 0, 0);   // SetTransitionOffset(0xFE00, 0)
    return true;
}

// states 5 and 6 (cSlider::UpdateSlider at +0x3E0): a wire dragged along its slider (the nub's glow, the wire at the nub through
// g_ZoomAfterPanelRemoval, its target's glow pulsing while it is held); at the end the next wire, or the starter.
// Both shoulders of the pad held (cPlayer::GetPad, +0xC 0x300) put it in place too.
void HotWiring::wireDrag(int wire) {
    updateSlider();
    nubGlow_.update();
    const float inv = 1.f / kZoomScale;
    placeWire(wire, (int)(inv * (nubPos_.x - kZoomB[0]) + kZoomA[0]), (int)(inv * (nubPos_.y - kZoomB[1]) + kZoomA[1]));
    wires_[wire][2].alpha = nubGlow_.alpha();
    pulser_.update();
    wireGlow_[wire].shown = nubGrabbed_;
    wireGlow_[wire].alpha = pulser_.alpha;
    const MinigameInput& in = TheMinigameInput();
    const bool both = (in.held & (MinigameInput::kLeft | MinigameInput::kRight)) == (MinigameInput::kLeft | MinigameInput::kRight);
    if (!both && !in.keyAct /* PC extra */ && !(std::fabs(lamda_ - sliderLength_) < 3.f)) return;
    placeWire(wire, 0x9F, 0x235);
    wires_[wire][2].shown = false;
    wireGlow_[wire].shown = false;
    if (wire == 0) {   // the second wire, from (95, 565) (qword_47E540)
        initWireSlider(95.f, 565.f);
        wires_[1][2].shown = true;
        wires_[1][2].alpha = nubGlow_.alpha();
        mediumState_ = 6;
        return;
    }
    // in place: the sparks run, the spark sound and the starter, the engine on; then the wires' twist
    sparkIdx_ = 0;
    sparkLoops_ = 0;
    sparkAcc_ = 0;
    sparks_[0].shown = true;
    sparkOn_ = true;
    // Not ported: cAudioManager::PlaySfx's third argument (2, then 0), the starter's handle (+0x740) and the audio
    // manager's +0x2D00 (0x46). The vehicle (cPed::Vehicle) turns its engine on through engineStarted.
    if (playSfx) playSfx(0x30E, 0x7F);
    if (playSfx) playSfx(0x191, 0x7F);
    if (engineStarted) engineStarted();
    zoomT_ = 0.f;   // towards g_ZoomTwistingWires
    zoomStep_ = kZoomStep;
    mediumState_ = 7;
}

void HotWiring::sparkStep() {
    sparkAcc_ += sparkStep_;
    while (sparkAcc_ >= sparkPeriod_) {
        sparkAcc_ -= sparkPeriod_;
        sparks_[sparkIdx_].shown = false;
        if (++sparkIdx_ == kSparkCount) {
            sparkIdx_ = 0;
            ++sparkLoops_;
        }
        if (sparkOn_) sparks_[sparkIdx_].shown = true;
    }
}

// loc_809914: the sparks (six rounds), the twist about (0xA7, 0x235) one way only (cStrokeRegion::Update): each new full turn shows the next
// twisted frame; after the fourth the epilogue
void HotWiring::twisting() {
    sparkStep();
    if (sparkLoops_ == 6) {
        for (Sprite& s : sparks_) s.shown = false;
        sparkOn_ = false;
    }
    wind_.update(touchDown_, !touchDown_, touchX_, touchY_, strokePad());
    arrowFadeStep();
    twistArrow_.rotation = rotationOf(turn_.value);
    twistArrow_.alpha = arrowAlpha();
    const double q = std::floor((double)turn_.value / 6.283185307179586);   // (qword_47A6D0)
    const uint32_t turns = !(q > 0.0) ? 0u : q >= 4294967295.0 ? 0xFFFFFFFFu : (uint32_t)q;   // FCVTMU: 0 below 0
    ratchetSfx(turn_.value);
    if (turns <= twists_) return;
    twists_ = turns;
    wires_[1][1].shown = false;
    wires_[0][1].shown = false;
    const uint32_t k = turns - 1;
    for (uint32_t j = 0; j < 4; ++j) twisted_[j].shown = k == j;
    if (k != 3) return;
    twistArrow_.shown = false;
    epilogue_ = true;   // (+0x738)
    mediumState_ = 10;
}

// cHotWiringApp::Process_MediumMode. Each frame the app's ZOOM (a, b, scale) moves from its start towards its target by
// t (1/15 a frame) and the rectangle ((0, 0, 1024, 768) - (b - a x scale)) / scale goes to the PDA's +0x17AC; the
// PDA's Render zooms only the layers set in its +0x179F (its SetZoomFlags), which this app leaves clear (its DeInit
// sets 0), so the original draws nothing zoomed: the port keeps the zoom's t, which times the states, and not the
// rectangle. byte_105CB74 (the wotsits' gravity) is set each frame, as sub_80B534 sets it; nothing clears it.
void HotWiring::processMedium() {
    switch (mediumState_) {
    case 0:   // towards the first screw (the wotsits are not updated)
        if (zoomStep()) {
            beginUnscrewing(wotsits_[screw_]);
            mediumState_ = 2;
        }
        return;
    case 1:   // towards the next screw
        if (zoomStep()) {
            beginUnscrewing(wotsits_[screw_]);
            mediumState_ = 2;
        }
        updateFallingWotsits();
        return;
    case 2: {   // a screw: three turns anticlockwise
        wind_.update(touchDown_, !touchDown_, touchX_, touchY_, strokePad());
        arrowFadeStep();
        screwArrow_.rotation = rotationOf(turn_.value);
        screwArrow_.alpha = arrowAlpha();
        Wotsit& w = wotsits_[screw_];
        w.sprite.rotation = rotationOf(screwTurn_.value);   // CalculateSpriteRotation
        if (!(std::fabs(screwTurn_.value + kSixPi) < 1e-4f)) {   // (0x4196CBE4, 0x38D1B717)
            ratchetSfx(screwTurn_.value);
            updateFallingWotsits();
            return;
        }
        // out: it falls away (SetWotsitFalling with no delay)
        screwArrow_.shown = false;
        w.state = 1;
        w.vy = 0;
        w.delay = 0;
        w.vx = 0;
        if (++screw_ != 4) {   // GetScrewZoom: towards the next screw, scale 2
            zoomT_ = 0.f;
            zoomStep_ = kZoomStep;
            mediumState_ = 1;
        } else {   // the panel falls after 7 frames (qword_47AB48); the zoom towards g_ZoomAfterPanelRemoval
            Wotsit& p = wotsits_[4];
            p.state = 1;
            p.vx = 0;
            p.vy = 0;
            p.delay = 7;
            zoomT_ = 0.f;
            zoomStep_ = kZoomStep;
            mediumState_ = 3;
        }
        updateFallingWotsits();
        return;
    }
    case 3:
        if (zoomStep()) mediumState_ = 4;
        updateFallingWotsits();
        return;
    case 4:   // all fallen: the first wire, from (114, 565) (qword_4787D8)
        if (!updateFallingWotsits()) return;
        initWireSlider(114.f, 565.f);
        wires_[0][2].shown = true;
        wires_[0][2].alpha = nubGlow_.alpha();
        mediumState_ = 5;
        return;
    case 5:
        wireDrag(0);
        return;
    case 6:
        wireDrag(1);
        return;
    case 7:   // the sparks step (twice this state: here and in loc_809914) and the zoom towards g_ZoomTwistingWires
        sparkStep();
        if (zoomStep()) {   // the twist about the arrow's place, one way (mode 0), from 0
            twists_ = 0;
            wind_.reset();
            wind_.unbindAll();
            const auto at = drawnPosition(twistArrow_.x, twistArrow_.y);   // its cSprite +0x28, +0x2A
            wind_.initialise({(float)(int16_t)at.first, (float)(int16_t)at.second}, 10.f, 100.f);
            arrowFade_ = 1.f;
            arrowIn_ = true;
            turn_.value = clampZero(turn_);
            turn_.min = 0.f;
            turn_.max = FLT_MAX;   // (0x7F7F..., the min 0: 0xFFFF00000000 in one store)
            prompt_.mode = 0;
            wind_.bind(&prompt_);
            twistArrow_.alpha = arrowAlpha();
            twistArrow_.shown = true;
            ratchet_ = {0x345, 0x7F, 4.f, 0};   // RatchetSfx::SetRatchetSfx(0x345, 0x7F, 2, 4)
            mediumState_ = 8;
        }
        twisting();
        return;
    case 8:
        twisting();
        return;
    case 10:   // +0x750 = 0x101: done and started (the next Process)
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
    float left, right;
    appSpan(ortho_, W, H, left, right);
    const float kx = W / (right - left), ky = H / 768.f;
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
    float left, right;
    appSpan(ortho_, W, H, left, right);
    const float kx = W / (right - left), ky = H / 768.f;
    const float w = d.w + 1.f, h = d.h + 1.f;
    const float a = s.rotation * 6.2831853f / 65536.f, c = std::cos(a), sn = std::sin(a);
    const float vx[4] = {-(float)d.offX, w - d.offX, w - d.offX, -(float)d.offX};
    const float vy[4] = {-(float)d.offY, -(float)d.offY, h - d.offY, h - d.offY};
    const float i0 = (float)s.inset, u0 = d.x + i0, u1 = d.x + w - i0, v0 = d.y + i0, v1 = d.y + h - i0;
    const float u[4] = {u0, u1, u1, u0};
    const float v[4] = {v0, v0, v1, v1};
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
    float left, right;
    appSpan(ortho_, W, H, left, right);
    const float kx = W / (right - left), ky = H / 768.f;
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
    if (mode_ == 2) {   // medium mode's windows (as they were added): the dashboard (0x52, layer 5), its frame (0x53, 1)
        std::vector<const Sprite*> all{&under_[0], &wireGlow_[1]};
        for (const Sprite& s : wires_[1]) all.push_back(&s);
        all.push_back(&wireGlow_[0]);
        for (const Sprite& s : wires_[0]) all.push_back(&s);
        all.push_back(&under_[1]);
        for (const Sprite& s : twisted_) all.push_back(&s);
        all.push_back(&wotsits_[4].sprite);
        all.push_back(&screwArrow_);
        all.push_back(&twistArrow_);
        for (int i = 0; i < 4; ++i) all.push_back(&wotsits_[i].sprite);
        for (const Sprite& s : sparks_) all.push_back(&s);
        for (int layer = 6; layer >= 0; --layer) {
            if (layer == 5) drawBackground(mediumBg_, 0x16D - 0x1A4, 0x150, W, H);   // (g_MediumBGFrame_TopRight, g_MediumBGDimensions)
            if (layer == 1) drawBackground(mediumFrame_, 0, 0x300 - 0x183, W, H);   // (g_MediumBGFrameDimensions)
            if (layer == timerLayer_) drawTimer(transition_.cur[0], transition_.cur[1], W, H);
            for (const Sprite* s : all)
                if (s->priority == layer) drawSprite(sprites_, sheet_, sheetW_, sheetH_, *s, W, H);
            if (layer == 0) drawSprite(always_, alwaysSheet_, alwaysW_, alwaysH_, exit_, W, H);
        }
        Hud_End();
        return;
    }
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
