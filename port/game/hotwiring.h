// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Gui::cHotWiringApp, easy mode (hotwire class 1): the PDA app that starts a parked car the player has got into.
// cPlayer::ApplyDefaultOrders gives the player a cPlayerInVehicleHotwire task when the car needs hotwiring
// (cVehicle::NeedsHotwiring: a hotwire class, from the vehicle info +0x8E bits 3-4 or Vehicle::SetHotWireMode, and
// parked by a car generator, +0x944 bit 11).
//
// The app (ortho mode 2: a 1024 x 768 space aligned to the right, the extra width on the left) puts the dashboard
// (gGameDir[26] 0x4E at (609, 398), its frame line 0x4F at (606, 390)) in the bottom right. Easy mode
// (Process_EasyMode):
//   0  drag the screwdriver (SS_HotWire_Easy sprite 5) along the line from (624, 720) to the ignition at (752, 647)
//      (a cFatLineStrokeRegion 120 wide, 120 behind and 40 past, with a momentum variable, K 0.8); its glow (sprite 8)
//      fades in while it is still. Within 3 of the ignition: it goes in (sfx 0x2EB), the inserted screwdriver
//      (sprites 6 / 7) and the lock (sprite 10) show.
//   1  30 frames of the zoom towards g_EasyMode_ZoomedIn (the app keeps the rectangle; easy mode does not draw
//      zoomed, its layers are not in cPda's zoom mask)
//   2  turn it a full turn anticlockwise (a cWindingStrokeRegion about (840, 590), radius 0..100, a one-way
//      variable): the arrow (sprite 3) turns with it; a ratchet click (sfx 0x22D) every quarter turn
//   3  turn it back (sprite 2)
//   4  and round again; then the starter (sfx 0x191), the rev counter lights up at night, done.
// The exit button (SS_AlwaysLoaded 93, at (704, 488)) gives up. A timer bar (MiniGameTimerBar) runs once the player
// has hotwired a car of the class before; when it runs out the alarm goes and the attempt fails.
//
// The camera is cMinigameCam (minigamecam.h, started by Game::updateHotwire).
// The app's intro (state 1) slides the transition offset (+0x17A) from (0x21E, 0) to (0, 0); the timer bar draws at
// that offset. The help text (e_hwire.gxt string 4) goes to the HUD's queue on the first frame.
// The whole app slides with the offset: the dashboard, the sprite windows and the timer bar.
// Hard mode (class 3, Process_HardMode): drag the cable (SS_HotWire_Hard sprite 0x1D) along its slot from (860, 690)
// to (895, 640) (cLinearSlider, a 60-wide nub); a scanner then spins and reveals the four code digits
// (Rand16NonCritical(10) each) one by one; the four panel digits below spin by themselves, the current one holding
// for 10 frames when it shows its code digit; a press on that digit's button while it shows the code locks it (a
// wrong one puts the panel back unless it is the first); after the fourth the starter turns. Its timer bar runs
// bottom to top for 450 frames.
// Medium mode (class 2, Process_MediumMode; ortho mode 1: the 1024 x 768 space aligned to the left, the app sliding in
// from x -512): unscrew the panel's four screws (SS_HotWire_Med sprite 0x14), each three full turns anticlockwise
// about it (a cWindingStrokeRegion, radius 10..100); each falls away, then the panel (sprite 0x13); drag the two wires
// into place (cLinearSlider from (114, 565), then from (95, 565), to x 159); the starter turns and the engine runs; turn
// the wires together four times clockwise about (167, 565); done. Each step waits 15 frames of the app's zoom (its t),
// which the original computes for cPda but never draws (see processMedium).
// Not ported yet: the outro (cPdaApp::ProcessMinigameOutro after
// cHotWiringApp::Shutdown: the slide back, which needs the app to outlive its finish); the intro's 2-frame input delay
// (Gui::cPda::DelayInput); and HUDText::AddHelpToBrief (the help text's mission brief entry: the port's HUD has no brief).
#pragma once
#include "stroke.h"
#include "gfx/spriteset.h"
#include "hudtext.h"
#include "guiwnd.h"
#include <cstdint>
#include <functional>
#include <string>
#include <utility>

