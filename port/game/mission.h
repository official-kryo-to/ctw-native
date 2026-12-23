// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The mission script runtime: a mission is a chain of callbacks (cScriptProcessBase::Call / SetState) run from
// TimerImpl::Wait, from the WhenEnters / WhenEntersVehicle style conditions and from its sequences' callbacks.
// The game side provides what the script asks of CameraImpl (FadeToBlack, FadeIn), HUDImpl (DisplayObjective,
// AddBlip) and InitMissionText.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "events.h"

class Game;

// Native ownership for callbacks retained outside their script's local wait/watch queues. The original
// callback holds a weak proxy: Stop replaces its generation, and destruction clears the target. A copied
// callback must therefore stop dispatching after either event, while a newly bound callback remains usable.
// Native std::function dispatch replaces member-function IDs and shared/weak storage owns the proxy memory.
// Not ported: script member-function interning and optional stop-handler/virtual reset hooks (the native
// ScriptProcess/Mission interfaces do not expose them). This supplies callback validity, not those hooks.
class ScriptCallbackOwner {
public:
    ScriptCallbackOwner() = default;
    ScriptCallbackOwner(const ScriptCallbackOwner&) = delete;
    ScriptCallbackOwner& operator=(const ScriptCallbackOwner&) = delete;
    std::function<void()> bind(std::function<void()> fn) const;
    // cScriptProcessBase::Call: the event for fn on this owner's current proxy (the priority is the event's top two
    // bits); Stop and the owner's destruction expire it before it is delivered
    CallBack call(std::function<void()> fn, uint32_t priority = 0) const;
    void invalidate();
private:
    struct Proxy {};
    std::shared_ptr<const Proxy> proxy_ = std::make_shared<const Proxy>();
};

// cScriptProcessBase for a mission's helper scripts (cInWaterHelpText, ...): their own waits and watches, which
// Stop drops
class ScriptProcess {
public:
    void wait(int frames, std::function<void()> fn);                    // TimerImpl::Wait (gEventManager)
    void when(std::function<bool()> test, std::function<void()> fn);    // polled every frame until true
    void stop();                                                        // cScriptProcessBase::Stop
    void tick();                                                        // the watches, once per 30 Hz frame
    std::function<void()> callback(std::function<void()> fn) const { return callbacks_.bind(std::move(fn)); }
    CallBack call(std::function<void()> fn, uint32_t priority = 0) const { return callbacks_.call(std::move(fn), priority); }
private:
    struct When { std::function<bool()> test; std::function<void()> fn; };
    std::vector<When> whens_;
    unsigned generation_ = 0;
    ScriptCallbackOwner callbacks_;
};

class Mission {
public:
    virtual ~Mission() = default;
    virtual void start(Game& game) = 0;
    void tick(Game& game);                 // its own process and the conditions that are due, once per 30 Hz frame
    bool finished() const { return finished_; }
    // InitMissionText("KEN_A01"): e_ken_a01.gxt; DisplayObjective ids from 0x52F on are its strings
    bool loadText(const std::string& dataDir, const std::string& name);
    std::u16string text(int id) const;
    // PC extra: told of each file loadText loads (DeviceText::Add, set by Game::init)
    inline static void (*textLoaded)(const std::string& file, const std::vector<std::u16string>& strings) = nullptr;

    // The mission's end state, as cActStructure keeps it: a mission runs until a script passes or fails it.
    enum Outcome { kRunning, kPassed, kFailed };
    Outcome outcome() const { return outcome_; }
    // The cash actually granted at the last pass (ScriptPlayer::GiveMoney in cActStructure::DoRewardForMission): the
    // mission's reward unless it was a replay, when the reward is nothing.
    int32_t rewardCash() const { return rewardCash_; }
    // The countdown clock a timed mission arms: its remaining 30 Hz frames, or -1 when no clock is running.
    int timerRemaining() const { return timerFrames_; }
    bool timerActive() const { return timerFrames_ >= 0; }
    // A multi-objective mission's bookkeeping (e.g. "collect N of X"): the goals set and the ones done so far.
    int objectivesTotal() const { return objTotal_; }
    int objectivesDone() const { return objDone_; }
    bool allObjectivesDone() const { return objTotal_ > 0 && objDone_ >= objTotal_; }

    // HUDImpl::DisplayWinLose / E_MAIN ids and times the mission end uses, from cActStructure::PassMission's path
    // (0x5D "MISSION PASSED" for 0x5A frames; 0x5C "MISSION FAILED" for 0x46) and cActStructure::DoRewardForMission
    // (0xcb8948: 0x5E the reward line and 0x5D together in font 5 for 0x32 frames, then GiveMoney).
    static constexpr int kPassStringId = 0x5D;
    static constexpr int kFailStringId = 0x5C;
    static constexpr int kRewardStringId = 0x5E;
    static constexpr int kPassedDisplayFrames = 0x5A;   // 90
    static constexpr int kFailedDisplayFrames = 0x46;   // 70
    static constexpr int kRewardDisplayFrames = 0x32;   // 50
    static constexpr int kWinLoseFont = 5;

protected:
    virtual void onFrame(Game&) {}                          // the mission's own processes, before its waits
    void wait(int frames, std::function<void()> fn);        // TimerImpl::Wait (gEventManager)
    void when(std::function<bool()> test, std::function<void()> fn);   // polled every frame until true
    void cancelAll();                                       // cScriptProcessBase::Stop
    void finish() { finished_ = true; stopTimer(); cancelAll(); }