class HotWiring {
public:
    HotWiring() = default;
    HotWiring(const HotWiring&) = delete;   // (its windows point at it)
    HotWiring& operator=(const HotWiring&) = delete;
    // cHotWiringApp::Init for a hotwire class (1 to 3: false for the others). done(success, quit).
    bool start(const std::string& dataDir, int hotwireClass, bool showTimer, std::function<void(bool success, bool quit)> done);
    void stop();
    bool active() const { return active_; }
    void process(uint32_t frame, float timeOfDay);   // cHotWiringApp::Process, once per 30 Hz frame
    void render(int W, int H) const;
    // the mouse or a finger as cTouchScreen's touch: held, released, at window pixels
    void touch(bool down, int x, int y, int W, int H);
    // the app's window (cPdaApp: a container at the transition's offset, 1024 x 768, 0x40 children) with the exit
    // button's, once the intro is done (the PDA's input waits for the app's state 2, +0x138), until it finishes
    Gui::ContainerWnd* window() { return active_ && !finished_ && pdaState_ == 2 ? &app_ : nullptr; }
    void quit() { if (active_ && !finished_) onExitButtonPress(); }   // (cPdaApp::Process: the key 0 clicks the exit button)
    int state() const { return state_; }
    int orthoMode() const { return ortho_; }   // cPdaApp +0x128
    std::function<void(int sample, int volume)> playSfx;
    // the timer ran out (cHotWiringApp::Process: TryToTriggerAlarm, the engine off); it then finishes as hotwired
    std::function<void()> timedOut;
    // medium mode's second wire in place: the player's vehicle's vtable +0x428(true), the engine on (Process_MediumMode)
    std::function<void()> engineStarted;
    // the HUD the help text goes to (the game's hudText: HUDImpl::DisplayHelp / DeleteCurrentHelp)
    HudText::Hud* hud = nullptr;

    // cPdaApp's transition offset (+0x174 active, +0x176 start, +0x17A current, +0x17E target, +0x184 the t of the
    // intro's ease, 0 to 4096 by 0xCC a frame)
    struct Transition {
        bool active = false;
        int16_t start[2] = {0, 0}, cur[2] = {0, 0}, target[2] = {0, 0};
        int32_t t = 0;
        void set(int16_t ax, int16_t ay, int16_t bx, int16_t by);   // cPdaApp::SetTransitionOffset(Vec2d16, Vec2d16)
        bool step();   // the intro's one frame; true when it is done (the app's state goes to 2)
    };
    const Transition& transition() const { return transition_; }
    Transition& intro() { return transition_; }   // (the intro's steps; the tests drive it frame by frame)
    // where a window drawn at (x, y) in the app's space is drawn: the container's offset is added to every window (the
    // original's cWnd::PositionScreenSpace sums the chain, and cContainerWnd::SetPosition moves the chain)
    std::pair<float, float> drawnPosition(float x, float y) const {
        return {x + transition_.cur[0], y + transition_.cur[1]};
    }

private:
    struct Tex { unsigned gl = 0; int w = 1, h = 1; };   // a sheet's texture and its size (cTexture::Width, +0x20)
    // inset: cSprite +0x50 .. +0x5C, the texture corners moved in (u, v + inset; u, v + size - inset)
    struct Sprite { int index = -1; float x = 0, y = 0; bool shown = true; float alpha = 1; uint16_t rotation = 0; int priority = 0; int inset = 0; };
    void toApp(int x, int y, int W, int H, float& ax, float& ay) const;
    void drawSprite(const SpriteSet& set, unsigned tex, int tw, int th, const Sprite& s, int W, int H) const;
    void drawBackground(int texture, float x, float y, int W, int H) const;
    void startEasy(const std::vector<uint8_t>& backgrounds);   // Init_EasyMode
    void winding(int sprite);                 // states 2..4: the turn and its arrow
    void ratchet();
    void finish(bool success, bool quit);
    // AddMinigameExitButton's window: 84 x 84 about (exitX_, exitY_), its click (message 0) OnExitButtonPress
    void addExitButton();
    void onExitButtonPress();   // cHotWiringApp::OnExitButtonPress
    StrokePad strokePad() const;       // the controller for the turns, or the keyboard in its place
    std::u16string hint() const;       // PC extra: the help text for the device in use
    // MiniGameTimerBar::Render(ox, oy) (RenderPostBGPreSprites, layer 5 with the transition's offset)
    void drawTimer(int ox, int oy, int W, int H) const;