    // A mission time limit: `frames` 30 Hz frames down to zero, then onExpire once (TimerImpl::Wait style). tick()
    // counts it with the frame; the clock is dropped when the mission finishes.
    void startTimer(int frames, std::function<void()> onExpire = nullptr) {
        timerFrames_ = frames; onTimer_ = std::move(onExpire);
    }
    void stopTimer() { timerFrames_ = -1; onTimer_ = nullptr; }

    void setObjectiveCount(int n) { objTotal_ = n; objDone_ = 0; }   // the goals a mission tracks
    void completeObjective() { if (objDone_ < objTotal_) ++objDone_; }

    // cActStructure::DoRewardForMission (0xcb8948): a replay earns nothing (WorldImpl::IsOnReplayMission); otherwise
    // the per-mission cash is the reward, and the mission passes. Returns the cash to hand to ScriptPlayer::GiveMoney.
    int32_t passWithReward(int32_t cash, bool replay = false) {
        rewardCash_ = replay ? 0 : cash;
        outcome_ = kPassed;
        finish();
        return rewardCash_;
    }
    void pass() { outcome_ = kPassed; finish(); }    // cActStructure::PassMission (no reward to show)
    void fail() { outcome_ = kFailed; finish(); }    // cActStructure::FailCurrentMission
    // How a mission of the original ends (WorldImpl::MissionFinished, ActStructure::missionFinished): called last, once
    // the script has let go of what it made. The save's slot, the reward, the statistics, the missions this one opens
    // and the lines on screen all come from the mission's id. reason is the second line ("Kenny died."), message the
    // eMissionMessage (ActStructure::Message; 0 for the usual lines). missionPassed returns the cash paid.
    int32_t missionPassed(Game& game, const std::u16string& reason = {}, int message = 0);
    void missionFailed(Game& game, const std::u16string& reason = {}, int message = 0);
    std::function<void()> callback(std::function<void()> fn) const { return callbacks_.bind(std::move(fn)); }
    CallBack call(std::function<void()> fn, uint32_t priority = 0) const { return callbacks_.call(std::move(fn), priority); }

private:
    struct When { std::function<bool()> test; std::function<void()> fn; };
    std::vector<When> whens_;
    std::vector<std::u16string> text_;
    bool finished_ = false;
    unsigned generation_ = 0;   // bumps when everything is cancelled, so a running callback's queue is dropped
    Outcome outcome_ = kRunning;
    int32_t rewardCash_ = 0;
    int timerFrames_ = -1;      // the countdown clock; -1 when none is running
    std::function<void()> onTimer_;
    int objTotal_ = 0, objDone_ = 0;
    ScriptCallbackOwner callbacks_;
public:
    virtual int id() const = 0;           // cMission +0x18; appended after the existing virtual methods.
    // PC extra, for testing (--scene): called before start, which then begins at this scene. false: no such scene
    virtual bool testScene(const std::string&) { return false; }
};

// The player's two cScreenFade states. Camera callbacks use a separate frames+1 timer; this object does not
// dispatch a callback when its numeric interpolation reaches the end. Native initialization starts clear;
// reset() exposes the original Reset state (black, with a one-frame step to clear).
struct ScreenFade {
    // MERGE-FLAG: our fork's ScreenFade (a `white` daze flag + completion-callback toBlack/in + void tick) was
    // superseded by upstream's byte-quantized model below (mode_ selects black/white; int tick). The white daze is
    // preserved via toBlack(frames, black=false); all .cpp definitions (in/fade/reset/renderColour/tick) are upstream's.
    float alpha = 0.f;   // normalized level, for native clients; renderColour uses the original byte quantization
    void toBlack(int frames, bool black = true, bool returnAfter = false); // cScreenFade::FadeOut
    void in(int frames, bool black = true, bool fromBlack = false);        // cScreenFade::FadeIn
    void fade(int target, int frames);                                    // cScreenFade::Fade
    int tick();                                                          // cScreenFade::Process
    void reset();                                                        // cScreenFade::Reset
    void clear() {}                                                      // cScreenFade::Clear: original RET
    bool fading() const { return step_ != 0 || phase_ != 0; }              // cScreenFade::IsFading
    void setBlendAlpha(int a, int b, int c, int d);                        // cScreenFade::SetBlendAlpha
    uint32_t renderColour() const; // Render's RGBA calculation; PDA scissor/orthographic submission is external
    bool fullyFaded() const { return ((uint32_t)level_ & 0xFFFFF000u) == 0x10000; }
    int32_t level() const { return level_; }
private:
    uint8_t phase_ = 0;                          // +0
    int32_t returnFrames_ = 0;                    // +4: automatic return duration, retained until used
    int32_t level_ = 0, step_ = 0;                // +8, +0xC
    uint32_t blendAlpha_ = 0;                     // +0x10
    uint16_t mode_ = 0xFF;                        // +0x14: FF black, BF white
    uint8_t target_ = 0;                          // +0x16
    friend struct ScreenFadeTestAccess;
};