    friend struct HotWiringTestAccess;
    // ---- hard mode (Init_HardMode / Process_HardMode) ----
    struct Glow {   // cPromptAlpha: t up by step while flag is set, down while it is clear
        float min = 0.5f, max = 1.f, step = 0.1f;
        bool flag = true, prev = true;
        float t = 1.f;
        void update();
        float alpha() const { return (max - min) * t + min; }
    };
    struct DigitButton {   // the app's DigitButton (0x68 bytes from +0x570)
        int x = 0, y = 0, w = 0, h = 0;   // cRectButtonRegion +8 .. +0x14
        Glow glow;                        // +0x18 .. +0x2C (the step 0.25)
        int state = 0;                    // cButtonRegion_OnDown +8 (+0x50)
        Sprite digit, ring;               // its cMultiSprite's elements (+0x30): the digit, the ring at (-20, -20)
        bool isOver(float px, float py) const;   // cRectButtonRegion::IsOver
        bool update(bool down, float px, float py);   // cButtonRegion_OnDown::UpdateButtonRegion: true on a press
        void setHighlight(bool on) { glow.flag = !on; }   // DigitButton::SetHighlight
    };
    bool startHard(const std::vector<uint8_t>& backgrounds);
    void processHard();
    void animatePanelDigits(bool hold);       // AnimatePanelDigits
    void resetPanelDigitAnimation(int i);     // ResetPanelDigitAnimation
    void resetEnteringDigits(bool reset);     // ResetEnteringDigits
    void setDigit(int i, int glyph);          // the digit's sprite data, SS_HotWire_Hard 0x13 + glyph
    // cLinearSlider (+0x520) with cSlider (+0x540) and the CableNub (+0x4E0)
    StrokeVec sliderPoint(float lamda) const;            // cLinearSlider::ComputePoint
    float sliderClosest(float px, float py) const;       // cLinearSlider::ReturnClosestPointParameter
    void updateSlider();                                 // cSlider::UpdateSlider
    void nubSignal(int signal);                          // CableNub::ReceiveSignal
    bool nubOver(float px, float py) const;              // CableNub::IsOver
    int mode_ = 1;                             // +0x748: the hotwire class
    float exitX_ = 0, exitY_ = 0;              // AddMinigameExitButton's place
    Gui::ContainerWnd app_{nullptr, 0, 0, 0x400, 0x300, 0x40};   // the app's window (cContainerWnd)
    Gui::Wnd exitWnd_{&app_, 0, 0, 0x54, 0x54};                  // the exit button's cSpriteWindow (cPdaApp +0x124)
    int timerLayer_ = 5;                       // +0x72C: the layer the timer bar is drawn in
    bool timerUp_ = false;                     // MiniGameTimerBar_BottomToTop instead of _LeftToRight
    int hardState_ = 0;                        // +0x4B8
    DigitButton buttons_[4];
    uint8_t code_[4] = {0, 0, 0, 0};           // +0x715: the code
    uint8_t entered_[4] = {0, 0, 0, 0};        // +0x719: what each panel digit shows
    uint8_t delay_[4] = {0, 0, 0, 0};          // +0x71D: frames to its next step
    uint8_t hold_[4] = {0, 0, 0, 0};           // +0x721: frames it holds on its code digit
    bool locked_[4] = {false, false, false, false};   // +0x726
    int current_ = 0;                          // +0x725: the digit being entered
    Sprite lights_[5];                         // +0x710 .. +0x714 (sprites 4 to 8)
    Sprite scanner_[4];                        // +0x4BF .. +0x4C2 (sprites 9 + the scanned digit)
    int scanPos_ = 0, scanDigit_ = 0;          // +0x4BC, +0x4BD
    Sprite cable_[2], plug_;                   // cMultiSprite +0x4C8 (0x1D, 3 at (-8, -13)), +0x568 (0x1E)
    StrokeVec sliderDir_, sliderStart_;        // cLinearSlider +8, +0x10
    float sliderLength_ = 0;                   // +0x18
    int sliderState_ = 0;                      // cSlider +8
    float lamda_ = 0;                          // cSlider +0xC
    StrokeVec grab_;                           // cSlider +0x20
    Glow nubGlow_;                             // CableNub +8 .. +0x1C
    StrokeVec nubPos_;                         // CableNub +0x20
    bool nubGrabbed_ = false;                  // CableNub +0x38
    int hardPanel_ = 0, hardLine_ = 0;         // the backgrounds 0x50 and 0x51
    // CableNub +0x28 (left, top, right, bottom about its position): both nubs' (+0x450, +0x508) from the constructor
    float nubRect_[4] = {-5.f, -5.f, 50.f, 100.f};

    // ---- medium mode (Init_MediumMode / Process_MediumMode) ----
    struct Wotsit {   // FALLING_WOTSIT (0x28 bytes from +0x2A4: the four screws, then the panel at +0x344)
        int state = 0;                          // +0: 0 in place, 1 let go (its delay runs), 2 falling, 3 gone
        Sprite sprite;                          // +4: its window
        int32_t x = 0, y = 0, vx = 0, vy = 0;   // +8 .. +0x14, 20.12
        int32_t delay = 0;                      // +0x18
        int sfx = -1, volume = 0;               // +0x1C, +0x20 (+0x24 is PlaySfx's third argument)
    };
    struct Pulser {   // cGlowPulser (+0x468): the constructor's g_PulseDelta, g_MinAlpha, g_MaxAlpha
        int16_t angle = 0, delta = 0x7D0;
        float min = 0.5f, max = 1.f, alpha = 1.f;
        void update();   // cGlowPulser::Update
    };
    // cWinderPrompt (+0x7E0): cStrokeVariable_OneWay's change; cStrokePrompt::AddChange (the value's GetValue + change
    // to SetValue, then the prompt signalled when the change was dropped) and cStrokePrompt::ConsiderTouchState (signalled)
    // set cStrokePrompt_Alpha::SignalPrompt's flag (+0x7FC): the arrow fades in while the turn goes the wrong way or the
    // touch changes, out while it goes the right way
    class WinderPrompt : public StrokeOneWay {
    public:
        WinderPrompt(StrokeValue* v, bool* signal) : StrokeOneWay(v), signal_(signal) {}
        void considerTouchState(int) override { *signal_ = true; }
        void addChange(float d) override { StrokeVariable::addChange(d); *signal_ = !rightWay; }
    private:
        bool* signal_;
    };
    bool startMedium(const std::vector<uint8_t>& backgrounds);
    void processMedium();
    void beginUnscrewing(Wotsit& w);         // BeginUnscrewing
    bool updateFallingWotsits();             // UpdateFallingWotsits: true when none is let go or falling
    bool zoomStep();                         // the zoom's t towards 1 (true at 1)
    void wireDrag(int wire);                 // states 5 and 6
    void initWireSlider(float x, float y);   // cLinearSlider::Initialise to (159, y), BindNub, cSlider::Reset
    void placeWire(int wire, int x, int y);  // cMultiSprite::SetPosition
    void sparkStep();                        // the starter's sparks (+0x488 .. +0x4AC)
    void twisting();                         // states 7 (after its zoom) and 8
    void ratchetSfx(float v);                // RatchetSfx::TriggerRatchetSfx (+0x820)
    void arrowFadeStep();                    // cStrokePrompt_Alpha's step (+0x7F8 .. +0x804)
    float arrowAlpha() const;
    int ortho_ = 2;                            // cPdaApp +0x128: 2 (easy, hard) aligned right, 1 (medium) left
    int mediumState_ = 0;                      // +0x4B0
    int screw_ = 0;                            // +0x4B4: the screw being undone
    Wotsit wotsits_[5];
    Sprite under_[2];                          // +0x29E (sprite 0x12), +0x29F (sprite 9)
    Sprite wires_[2][3];                       // cMultiSprite +0x3C0 (the first wire), +0x3A8 (the second)
    Sprite wireGlow_[2];                       // +0x3D9, +0x3D8: where each wire goes, shown while it is held
    Sprite twisted_[4];                        // +0x478 .. +0x47B (sprites 10 to 13): a frame per turn of the wires
    Sprite screwArrow_, twistArrow_;           // +0x2A0 (sprite 7), +0x480 (sprite 6)
    Sprite sparks_[3];                         // the +0x4A0 array (sprites 0x15 to 0x17)
    uint32_t sparkAcc_ = 0, sparkStep_ = 1, sparkPeriod_ = 1, sparkIdx_ = 0, sparkLoops_ = 0;   // +0x488 .. +0x494, +0x4A8
    static constexpr uint32_t kSparkCount = 3;  // +0x498
    bool sparkOn_ = true;                      // +0x4AC
    uint32_t twists_ = 0;                      // +0x47C: the wires' full turns so far
    Pulser pulser_;
    StrokeValue screwTurn_;                    // the ActualVariable at +0x7C8 (its value +0x7D0)
    StrokeVariable screwVar_{&screwTurn_};
    WinderPrompt prompt_{&turn_, &arrowIn_};   // +0x7E0 (its value is turn_, +0x810)
    struct { int sfx = 0, volume = 0; float step = 1; int last = 0; } ratchet_;   // RatchetSfx +0x820 .. +0x830
    int mediumBg_ = 0, mediumFrame_ = 0;       // the backgrounds 0x52 and 0x53