// HUDImpl::AddBlip for the mission: a radar marker (the original's eMarkerRepresentation sprites are drawn as a dot
// in the blip's colour, clamped to the radar's edge when out of range) and, for some representations, a marker in
// the world (markers.h)
struct RadarBlip {
    int32_t pos[3];
    uint32_t colour;   // 0xRRGGBBAA
    int id;
    char label[3]{};   // optional short plugin marker, e.g. A or AA; empty keeps the normal dot
    int8_t marker = -1;          // eMarkerRepresentation: 1 sMarker3D, 5 sMarkerChevron; -1 (a plugin's), 4 radar only
    uint8_t markerColour = 2;    // Location::SetColour (HUDImpl::AddBlip sets 2)
    int16_t markerAngle = 0;     // sMarkerChevron::SetAngle (Marker::SetAngle: degrees x 0xB6)
    uint8_t chevronType = 0;     // Marker::SetChevronType
    int32_t markerSize = 0;      // sPosPrimitive +0x70 (Marker::SetRadius); 0: the representation's own
    bool onRadar = true;         // Marker::SetBlip
    // the radar sprite (iPosition): -1 a plugin's dot; HUDImpl::AddBlip's sprite 106 in palette 7, long range
    int16_t sprite = -1;         // +0x46 (HUDImpl::SetBlipSprite)
    uint8_t palette = 7;         // +0x48 (Marker::SetSpritePalette)
    bool longRange = true;       // +0x4A bit 1 (eBlipRange 1): kept at the radar's edge when far
    int16_t appear = 0x1000;     // +0x40: the pop-in (DrawBlip / AnimScaleBlip), at the scale once it has settled
    int16_t spriteScale = 0x1000;   // the sprite's current scale
    bool inWorld = true;           // Location.SetRender; independent of radar visibility
    // iPosition::DrawBlip's state (GameplayHud::processBlips): the sprite on the radar and the one for the top screen
    int16_t scaleTarget = 0x1000;   // +0x44 (iPosition::SetSpriteScale): what the pop-in settles at
    int16_t appearTop = 0x1000;     // +0x42: the top-screen sprite's pop-in
    int16_t spriteScaleTop = 0x1000;
    bool topScreen = false;         // +0x11 (SetRenderTopScreen): sMarker3D and sMarkerChevron start with it set
    int8_t cooldown = 0;            // +0x14: frames before a blip that left the radar is tried again
    bool spritesMade = false;       // SetupSprites has run since the last HideBlip
    bool radarShown = false, topShown = false;
    uint8_t onEntity = 0;           // script::EntityRef: what a script's marker is on (0: a point), and its uid
    uint32_t entity = 0;
    int32_t radarAt[2] = {0, 0}, topAt[2] = {0, 0};   // SetSpritePos, in Q12 on the 1024 x 768 screen
};


// the missions the port can start (kena01.cpp, ...)
std::unique_ptr<Mission> Mission_Create(const std::string& name);

// The missions of port/game/missions, one file each (the list is generated by port/CMakeLists.txt from their names)
struct MissionFile { const char* name; std::unique_ptr<Mission> (*create)(); };
const std::vector<MissionFile>& Mission_Files();
bool Mission_Has(const std::string& name);   // whether Mission_Create makes one of that name
void Mission_Register(const char* name, std::unique_ptr<Mission> (*create)());   // one more, before the others

// Test entries into the first mission (kena01.cpp): the routine runs directly, as if the script had reached it, so a
// test can follow what it does to the game without the cutscenes and game data that lead up to it
// FindACar: Game::cars[0] stands for the car Setup made (cCarToSteal::Start on it), then SetState(FindACar)
// PortIntroEnd, PortIntroEndSkipped: the port intro sequence ends (SequenceEnd) or is skipped with B (SequenceEndSkipped)
// Setup: the mission's Setup itself (its car, the wanted cap and multiplier, the time and weather, the fade to the car)
enum class KenA01Entry { PlayerSurfaces, GetToShore, FindACar, PortIntroEnd, PortIntroEndSkipped, LandingEnd, LandingEndSkipped,
                         Setup };
void Mission_KenA01Enter(Mission& mission, Game& game, KenA01Entry entry);