    bool active_ = false;
    std::function<void(bool, bool)> done_;
    int state_ = 0;                            // +0x190
    int pdaState_ = 0;                         // cPdaApp +0x138: 1 the intro, 2 running
    Transition transition_;                    // +0x174 .. +0x184
    bool helpShown_ = false;                   // +0x758
    std::u16string hintShown_;                 // PC extra: the text the help box was given last
    std::u16string help_;                      // the e_hwire.gxt string the help shows (+0x754 0x533 - 0x52F)
    Tex timerFrame_, timerBar_;                // the frame (meta 1) and the bar (meta 0) textures
    bool touchDown_ = false;
    float touchX_ = 0, touchY_ = 0;
    // assets
    SpriteSet sprites_, always_;
    unsigned sheet_ = 0, alwaysSheet_ = 0;
    int sheetW_ = 1, sheetH_ = 1, alwaysW_ = 1, alwaysH_ = 1;
    int dashboard_ = 0, frameLine_ = 0;
    // sprites
    Sprite screwdriver_, glow_;                // +0x198, +0x1A0
    Sprite inserted_[2];                       // +0x298, +0x299
    Sprite arrows_[2];                         // +0x29A (sprite 3), +0x29B (sprite 2)
    Sprite lock_, revCounter_;                 // +0x29C, +0x29D
    Sprite exit_;                              // cPdaApp +0x124
    float exitAlpha_ = 0;
    // the screwdriver's drag
    StrokeFatLine line_;                       // +0x1A8
    StrokeValue linePos_;                      // +0x270
    StrokeMomentum momentum_{&linePos_};       // +0x250
    float glowMin_ = 0, glowMax_ = 1, glowStep_ = 1.f / 3.f, glowFade_ = 1;   // +0x280 .. +0x294
    // the turn
    StrokeWinding wind_;                       // +0x768
    StrokeValue turn_;                         // +0x810
    StrokeOneWay oneWay_{&turn_};              // +0x7E0
    float arrowMin_ = 0, arrowMax_ = 1, arrowStep_ = 0, arrowFade_ = 1;   // +0x7F0 .. +0x804
    bool arrowIn_ = true;                      // +0x7FC
    int ratchetStep_ = 0;                      // RatchetSfx +0x830
    // the zoom (ZOOM a, b, scale), kept as the original keeps it
    float zoomA_[2] = {374, 218}, zoomB_[2] = {374, 218}, zoomScale_ = 1;
    float zoomTo_[5] = {0, 0, 0, 0, 0}, zoomT_ = 0, zoomStep_ = 0;
    bool finished_ = false;
    // MiniGameTimerBar_LeftToRight (+0x730): frames passed (+0x20) of the limit (+0x22), the frame (meta 1) at
    // (+0x18, +0x1A) and the bar (meta 0) at the offset (+0x1C, +0x1E) from it; it stops at the epilogue (+0x738)
    bool timer_ = false, epilogue_ = false;
    uint16_t timerFrames_ = 0, timerLimit_ = 0;
    int16_t timerX_ = 0, timerY_ = 0, timerOffX_ = 0, timerOffY_ = 0;
};
