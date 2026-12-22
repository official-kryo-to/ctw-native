// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// kena01::cKEN_A01, the first mission ("Arrival in Liberty"): the prologue on the plane, the landing, the ambush
// at the port and the intro movie, then Huang on the jetty, a car, Uncle Kenny's restaurant and the apartment.
//
// Not ported yet, and passed over here: the on-screen buttons' flashing (cIPhonePad::FlashButton) with the help
// texts (the port draws no touch-button pad). At the port and the
// pier the people are mission peds under orders (Pedestrians::createMissionPed, setExitVehicle, setGoTo, setKill);
// Ped::SetDive rolls them out of the moving car; their cars' goto (Vehicle::SetGoTo) is VehicleGoTo.
#include "mission.h"
#include "game.h"
#include "intro.h"
#include "driving.h"
#include "gototask.h"
#include "hud.h"
#include "sound.h"
#include "text/gxt.h"
#include <cstddef>
#include <cmath>

namespace {
constexpr int32_t fx(float v) { return (int32_t)(v * 4096.f); }
constexpr int deg(int d) { return d * 0xB6; }   // SimpleMover::SetHeading / SetPitch take degrees
enum { kPlane = 1, kShadow = 2 };                // the script's props

class KenA01 : public Mission {
public:
    ~KenA01() override {   // sAreaPrimitive's destructor: the road nodes come back with the mission's end
        if (g_) {
            setRoadNodesOff(roadsA_, false);
            setRoadNodesOff(roadsB_, false);
            releaseSetupArea();                          // (Area::~Area of +0x1568)
            setRoadNodesOff(apartmentRoads_, false);     // (Area::~Area of +0x1578)
        }
    }
    int id() const override { return SaveGame::kKenA01Id; }
    void start(Game& game) override {
        g_ = &game;
        loadText(game.dataDir, "KEN_A01");   // DoneIntro's InitMissionText("KEN_A01")
        init();
    }

private:
    friend void ::Mission_KenA01Enter(Mission&, Game&, KenA01Entry);
    Game* g_ = nullptr;
    uint32_t carUid_ = 0;
    int planeFrame_ = 0, planePitch_ = 0;   // cPlaneLand +0x330, +0x328
    bool planeDone_ = false;                // +0x334
    // its sound (+0x370, the simple SFX's channel) and that sound's pan (+0x374): the mission's memory starts zeroed
    int planeSound_ = -1, planePan_ = 0;
    Emitter* clouds_ = nullptr;
    DoorHandler door_;                      // cCutscene_AtKennys +0x340
    static constexpr int32_t kKennysDoor[3] = {0x145A14, -0x3B999, 0};   // qword_47B508: (325.63, -59.60)

    void onFrame(Game& game) override {
        door_.tick(game);
        inWaterHelp_.tick();
        shoreWatch_.tick();
        deathWatch_.tick();
        findCarHelp_.tick();
        secondHelp_.tick();
        safehouseWatch_.tick();
        stateWatch_.tick();
        carToSteal_.tick();
        chase_.tick();
        chaseDrive();
    }

    bool inVehicle() const { return g_->playerCar >= 0; }   // Ped::GetVehicle().IsValid()
    // cContextHelp::DisplayMissionHelpKey(id, true, frames, true) on gpContextHelp; ids below 0x52F are E_MAIN.gxt's
    bool missionHelp(int id, unsigned frames) {
        return g_->contextHelp.displayMissionHelpKey(*g_, id < 0x52F ? g_->mainText(id) : text(id), true, frames, true);
    }

    // cInWaterHelpText (GetToShore's Init): 30 frames on, the swimming help and then the run help, each for 210 frames
    // when the box is free (else another 30), until both are shown or the player is in a vehicle (CleanUp)
    ScriptProcess inWaterHelp_;
    int inWaterCount_ = 0;   // +0xE8
    void inWaterHelpInit() {
        inWaterCount_ = 0;
        inWaterHelp_.stop();
        inWaterHelp_.wait(0x1E, [this] { inWaterHelpProcess(); });
    }
    void inWaterHelpProcess() {
        if (inVehicle() || inWaterCount_ >= 2) { inWaterHelpCleanUp(); return; }
        const bool shown = missionHelp(inWaterCount_ == 0 ? 0x52F : 0x17A, 0xD2);
        // Not ported: cIPhonePad::FlashButton(0, 7) when the first help is shown (the port draws no touch-button pad)
        if (shown) ++inWaterCount_;
        inWaterHelp_.stop();
        inWaterHelp_.wait(shown ? 0xD2 : 0x1E, [this] { inWaterHelpProcess(); });
    }
    // CleanUp: Stop, HUDImpl::ClearHelp; its +0xEC flag (nothing sets it) would SetElementStatus(2, 0), which
    // HUDImpl::SetElementStatus does nothing for (only elements 0 and 1 are handled)
    void inWaterHelpCleanUp() {
        inWaterHelp_.stop();
        g_->hudText.clearHelp();
    }

    // cFindCarHelpText (FindACar's Init): 210 frames on, the hotwiring help with no time limit once the box is free
    // (else another 30); in a vehicle first: CleanUp
    ScriptProcess findCarHelp_;
    int findCarCount_ = 0;   // +0xE8
    void findCarHelpInit() {
        findCarCount_ = 0;
        findCarHelp_.stop();
        findCarHelp_.wait(0xD2, [this] { findCarHelpProcess(); });
    }
    void findCarHelpProcess() {
        if (inVehicle() || findCarCount_ >= 1) { findCarHelp_.stop(); g_->hudText.clearHelp(); return; }
        // Not ported: cIPhonePad::FlashButton(5, 7) when the help is shown (no touch-button pad in the port)
        if (missionHelp(0x531, 0)) { ++findCarCount_; return; }
        findCarHelp_.stop();
        findCarHelp_.wait(0x1E, [this] { findCarHelpProcess(); });
    }

    // cSecondHelpText (GetToKennys: Pause(210)): the driving helps in turn (0x533, 0x534, 0x535, then E_MAIN's
    // 0x14E) while in a vehicle, 180 frames each; within 25 of the restaurant (qword_47C1B0) the chevron help instead
    // (0x537 in a vehicle, else 0x536), until 40 away
    ScriptProcess secondHelp_;
    int secondCount_ = 0;          // +0xE8
    bool inChevronArea_ = false;   // +0xED
    static constexpr int32_t kRestaurant[3] = {0x145DC2, -0x39970, 0};   // (325.86, -57.59)
    void secondHelpPause(int frames) {
        secondHelp_.stop();
        secondHelp_.wait(frames, [this] { secondHelpProcess(); });
        if (!inChevronArea_) secondHelp_.when([this] { return near(kRestaurant, 25.f); }, [this] { giveChevronHelp(); });
    }
    void secondHelpProcess() {
        secondHelp_.stop();
        if (inChevronArea_)
            secondHelp_.when([this] { return !near(kRestaurant, 40.f); }, [this] { leftChevronArea(); });
        else
            secondHelp_.when([this] { return near(kRestaurant, 25.f); }, [this] { giveChevronHelp(); });
        if (secondCount_ > 3) return;
        if (!inVehicle()) {   // WhenEntersVehicle(DefaultPause)
            secondHelp_.when([this] { return inVehicle(); }, [this] { secondHelpPause(0x1E); });
            return;
        }
        static const int kIds[4] = {0x533, 0x534, 0x535, 0x14E};
        // Not ported: cIPhonePad::FlashButton(2, 7) before the first help and (1, 7) before the second, shown or not
        // (no touch-button pad in the port)
        if (missionHelp(kIds[secondCount_], 0xB4)) {
            ++secondCount_;
            secondHelpPause(0xD2);
        } else {
            secondHelpPause(0x1E);
        }
    }
    void giveChevronHelp() {
        secondHelp_.stop();
        inChevronArea_ = true;
        if (inVehicle()) {
            missionHelp(0x537, 0);   // "Touch the vehicle button to exit..."
            secondHelp_.when([this] { return !inVehicle(); }, [this] { secondHelpPause(0x1E); });
        } else {
            missionHelp(0x536, 0);
        }
        secondHelp_.when([this] { return !near(kRestaurant, 40.f); }, [this] { leftChevronArea(); });
    }
    void leftChevronArea() {
        secondHelp_.stop();
        inChevronArea_ = false;
        g_->contextHelp.clearHelp(*g_);
        secondHelpPause(0x1E);
    }

    // GoToSafehouse's watches: the apartment's area (ParkAtSafehouseComplete) and, in a vehicle, the handbrake help
    // within 50 of (310.52, 23.67) (qword_47E350); on foot, the help's check again once in a vehicle
    ScriptProcess safehouseWatch_;
    static constexpr int32_t kHandbrakeArea[3] = {0x136851, 0x17AB8, 0};
    void goToSafehouse() {
        safehouseWatch_.stop();
        safehouseWatch_.when([this] {
            const int32_t home[3] = {fx(364.08f), fx(25.02f), 0};
            return near(home, 5.f);
        }, [this] {
            safehouseWatch_.stop();
            parkAtSafehouseComplete();
        });
        if (inVehicle())
            safehouseWatch_.when([this] { return near(kHandbrakeArea, 50.f); }, [this] { doHandbrakeHelp(); });
        else
            safehouseWatch_.when([this] { return inVehicle(); }, [this] {   // DoHandbrakeEnteredVehicle
                if (near(kHandbrakeArea, 50.f)) doHandbrakeHelp();
                else goToSafehouse();
            });
    }
    // DoHandbrakeHelp: once a game (SaveGameImpl::HelpDisplayed(0x35)), in a vehicle, E_MAIN's 0x14F for 180 frames
    void doHandbrakeHelp() {
        if (!g_->helpDisplayed(0x35) && inVehicle()) {
            g_->setHelpDisplayed(0x35);
            missionHelp(0x14F, 0xB4);
        }
        goToSafehouse();
    }

    // Not ported: placement's world safety/entity clearing, occupied-vehicle routing and sector hooks
    // (the legacy adapter only stores position; the two audited on-foot placements also call DeadStop).
    void placePlayer(float x, float y, float z) {
        const int32_t at[3] = {fx(x), fx(y), fx(z)};
        std::copy(at, at + 3, g_->player.pos);
    }

    // cKEN_A01::Init: the screen goes black, then FadedInit
    void init() {
        g_->cutscene = g_->scriptCutscene = true;
        fadeToBlack(1, [this] { doPlaneIntro(); });
    }

    void setTime(uint32_t t) {
        g_->world.timeCycle().setTime(t);
        g_->world.timeCycle().evaluate();
    }

    // CameraImpl::FadeToBlack / FadeIn(frames, callback, .., true): the screen's fade (the player's +0x114C, the one
    // cGame::Render draws) and the callback from TimerImpl::Wait(frames + 1), not from the fade's end
    void fadeToBlack(int frames, std::function<void()> fn = nullptr) {
        g_->screenFade.toBlack(frames);
        if (fn) wait(frames + 1, std::move(fn));
    }
    void fadeIn(int frames, std::function<void()> fn = nullptr) {
        g_->screenFade.in(frames);
        if (fn) wait(frames + 1, std::move(fn));
    }
    // CameraImpl::GetScreenBrightNess: 16 - the screen fade's level >> 12 (0 black, 16 clear)
    int brightness() const { return 16 - (g_->screenFade.level() >> 12); }
    // Both Begin callers use the shared fader, with external callbacks owned by this mission.
    void fadeOutAndFadeIn(std::function<void()> setup, std::function<void()> finished, int frames) {
        g_->globalFader.init(*g_,callback(std::move(setup)),callback(std::move(finished)),true,true,frames);
    }

    // a sequence whose normal end goes on to `next` and whose skip-all (Escape, or holding) goes to the movie
    Sequence* play(const char* name, std::function<void()> next, bool skipAllToMovie = true) {
        Sequence* s = g_->startSequence(name);
        if (!s) { wait(1, next); return nullptr; }
        s->setCallback(Sequence::kEnded, [this, next] { wait(1, next); });
        s->setCallback(Sequence::kSkipped, [this, next] { wait(1, next); });
        if (skipAllToMovie) s->setCallback(Sequence::kSkippedWithB, [this] { wait(1, [this] { startIntro(); }); });
        return s;
    }

    // DoPlaneIntro / cPreIntro::Begin: noon, Huang near the airport (so the city there is loaded), the plane over
    // the sea under the first camera, then his monologue on the plane (NewIntro1), faded in
    void doPlaneIntro() {
        g_->safehouses.disable(*g_, true);   // FadedInit
        setTime(0xC000);
        placePlayer(1762.45f, -66.53f, 2.f);
        g_->scriptProps.push_back({kPlane, 8, {fx(1411.72f), fx(692.70f), fx(10.f)}, 0, 0});
        // the sky the plane flies through: the clouds below drifting south, a contrail behind each engine and a
        // vapour stream off each wingtip (FXImpl::CreateClouds / CreateContrail / CreateFountain)
        const int16_t drift[3] = {0, -0x800, 0};
        const int32_t cloudAt[3] = {fx(1411.72f), fx(692.70f), fx(10.f)};
        clouds_ = TheParticles().add<CloudsEmitter>(cloudAt, drift);
        const int32_t south[3] = {0, -0x1000, 0};
        for (float x : {1413.22f, 1410.22f}) {
            const int32_t at[3] = {fx(x), fx(682.70f), fx(13.5f)};
            g_->contrails.push_back(std::make_unique<Contrail>(at, south));
        }
        const int16_t jet[3] = {0, -0x4000, 0};
        for (float x : {1421.32f, 1402.12f}) {
            const int32_t at[3] = {fx(x), fx(688.70f), fx(12.f)};
            g_->fountains[Game::kScriptFountains].push_back(std::make_unique<Fountain>(at, jet));
        }
        // Begin waits 45 frames for PreSlightDelay: the plane's music (SoundImpl::StartCutsceneMusic(0x16, false)),
        // then 15 for SlightDelay: PlaySequence; WaitBeforeFade's 5 frames, then DoFadeIn: FadeIn(30) if the screen
        // is black
        wait(0x2D, [this] {
            g_->radio.playPauseStream(0x16, false);
            wait(0xF, [this] {
                // The sequence's end (27) is cPreIntro::SequenceEnd and its skip (28) SequenceEndSkippedWithB, both
                // FadeBeforeEnd; its skip of everything (29) is SequenceEndSkipped, which notes it (+0x328) first.
                // None waits a frame: each is a SetState
                Sequence* intro = g_->startSequence("CSS_KEN_A01_NewIntro1.seq");
                if (!intro) { wait(1, [this] { preIntroFadeBeforeEnd(); }); return; }
                preIntroSkipped_ = false;
                intro->setCallback(Sequence::kEnded, [this] { preIntroFadeBeforeEnd(); });
                intro->setCallback(Sequence::kSkipped, [this] { preIntroFadeBeforeEnd(); });
                intro->setCallback(Sequence::kSkippedWithB, [this] { preIntroSkipped_ = true; preIntroFadeBeforeEnd(); });
                intro->restoreComic = true;   // cPreIntro::Begin: SetRestorePDA(.., 0x3A)
                wait(5, [this] { if (brightness() == 0) g_->screenFade.in(30); });
            });
        });
    }

    bool preIntroSkipped_ = false;   // cPreIntro +0x328: everything was skipped
    // cPreIntro::FadeBeforeEnd: to black over 15 frames unless the screen is black already (IsScreenFaded(true,
    // false): the callback at once); FadedBeforeEnd is SetState(End)
    void preIntroFadeBeforeEnd() {
        if (g_->screenFade.fullyFaded()) preIntroEnd();
        else fadeToBlack(0xF, [this] { preIntroEnd(); });
    }
    // cPreIntro::End: the plane and its sky go, the music ends; then the callback it was started with: DonePlaneIntro,
    // which is SetState(DoLandingIntro), or after a skip of everything StartIntro
    // Not ported: cScriptSequenceBase::HandleSkippedSequence for CSS_KEN_A01_PlaneLand and CSS_KEN_A01_NewIntro2 after
    // such a skip (cSequence::AddSkippedTextToBrief puts their lines in the mission brief; the port has no brief)
    void preIntroEnd() {
        g_->unloadSequence();
        endPlaneIntro();
        if (preIntroSkipped_) startIntro();
        else setState(&KenA01::doLandingIntro);
    }
    void endPlaneIntro() {
        g_->radio.stopPauseStream();   // SoundImpl::EndCutsceneMusic
        g_->removeScriptProp(kPlane);
        if (clouds_ && TheParticles().contains(clouds_)) TheParticles().remove(clouds_);
        clouds_ = nullptr;
        g_->contrails.clear();
        g_->fountains.erase(Game::kScriptFountains);
    }

    // DoLandingIntro / cPlaneLand::IntroSetup: the plane high over the bay heading south-west with its shadow on
    // the water below; callback 0 starts it (StartPlane), then WaitAfterLanding's 30 frames
    // (cPlaneLand::Begin: FadeOutAndFadeIn(IntroSetup, IntroFinished, 15))
    void doLandingIntro() {
        fadeOutAndFadeIn([this] {   // IntroSetup
            g_->removeScriptProp(kPlane);
            g_->scriptProps.push_back({kPlane, 8, {fx(2085.08f), fx(-71.64f), fx(80.f)}, (uint16_t)deg(0xE1), 0});
            g_->scriptProps.push_back({kShadow, 0x8D, {fx(2085.08f), fx(-71.64f), fx(2.f)}, (uint16_t)deg(0xE1), 0});
            placePlayer(1752.17f, 21.06f, 0.f);
            planeFrame_ = planePitch_ = 0;
            planeDone_ = false;
            planePan_ = 0;
        }, [this] {   // IntroFinished: the landing's music (SoundImpl::StartCutsceneMusic(0x15, false)), PlaySequence
            g_->radio.playPauseStream(0x15, false);
            // The sequence's end (27) is cPlaneLand::SequenceEnd and its skip (28) SequenceEndSkippedWithB, both
            // SetState(End); its skip of everything (29) is SequenceEndSkipped, which notes it (+0x32C) first
            landingSkipped_ = false;
            Sequence* s = g_->startSequence("CSS_KEN_A01_PlaneLand.seq");
            if (!s) { wait(1, [this] { landingEnd(); }); return; }
            s->setCallback(Sequence::kEnded, [this] { landingEnd(); });
            s->setCallback(Sequence::kSkipped, [this] { landingEnd(); });
            s->setCallback(Sequence::kSkippedWithB, [this] { landingSkipped_ = true; landingEnd(); });
            s->setCallback(0, [this] { wait(1, [this] { movePlane(); }); });   // StartPlane
            // PlaneSound: Begin's LoadBankNow(0x13) put carbnkpl in RAM bank 1; its sample 0, full volume, once,
            // from the middle (PlaySimpleSFX(0, 0x7F, 2, false, 1, 0x3F))
            if (s) s->setCallback(1, [this] { planeSound_ = TheSound().playBankSfx(0x13, 0, 0x7F, 0x3F, false); });
        }, 0xF);
    }

    bool landingSkipped_ = false;   // cPlaneLand +0x32C: everything was skipped
    // cPlaneLand::End: the plane stops being moved (+0x32D) after one last MovePlane a frame back (+0x330 less one);
    // to black over 15 frames unless the screen is black already, then IntroEndFinished
    void landingEnd() {
        planeDone_ = true;
        --planeFrame_;
        movePlane();
        if (g_->screenFade.fullyFaded()) landingIntroEndFinished();
        else fadeToBlack(0xF, [this] { landingIntroEndFinished(); });
    }
    // cPlaneLand::IntroEndFinished: the plane and its shadow go, its sound stops, the camera goes behind the player
    // (CameraImpl::SetBehindPlayer(0), twice); Finish: the callback it was started with, DoneLandingIntro (which is
    // SetState(WaitAfterLanding): 30 frames on DoPortIntro) or after a skip of everything StartIntro
    // Not ported: cScriptSequenceBase::HandleSkippedSequence for CSS_KEN_A01_NewIntro2 after such a skip (see preIntroEnd)
    void landingIntroEndFinished() {
        g_->removeScriptProp(kPlane);
        g_->removeScriptProp(kShadow);
        if (planeSound_ != -1) TheSound().stopBankSfx(planeSound_);   // SoundImpl::StopSimpleSFX
        planeSound_ = -1;
        setBehindPlayer();
        setBehindPlayer();
        if (landingSkipped_) { startIntro(); return; }
        setState(&KenA01::waitAfterLanding);
    }
    // cKEN_A01::WaitAfterLanding: 30 frames on DoneWaitingAfterLanding, which is SetState(DoPortIntro)
    void waitAfterLanding() { wait(0x1E, [this] { setState(&KenA01::doPortIntro); }); }

    // cPlaneLand::MovePlane, every frame: down the glide path, the shadow under it, the nose lifting for the last
    // seventy frames; gone after 181
    void movePlane() {
        if (planeSound_ != -1) {   // the sound pans a step right each frame
            TheSound().panBankSfx(planeSound_, planePan_);
            planePan_ = planePan_ + 1 >= 0x7F ? 0x7F : planePan_ + 1;
        }
        const int n = planeFrame_;
        if (Game::ScriptProp* plane = g_->scriptProp(kPlane)) {
            plane->pos[0] = fx(2085.08f) + n * fx(-1.445f);
            plane->pos[1] = fx(-71.64f) + n * fx(-1.45f);
            plane->pos[2] = 0x50000 + n * (int32_t)0xFFFFF8E4;
            if (Game::ScriptProp* shadow = g_->scriptProp(kShadow)) {
                shadow->pos[0] = plane->pos[0];
                shadow->pos[1] = plane->pos[1];
                shadow->pos[2] = 0x2000;
            }
        }
        if (++planeFrame_ >= 0xB5) {
            g_->removeScriptProp(kPlane);
            planeDone_ = true;
        } else if (!planeDone_) wait(1, [this] { movePlane(); });
        if (planeFrame_ >= 0x6F) {
            if (Game::ScriptProp* plane = g_->scriptProp(kPlane)) plane->pitch = (int16_t)deg(planePitch_);
            if (planeFrame_ & 1) --planePitch_;
        }
    }

    // DoPortIntro / cKenA01Intro: the port and the ambush (NewIntro2)
    // ---- DoPortIntro / cKenA01Intro: the airport, the escort and the ambush (NewIntro2) ----
    // Huang comes down the plane's steps as two bodyguards drive up in Kenny's car (vehicle 67); two cars (21) of
    // ambushers race in, stop the escort and shoot the bodyguards, and Huang is hit. The sequence's callbacks move
    // everything (ids 0..17); people are mission peds under script orders, the cars drive with the traffic AI's yoke.
    enum { kBodyguard1, kBodyguard2, kAmbusherA1, kAmbusherB1, kAmbusherA2, kAmbusherB2, kActors };
    enum { kCarA, kCarB, kEscort, kCars };
    enum { kParkedPlane = 3, kParkedShadow = 4 };
    struct Actor { uint32_t ped = 0; };   // the script's Ped: a mission ped under orders (Pedestrians::createMissionPed)
    struct SceneCar {
        uint32_t uid = 0;
        bool driving = false, finishing = false;
        int32_t goal[3] = {0, 0, 0};
        int speed = 0;                 // cVehicle +0x955
        VehicleGoTo driver;
    };
    Actor actors_[kActors];
    SceneCar sceneCars_[kCars];
    bool sceneOn_ = false;

    Pedestrians::Ped* ped(int actor) {
        if (!actors_[actor].ped) return nullptr;
        for (Pedestrians::Ped& p : g_->peds.peds) if (p.uid == actors_[actor].ped) return &p;
        return nullptr;
    }
    Vehicle* car(int which) {
        if (!sceneCars_[which].uid) return nullptr;
        for (Vehicle& c : g_->cars) if (c.uid == sceneCars_[which].uid) return &c;
        return nullptr;
    }
    static int16_t angleTo(int64_t dx, int64_t dy) { return (int16_t)(atan2f((float)dx, (float)dy) * 10430.f); }

    // WorldImpl::CreateVehicle + SetPosition / SetHeading (degrees) / SetNoSkid
    void makeCar(int which, int info, float x, float y, int headingDeg, int palette = -1) {   // (+ Vehicle::SetColour)
        const int32_t at[3] = {fx(x), fx(y), 0};
        sceneCars_[which] = SceneCar{};
        const int i = g_->spawnCar(info, at, (int16_t)deg(headingDeg), palette);
        if (i < 0) return;
        g_->cars[i].keep = true;
        sceneCars_[which].uid = g_->cars[i].uid;
    }
    // WorldImpl::CreatePed(type, player) + SetMale(true) + SetColour(palette, palette) + WarpIntoVehicle(car, seat, false)
    void makeActor(int which, int type, int palette, int carIndex, int seat) {
        Vehicle* c = car(carIndex);
        const int32_t at[3] = {c ? c->pos[0] : g_->player.pos[0], c ? c->pos[1] : g_->player.pos[1],
                               c ? c->pos[2] : g_->player.pos[2]};
        Actor& a = actors_[which];
        a = Actor{};
        a.ped = g_->peds.createMissionPed(*g_, type, at);
        Pedestrians::Ped* p = ped(which);
        if (!p) return;
        g_->peds.setMale(*p, true);
        g_->peds.setColour(*p, palette, palette);
        if (c) g_->peds.warpIntoVehicle(*g_, *p, *c, seat);
    }
    // cKenA01Intro::Begin's Ped::GiveWeapon(5, 9999, false), Entity::SetProofs(true, false, false, false, false, true,
    // false, false, false) and Ped::SetFireChance: a pistol, no bullet hurts him, and how often his shots are aimed true
    void armActor(int which, int fireChance) {
        Pedestrians::Ped* p = ped(which);
        if (!p) return;
        g_->peds.giveWeapon(*p, 5, 0x270F, false);
        g_->peds.setProofs(*p, true, false, false, false, false, true, false, false, false);
        g_->peds.setFireChance(*p, (unsigned)fireChance);
    }
    void dive(int which) {   // Ped::SetDive(direction, 0x20000000, Entity())
        if (Pedestrians::Ped* p = ped(which)) g_->peds.setDive(*p, 0x20000000);
    }
    // Ped::SetKill(target, 0x10C00000)
    void setKill(int shooter, int target) {
        Pedestrians::Ped* p = ped(shooter);
        if (p && actors_[target].ped) g_->peds.setKill(*p, actors_[target].ped, 0x10C00000);
    }
    // Vehicle::SetGoTo + SetSpeed: the driver's goto task drives the car under physics
    // (the targets as the binary has them: fx() of a two-decimal float can round a 4096th away)
    void driveTo(int which, int32_t x, int32_t y, int speed, uint32_t flags = 0x21) {
        if (Vehicle* v = car(which)) v->setToPhysics(true);
        SceneCar& c = sceneCars_[which];
        c.driving = true;
        c.finishing = false;
        c.goal[0] = x;
        c.goal[1] = y;
        c.goal[2] = 0;
        c.speed = speed;
        c.driver.setGoTo(c.goal, flags);
    }
    // SimpleMover::SetVelocity(GetForward() x speed)
    void launch(int which, int unitsPerSecond) {
        if (Vehicle* c = car(which))
            for (int k = 0; k < 3; ++k) c->vel[k] = c->fwd[k] * unitsPerSecond;
    }
    // Vehicle::SetStop / ClearAllOrders on a scene car: its goto is over
    void setStop(int which, bool now) {
        sceneCars_[which].driving = false;
        if (Vehicle* c = car(which)) g_->setStop(*c, now);
    }
    void clearOrders(int which) {
        sceneCars_[which].driving = false;
        if (Vehicle* c = car(which)) g_->clearCarOrders(*c);
    }
    // Entity::SetPosition + SetHeading: the port's vehicles take their pose when made, so the car is made again
    // there, its driver kept in it
    void placeCar(int which, float x, float y, int headingDeg) {
        Vehicle* c = car(which);
        if (!c) return;
        const int info = c->infoId;
        g_->clearCarOrders(*c);
        int seats[kActors];   // those in it are set down in the same seats of the new car (removeCar refuses an occupied one)
        for (int a = 0; a < kActors; ++a) {
            seats[a] = -1;
            Pedestrians::Ped* p = ped(a);
            if (!p || p->vehicle != c->uid || p->exiting) continue;
            seats[a] = p->seat;
            c->seatUser[p->seat] = -1;
            p->vehicle = 0;
            p->seat = -1;
        }
        g_->removeCar((int)(c - g_->cars.data()));
        makeCar(which, info, x, y, headingDeg);
        Vehicle* n = car(which);
        for (int a = 0; a < kActors; ++a)
            if (seats[a] >= 0 && n)
                if (Pedestrians::Ped* p = ped(a)) g_->peds.warpIntoVehicle(*g_, *p, *n, seats[a]);
    }
    // Ped::SetExitVehicle(true, false, true): the ped's pending order, run by Pedestrians::scriptOrders
    void getOut(int which) {
        if (Pedestrians::Ped* p = ped(which)) g_->peds.setExitVehicle(*p, true, true);
    }
    // Ped::SetGoTo(point), and Ped::SetWalking(true) where the script calls it (the point as the binary has it)
    void goTo(int which, int32_t x, int32_t y, bool walking) {
        Pedestrians::Ped* p = ped(which);
        if (!p) return;
        const int32_t at[3] = {x, y, 0};
        g_->peds.setGoTo(*p, at);
        if (walking) g_->peds.setWalking(*p, true);
    }

    void sceneStep() {   // once a frame while the scene plays
        if (!sceneOn_) return;
        for (int i = 0; i < kCars; ++i) {
            SceneCar& sc = sceneCars_[i];
            Vehicle* c = car(i);
            if (!c) continue;
            if (sc.finishing) {   // its goto done last frame: cVehicle::ApplyDefaultOrders' cIdle (a script's car)
                sc.finishing = false;
                g_->scriptCarControls[c->uid] = Vehicle::Controls{};
            }
            if (!sc.driving) continue;
            Vehicle::Controls yoke;
            if (sc.driver.process(*g_, *c, sc.speed, yoke)) {
                sc.driving = false;
                sc.finishing = true;
            }
            g_->scriptCarControls[c->uid] = yoke;
        }
        wait(1, [this] { sceneStep(); });
    }

    void doPortIntro() {   // cKenA01Intro::Begin
        endScene();
        sceneOn_ = true;
        portIntroSkipped_ = false;   // the intro's Start clears +0x328
        // (black since cPlaneLand::End; WaitForFadeInAirport fades in)
        g_->world.loadAllNow(1775.f, -60.f);
        // the apron cleared (Area::ClearEntities; SetCarGensOff, SetRoadNodesOff)
        for (int i = (int)g_->cars.size() - 1; i >= 0; --i)
            if (i != g_->playerCar) g_->removeCar(i);
        placePlayer(1762.45f, -66.53f, 2.f);
        g_->player.setHeading((int16_t)deg(0x5A));
        g_->scriptProps.push_back({kParkedPlane, 0x6C, {fx(1761.47f), fx(-62.53f), 0}, (uint16_t)deg(0xA5), 0});
        g_->scriptProps.push_back({kParkedShadow, 0x8D, {fx(1761.47f), fx(-62.53f), 0x1000}, (uint16_t)deg(0xA5), 0});
        makeCar(kCarA, 0x15, 1738.72f, 25.13f, 0x87);
        makeCar(kCarB, 0x15, 1734.43f, 34.71f, 0x87);
        makeCar(kEscort, 0x43, 1765.02f, -146.77f, 0);
        makeActor(kBodyguard1, 0x13, 0x1C, kEscort, 0);
        makeActor(kBodyguard2, 0x13, 0x1C, kEscort, 1);
        makeActor(kAmbusherA1, 1, 3, kCarA, 0);
        makeActor(kAmbusherB1, 1, 3, kCarB, 0);
        makeActor(kAmbusherA2, 1, 3, kCarA, 2);
        makeActor(kAmbusherB2, 1, 3, kCarB, 1);
        armActor(kAmbusherA1, 0x28);
        armActor(kAmbusherB1, 0x55);
        armActor(kAmbusherA2, 0x2D);
        armActor(kAmbusherB2, 0x5A);
        armActor(kBodyguard1, 0x2D);
        armActor(kBodyguard2, 0x5A);
        // The sequence's end (27) and skip (28) are SequenceEnd, its skip with B (29) SequenceEndSkipped; none of them
        // waits a frame (the callbacks are delivered in the frame's Process), and the sequence not being there is play()'s
        Sequence* s = g_->startSequence("CSS_KEN_A01_NewIntro2.seq");
        if (!s) { wait(1, [this] { portIntroSequenceEnd(); }); return; }
        s->setCallback(Sequence::kEnded, [this] { portIntroSequenceEnd(); });
        s->setCallback(Sequence::kSkipped, [this] { portIntroSequenceEnd(); });
        s->setCallback(Sequence::kSkippedWithB, [this] { portIntroSequenceEndSkipped(); });
        s->restoreComic = true;   // cKenA01Intro::Begin: SetRestorePDA(.., 0x3A)
        s->setCallback(0, [this] {   // PlayerMiddleOfStairs
            placePlayer(1762.83f, -66.49f, 1.4f);
            g_->player.setHeading((int16_t)deg(0x5A));
        });
        s->setCallback(1, [this] {   // PlayerBottomOfStairs: he walks towards the car
            placePlayer(1763.47f, -66.42f, 0.f);
            g_->player.deadStop();
            g_->player.setHeading((int16_t)deg(0x5A));
            g_->scriptWalk.on = true;
            g_->scriptWalk.target[0] = fx(1776.98f);
            g_->scriptWalk.target[1] = fx(-63.74f);
            g_->scriptWalk.walking = true;
        });
        s->setCallback(2, [this] { driveTo(kEscort, 7250862, -389570, 0x10); });   // EscortStart
        s->setCallback(3, [this] { driveTo(kEscort, 7225016, -354508, 0xA); });    // EscortTurn1
        s->setCallback(4, [this] { driveTo(kEscort, 7310622, -293232, 0xB); });    // EscortTurn2
        s->setCallback(5, [this] { driveTo(kEscort, 7304273, -251699, 5); });      // EscortTurn3
        s->setCallback(6, [this] { getOut(kBodyguard1); goTo(kBodyguard1, 7290347, -254402, true); });   // FirstBodyguardOut
        s->setCallback(7, [this] { getOut(kBodyguard2); });                         // SecondBodyguardOut
        s->setCallback(8, [this] {   // SetCarsOff: the ambushers race in
            driveTo(kCarA, 7449804, -239861, 0x78);
            driveTo(kCarB, 7551549, -293437, 0x78);
            launch(kCarA, 0x32);
            launch(kCarB, 0x32);
        });
        s->setCallback(0xE, [this] {   // RepositionCars: stopped dead, orders cleared, and moved
            setStop(kCarA, true);
            setStop(kCarB, true);
            clearOrders(kCarA);
            clearOrders(kCarB);
            placeCar(kCarA, 1779.74f, 36.20f, 0x87);
            placeCar(kCarB, 1803.20f, 31.01f, 0x87);
        });
        s->setCallback(9, [this] {   // AndSetOff: down on the escort from the north
            g_->radio.disableAmbientTrack(true);   // SoundImpl::DisableAmbientTrack(true)
            placeCar(kCarA, 1774.59f, 13.54f, 0xB4);
            placeCar(kCarB, 1779.36f, 2.65f, 0xB4);
            driveTo(kCarA, 7274332, -320512, 0x78);
            driveTo(kCarB, 7306158, -323010, 0x78);
            launch(kCarA, 0x32);
            launch(kCarB, 0x32);
        });
        s->setCallback(0xA, [this] {   // HandbrakeTurn1: the skid (resbnk 0x2F4 at 0x28, once), car B round
            TheSound().playResidentSfx(0x2F4, 0x28, 0x3F, false);
            if (Vehicle* c = car(kCarB)) g_->setTempAction(*c, DirectVehicleControl::HandbrakeTurn, 0x78);
        });
        s->setCallback(0xB, [this] {   // AllStop1: car B told to stop
            clearOrders(kCarB);
            setStop(kCarB, false);
        });
        s->setCallback(0xC, [this] {   // AllStop2: car A brakes
            if (Vehicle* c = car(kCarA)) g_->setTempAction(*c, DirectVehicleControl::BrakeStop, 0x78);
        });
        s->setCallback(0xD, [this] {   // EverybodyOut, then the shooting (Shoot1, Out2, Out4)
            getOut(kAmbusherB1);
            goTo(kAmbusherB1, 7349493, -184238, false);
            wait(0x23, [this] {   // Shoot1, and BodyShoot1 two frames on: they fire at each other (no bullet hurts them)
                setKill(kAmbusherB1, kBodyguard2);
                wait(2, [this] { setKill(kBodyguard2, kAmbusherB1); });
            });
            wait(0x11, [this] {   // Out2 (BodyRun, ten frames on, does nothing)
                setStop(kCarA, true);
                getOut(kAmbusherA1);
                setKill(kAmbusherA1, kBodyguard1);
                setKill(kBodyguard1, kAmbusherA1);
                wait(0x14, [this] {   // PlayerRoll: Huang turns to the shooting
                    if (Pedestrians::Ped* p = ped(kAmbusherA1))
                        g_->player.setHeading(angleTo((int64_t)p->body.pos[0] - g_->player.pos[0],
                                                      (int64_t)p->body.pos[1] - g_->player.pos[1]));
                });
            });
            wait(0x1E, [this] { getOut(kAmbusherB2); setKill(kAmbusherB2, kBodyguard2); });   // Out4
        });
        s->setCallback(0x10, [this] {   // HuangHit: shot, he falls
            g_->scriptWalk.on = false;
            g_->player.playOneShot(0x2B, 0x2A, false);
            g_->scriptAnim = true;
        });
        s->setCallback(0x11, [] { TheSound().playResidentSfx(0x293, 0x40, 0x3F, false); });   // ShotSound: PlaySimpleSFX(0x293, 0x40, 2, false, 0, 0x3F)
        // WaitForFadeInAirport, 40 frames on: FadeIn(15) if the screen is black (IsScreenFaded(true, false)), else nothing
        portIntro_.wait(0x28, [this] { if (g_->screenFade.fullyFaded()) g_->screenFade.in(15); });
        wait(1, [this] { sceneStep(); });
    }

    // cKenA01Intro's own process: the Call() of WaitForFadeInAirport, which SetState's Stop drops
    ScriptProcess portIntro_;
    bool portIntroSkipped_ = false;   // +0x328: the sequence was skipped with B
    // cKenA01Intro::SequenceEndSkipped
    void portIntroSequenceEndSkipped() {
        portIntroSkipped_ = true;
        portIntroSequenceEnd();
    }
    // cKenA01Intro::SequenceEnd, DoFadeOutBeforeEnd and FadedOutBeforeEnd are each SetState to the next, so they run at
    // once: to black in no frames unless the screen is black already (IsScreenFaded(true, false); the callback of
    // either is the null proxy), then End
    void portIntroSequenceEnd() {
        portIntro_.stop();
        if (!g_->screenFade.fullyFaded()) g_->screenFade.toBlack(0);
        portIntroEnd();
    }
    // The intro's End: the scene's people, cars and props go (the 11 Entity::Delete), EndCutscene(0, true), the
    // ambient track is back; then the callback it was started with: after a skip with B StartIntro, else DonePortIntro,
    // which is SetState(StartIntro)
    // Not ported: WorldImpl::SetSkidmarkFade(true) (the skid-mark manager's global byte is not modelled; each mark carries its own fade)
    // Not ported: Area::SetCarGensOff(false) and Area::SetRoadNodesOff(false) of the area at +0x418 (Begin does not make that area)
    // Not ported: WorldImpl::SetEmergencyServicesActive(true x4) (Begin does not turn them off; the port has none to switch)
    // Not ported: Entity::Set(player, 2) (Begin's Entity::Set(player, 1) is not in the port either)
    // The rest of EndCutscene(0, true) is covered by startIntro's StartCutscene(true) that follows
    void portIntroEnd() {
        endScene();   // 11 x Entity::Delete(false), DisableAmbientTrack(false), SetStopAnim
        g_->cutscene = g_->scriptCutscene = false;   // EndCutscene(0, true)
        TheSound().pedCommentsActive = true;          // EndCutscene: SoundImpl::PedCommentsActive(true)
        if (!portIntroSkipped_) {
            stateWatch_.stop();
            g_->onHotwire = nullptr;
            setDefaultCallbacks();   // DonePortIntro: SetState(StartIntro)
        }
        startIntro();
    }

    void endScene() {   // cKenA01Intro::End: everything the scene made goes
        sceneOn_ = false;
        g_->radio.disableAmbientTrack(false);   // SoundImpl::DisableAmbientTrack(false) (set only by AndSetOff)
        for (int i = 0; i < kActors; ++i)
            if (actors_[i].ped) g_->peds.removeMissionPed(*g_, actors_[i].ped);
        for (int i = 0; i < kCars; ++i) {
            if (!sceneCars_[i].uid) continue;
            g_->directControls.erase(sceneCars_[i].uid);
            g_->scriptCarControls.erase(sceneCars_[i].uid);
            if (Vehicle* c = car(i)) g_->removeCar((int)(c - g_->cars.data()));
        }
        for (Actor& a : actors_) a = Actor{};
        for (SceneCar& c : sceneCars_) c = SceneCar{};
        g_->removeScriptProp(kParkedPlane);
        g_->removeScriptProp(kParkedShadow);
        g_->scriptWalk.on = false;
        g_->scriptAnim = false;
    }

    // StartIntro, NextPartStartIntro and cIntroDrive::StartMovie: the intro movie, then DoneIntro
    void startIntro() {
        endPlaneIntro();   // (skipped straight here)
        endScene();
        g_->removeScriptProp(kShadow);
        g_->stopSequence();
        g_->cutscene = g_->scriptCutscene = true;
        g_->widescreen.set(true);   // StartIntro: CameraImpl::StartCutscene(true)
        g_->radio.stopPauseStream();   // StartIntro: SoundImpl::EndCutsceneMusic (PauseSound(true): IntroMovie)
        // NextPartStartIntro: SoundImpl::PedCommentsActive(false) (and SetcarEnginesActive(false), whose flag,
        // cAudioManager +0x30A6, nothing reads)
        TheSound().pedCommentsActive = false;
        wait(0xF, [this] {
            if (g_->startupScreens && !IntroMovie::play(g_->dataDir, [this](double s, int w, int h) { driveText(s, w, h); }))
                g_->quitRequested = true;
            doneIntro();
        });
    }

    // cIntroDrive::StartSequence / PlayNextLine: over the movie, the talk in the car. Line n is DriveText_n (the
    // cutscene table's string 20 + n) from frame kDriveText[n] of the movie for 149 frames (WhenTimePasses, ms).
    static constexpr int kDriveText[20] = {600,  715,  955,  1145, 1285, 1430, 1670, 1830, 1970, 2485,
                                           2685, 3000, 3115, 3235, 3475, 3730, 3840, 3950, 4060, 4170};
    std::vector<std::u16string> cutText_;
    void driveText(double seconds, int W, int H) {
        if (cutText_.empty()) {
            GxtFile gxt;
            if (gxt.load(g_->dataDir + "/e_ckna01.gxt"))
                for (size_t i = 0; i < gxt.count(); ++i) cutText_.push_back(gxt.get(i));
            if (cutText_.empty()) cutText_.push_back(u"");
        }
        const int frame = (int)(seconds * 30.0);
        int line = -1;
        for (int n = 0; n < 20; ++n)
            if (frame >= kDriveText[n] && frame < kDriveText[n] + 149) line = n;
        if (line < 0 || 20 + line >= (int)cutText_.size()) return;
        std::u16string text = cutText_[20 + line];
        while (!text.empty() && text.back() == 0) text.pop_back();
        Hud_Begin(W, H);   // OS_MovieSetText: centred at the bottom of the picture
        const float k = H / 768.f, scale = 1.25f * k;
        const std::u16string wrapped = Hud_Wrap16(text, W * 0.7f, scale);
        int lines = 1;
        for (char16_t c : wrapped) lines += c == u'\n';
        const float lineH = Hud_LineHeight(scale), y = H - 40.f * k - lines * lineH;
        Hud_TextCentred16(W * 0.5f + 2.f * k, y + 2.f * k, scale, 0x000000C0u, [&] {
            std::u16string shadow;
            for (char16_t c : wrapped) if (c < 0xFE00) shadow += c;
            return shadow;
        }());
        Hud_TextCentred16(W * 0.5f, y, scale, 0xFFFFFFFFu, wrapped);
        Hud_End();
    }

    // DoneIntro -> Callback_FadedOutInit -> Setup -> cCarInWater::Start(EscapeCar): the kidnappers' car (vehicle 0x15,
    // colour 10) races along the pier from (-188.96, 17.46) at speed 25 for (-325.24, 20.69) with Huang in it; two of
    // them jump out (5: to -308.88, 44.86; 6: to -302.79, -23.65) and it goes over the end into the water
    // (CSS_Ken_A01_Splash: 7 RemoveVehicles, the splash at -341.03, 19.37 and its sound 0x313)
    // DoneIntroMakeSureFaded: to black over 15 frames unless it is already (IsScreenFaded), then DoneIntro
    void doneIntro() {
        if (brightness() != 0) fadeToBlack(0xF, [this] { doneIntroFaded(); });
        else doneIntroFaded();
    }
    void doneIntroFaded() {
        TheSound().pedCommentsActive = true;   // UnloadDrivingSequence: SoundImpl::PedCommentsActive(true)
        g_->seqCamera.active = false;
        // Not ported: Callback_FadedOutInit's vehicle-type preloads, script control flags and resource-loaded
        // callback barrier (the legacy native path proceeds directly to Setup).
        // Callback_FadedOutInit: Huang at the pier's end (-294.74, 31.44) facing 135 degrees, then Setup
        placePlayer(-294.74f, 31.44f, 0.f);
        g_->player.deadStop();
        g_->player.setHeading((int16_t)deg(0x87));
        g_->camera.reset(g_->player.pos, g_->player.heading());
        setup();
    }
    // cCarToSteal (a cScriptProcess at +0x15A8): +0xE8 the alarm has not gone off, +0xE9 the car is still the one to
    // steal, +0xF0 its handle on the car and +0x100 the circle IsPlayerNear sets round it. Its Call()s (the alarm, the
    // car dying) are carToSteal_'s, which its Stop drops.
    ScriptProcess carToSteal_;
    bool carAlarmUnrung_ = false;   // +0xE8
    bool carToStealOn_ = false;     // +0xE9

    // Setup's first car: the car to steal, vehicle 5 at (-281.78, -64.5) facing 100 degrees in colour 4, hotwire class 1
    // (SetHotWireMode(1) on the car at +0x14B8), then cCarToSteal::Start
    void makeCarToSteal() {
        if (car()) return;
        const int32_t at[3] = {fx(-281.78f), fx(-64.5f), 0};
        const int i = g_->spawnCar(5, at, (int16_t)deg(0x64), 4);
        if (i < 0) return;
        g_->cars[i].keep = true;
        g_->cars[i].setHotWireMode(1);   // (easy, whatever the vehicle's own class)
        carUid_ = g_->cars[i].uid;
        carToStealStart(g_->cars[i]);
    }
    // cCarToSteal::Start: both flags up; the alarm going off is AlarmGoneOff, the car dying or being in the water is
    // Cleanup (Entity::WhenDead registers nothing for a car that is dead already)
    // Not ported: Entity::WhenInWater (the port's vehicles have no water state, so a car sunk in the sea cannot reach
    // Cleanup); the Vehicle copy at +0xF0 is the car's uid (carUid_). Entity::WhenDead is polled by the process, as the
    // port's other entity watches are, not queued by the car's death.
    void carToStealStart(Vehicle& v) {
        carAlarmUnrung_ = carToStealOn_ = true;
        v.whenAlarmTriggers(carToSteal_.call([this] { carAlarmGoneOff(); }));
        if (!v.dead()) carToSteal_.when([this] { const Vehicle* c = car(); return c && c->dead(); }, [this] { carToStealCleanup(); });
    }
    void carAlarmGoneOff() { carAlarmUnrung_ = false; }   // cCarToSteal::AlarmGoneOff
    // cCarToSteal::Cleanup: Stop (the alarm and the death watch go), +0xE9 down, Entity::Release on the copy at +0xF0
    // (none: the car is still held by the entity at +0x14B8, the port's keep, so the release reaches no SetRandom)
    void carToStealCleanup() {
        carToSteal_.stop();
        carToStealOn_ = false;
    }
    // cCarToSteal::IsPlayerNear: the circle of radius 80 (0x50000) round the car's position (Area::SetToCircularArea), and
    // Location::Contains(gScriptPlayer, 1.0): sAreaPrimitive::IsInArea on x and y, (scale * radius >> 12) squared
    // against the squared distance, signed 64-bit
    bool carToStealIsPlayerNear() const {
        const Vehicle* c = car();
        if (!c) return false;
        int32_t p[3];
        g_->focus(p);
        const int64_t dx = (int32_t)((uint32_t)p[0] - (uint32_t)c->pos[0]), dy = (int32_t)((uint32_t)p[1] - (uint32_t)c->pos[1]);
        const int64_t r = (int32_t)(((int64_t)0x1000 * 0x50000) >> 12);
        return r * r >= dy * dy + dx * dx;
    }

    // setup: the first car (its car to steal), then cCarInWater::Start(EscapeCar)
    void setup() {
        TheSound().splashActive = true;   // SoundImpl::SetSplashActive(true)
        // Setup's areas: the docks and the streets behind them (+0x1568) lose their car generators, road nodes and
        // ped nodes until GetToKennys; the street at the apartment (+0x1578) its road nodes until GetToKennysComplete
        setCarGensOff(setupArea_, true);
        setRoadNodesOff(setupArea_, true);
        setPedNodesOff(setupArea_, true);
        clearEntities(setupArea_);   // Area::ClearEntities(true, true, false, false, false)
        setRoadNodesOff(apartmentRoads_, true);
        makeCarToSteal();
        // Setup's wanted level: crimes count a twentieth (ScriptPlayer::SetWantedMultiplier(5)), one star at most
        // (ScriptPlayer::SetMaxWantedLevel(1)) and none now (ScriptPlayer::SetWantedLevel(0, false, true, true)).
        // Game::actStructure gives the cap and the multiplier back when the mission is over.
        g_->wanted.setMultiplier(5);
        g_->wanted.setMaxLevel(1);
        g_->wanted.scriptSetLevel(0, false, true, true);
        // Setup's world: the time at 16:18 (0x104CC) with the weather forced to 0 (Failed and Passed release it)
        // Not ported: WorldImpl::ClearExtraColours, SetEmergencyServicesActive(false), SetAmbientTrucksEnabled(false),
        // SetEnableAmbientCriminal(false) and HUDImpl::SetElementStatus(0..2, 0): the port has none of them
        setTime(0x104CC);
        g_->weather.force(*g_, 0);
        // cCarInWater::Begin: FadeOutAndFadeIn(IntroSetup, IntroFinished, 15)
        fadeOutAndFadeIn([this] { carInWater(); }, [this] { splashSequence(); }, 0xF);
    }

    void carInWater() {   // cCarInWater::IntroSetup
        endScene();
        sceneOn_ = true;
        g_->cutscene = g_->scriptCutscene = true;
        g_->player.hidden = true;   // (in the car)
        g_->world.loadAllNow(-260.f, 18.f);
        makeCar(kCarA, 0x15, -188.96f, 17.46f, 0x10E, 0xA);
        makeActor(kAmbusherA1, 1, 3, kCarA, 0);
        makeActor(kAmbusherA2, 1, 3, kCarA, 1);
        makeActor(kAmbusherB2, 1, 3, kCarA, 2);
        if (Vehicle* c = car(kCarA)) c->engineOn = true;   // (its driver is in it)
        driveTo(kCarA, -1332183, 84746, 0x19, 0);   // (qword_479CB8; task flags 0: no avoiding)
        wait(1, [this] { sceneStep(); });
    }
    void splashSequence() {   // IntroFinished: PlaySequence
        Sequence* s = g_->startSequence("CSS_Ken_A01_Splash.seq");
        if (!s) { wait(1, [this] { carInWaterEnd(); }); return; }
        s->restoreComic = true;   // cCarInWater::IntroSetup: SetRestorePDA(.., 0x3A)
        // cCarInWater::IntroFinished: SoundImpl::SetcarEnginesActive(true) (its flag, cAudioManager +0x30A6, is read by
        // nothing, as in startIntro) and cScriptSequenceBase::SetCamWrappers(.., false, false) before the sequence plays.
        // then HUDImpl::SetMissionTitle(0x3B1): the mission's name from the global text
        g_->hudText.setMissionTitle(g_->mainText(0x3B1), 0x3B1);
        s->setCallback(Sequence::kEnded, [this] { wait(1, [this] { carInWaterEnd(); }); });   // SequenceEnd -> End
        s->setCallback(Sequence::kSkipped, [this] {   // cCarInWater::Skipped
            carSkipped_ = true;                       // +0x530
            setBehindPlayer();                        // CameraImpl::SetBehindPlayer(0)
            // IsScreenFaded(true, false): the callback at once; else FadeToBlack(0, SkipFadedOut)
            if (g_->screenFade.fullyFaded()) skipFadedOut();
            else fadeToBlack(0, [this] { skipFadedOut(); });
        });
        // JumpOutOfVehicle and JumpOutOfVehicle2: Ped::SetDive(.., 0x20000000, no entity), the roll out of the moving car
        // on thread 1, then Ped::SetGoTo, which waits for it
        s->setCallback(5, [this] { dive(kAmbusherA2); goTo(kAmbusherA2, -1265172, 183746, false); });
        s->setCallback(6, [this] { dive(kAmbusherB2); goTo(kAmbusherB2, -1240227, -96870, false); });
        s->setCallback(7, [this] {   // RemoveVehicles: FXImpl::CreateExplosion(type 8) and SoundImpl::PlaySFX(0x313)
            const int32_t at[3] = {fx(-341.03f), fx(19.37f), 0}, still[3] = {0, 0, 0};
            g_->addWaterSplash(at, 8, still, -1);
            if (Vehicle* c = car(kCarA)) TheSound().scriptSfx(c->pos, 0x313, 0x7F, 0x384);
        });
    }
    // End: FadeToBlack(15) (the callback at once when the screen is black already), then FadedOutAfterImpact, which
    // is DisplaySinkingCar
    void carInWaterEnd() {
        if (g_->screenFade.fullyFaded()) displaySinkingCar();
        else fadeToBlack(15, [this] { displaySinkingCar(); });
    }
    // SkipFadedOut: HUDImpl::RemoveMissionTitle, then 5 frames (WaitedBeforeDisplaySinkingCar is DisplaySinkingCar)
    void skipFadedOut() {
        g_->hudText.removeMissionTitle();
        wait(5, [this] { displaySinkingCar(); });
    }
    bool carSkipped_ = false;   // cCarInWater +0x530: the sequence was skipped
    void displaySinkingCar() {   // DisplaySinkingCar: DeleteCar, then 30 frames
        endScene();
        wait(0x1E, [this] { introEndFinished(); });
    }
    // IntroEndFinished: Huang at (-339.43, 27.48) on the water (z -7.5), facing 90 degrees, the cutscene over; the
    // screen fades in here only when the sequence was skipped (IsScreenFaded: FadeIn(15, no callback)); Finish is
    // EscapeCar, whose EscapeCarPause comes a frame later
    // Not ported: Entity::SetVisible(false) on the player (the port's Player::hidden also stops the drowning damage
    // and the player's physics, so it cannot stand for it; EscapeCarComplete's SetVisible(true) is the same),
    // HUDImpl::SetElementStatus(0..2, 0) (cMiniHud's health and armour bars: no script-set state in the port) and
    // WorldImpl::SetRandomness (RandSetDeterministic: the port's random numbers have no deterministic mode).
    void introEndFinished() {
        g_->radio.stopPauseStream();   // SoundImpl::EndCutsceneMusic (EscapeCar's again)
        g_->stopSequence();
        placePlayer(-339.43f, 27.48f, -7.5f);
        g_->player.setHeading((int16_t)deg(0x5A));
        g_->player.hidden = false;
        setBehindPlayer();
        g_->world.loadAllNow(-339.43f, 27.48f);
        g_->cutscene = g_->scriptCutscene = false;   // EndCutscene(0, true)
        if (carSkipped_ && g_->screenFade.fullyFaded()) g_->screenFade.in(15);
        TheSound().splashActive = false;   // EscapeCar: SoundImpl::SetSplashActive(false)
        deathWatch_.stop();                // EscapeCar: cScriptProcessBase::Stop
        wait(1, [this] { escapeCarPause(); });
    }
    // CameraImpl::SetBehindPlayer(0): the game's camera, not the sequence's last one
    void setBehindPlayer() {
        g_->seqCamera.active = false;
        g_->camera.reset(g_->player.pos, g_->player.heading());
    }
    // EscapeCarPause: Huang faces 105 degrees and the camera goes behind him if he is alive; the sinking car
    // (ScriptPlayer::SetSinkingCarStart(PlayerSurfaces): the minigame task; on foot, style 0); WaitToFadeIn a frame on
    // Not ported: HUDImpl::DestroySprite, HUDImpl::UnloadSpriteData (the port loads no SS_Intro.bin sprite sheet)
    // Not ported: PDAImpl::SetControl, HUDImpl::SetElementStatus(0..2, 0) (no PDA control switch; no script-set bars)
    // Not ported: HUDImpl::SetPrimaryObjective(0x542) "Survive the kidnapping." (the mission brief entry; no brief)
    // SoundImpl::SetcarEnginesActive(true) sets a flag nothing reads. StartCutscene(false) followed by
    // EndCutscene(0, false) leaves the cutscene off; the port keeps `cutscene` on while the minigame runs, as its HUD
    // is hidden for it.
    void escapeCarPause() {
        if (!g_->player.dead) {   // Entity::IsAlive
            g_->player.setHeading((int16_t)deg(0x69));
            setBehindPlayer();
        }
        g_->cutscene = true;   // (no HUD while the minigame runs)
        g_->widescreen.set(false);   // EscapeCarPause: CameraImpl::StartCutscene(false)
        g_->startSinkingCar(0, [this](bool) { playerSurfaces(); });
        wait(1, [this] { waitToFadeIn(); });
    }
    // WaitToFadeIn: FadeIn(15, no callback) when the screen is black (IsScreenFaded)
    // Not ported: HUDImpl::SetElementStatus(0..2, 0), before and after (cMiniHud's bars have no script-set state here)
    void waitToFadeIn() {
        if (g_->screenFade.fullyFaded()) g_->screenFade.in(15);
    }
    // PlayerSurfaces (the minigame's end, whether he got out or not): the controls stay off (EnableControls(false, true);
    // `cutscene` here), facing 135 degrees; a living player gets 10 frames on CallPlayLeavingCarSequence, a dead one
    // Failed (SetState)
    // Not ported: Entity::Delete of the three entities at +0x14F8, +0x1508 and +0x1518 (nothing ever assigns them: the
    // constructor leaves them invalid), the store to +0x28DC (nothing reads it), HUDImpl::SetElementStatus(0..2, 0) and
    // Entity::SetVisible(false) when dead (see introEndFinished; the death watcher puts him back up at the hospital)
    void playerSurfaces() {
        if (!g_->player.dead) {   // Entity::IsAlive
            g_->player.setHeading((int16_t)deg(0x87));
            wait(0xA, [this] { callPlayLeavingCarSequence(); });
            return;
        }
        g_->player.setHeading((int16_t)deg(0x5A));
        failed();
    }
    // CallPlayLeavingCarSequence: SetState(PlayLeavingCarSequence), which is EscapeCarComplete, if he is still alive
    void callPlayLeavingCarSequence() {
        if (g_->player.dead) return;
        setDefaultCallbacks();   // cScriptProcessBase::SetState
        escapeCarComplete();
    }
    // EscapeCarComplete: a splash (type 8) where Huang comes up, the controls back (EnableControls(true, true),
    // EndCutscene(1, true)), the screen fades in over 15 frames whatever it was; 30 frames on GetToShore
    // Not ported: Entity::SetVisible(true) (see introEndFinished), PDAImpl::CloseMiniGamesAndLoadHud (the minigame's
    // app is closed by SinkingCar itself) and the release of the three entities at +0x14F8..+0x1518 (never assigned)
    void escapeCarComplete() {
        TheSound().splashActive = true;   // SoundImpl::SetSplashActive(true)
        g_->cutscene = g_->scriptCutscene = false;
        g_->restoreCam();   // EndCutscene(1, true): cCamera::RestoreCam over one frame
        g_->widescreen.set(false);
        const int32_t still[3] = {0, 0, 0};
        g_->addWaterSplash(g_->player.pos, 8, still, -1);
        g_->screenFade.in(15);
        wait(0x1E, [this] { getToShorePause(); });
    }
    // GetToShorePause is SetState(GetToShore)
    void getToShorePause() {
        setDefaultCallbacks();
        getToShore();
    }
    // GetToShore: the jetty's circle (-307.74, -40.05, z -6.5, radius 5) is the Location at +0x1530 and its blip the
    // Marker at +0x1540; the safehouse garage at (379.7, 32.17) stays locked (GarageManager::SetSafehouseGarageLock);
    // "Get to shore." while in the water, with its helps. LeftWater when he is out of the water
    // Not ported: HUDImpl::SetElementStatus(0, 1) and, with armour (ScriptPlayer::GetArmour), (1, 1): cMiniHud's bars
    // have no script-set state in the port. A refused lock stops inside ScriptGarages (see scriptgarages.cpp).
    void getToShore() {
        const int32_t shore[3] = {fx(-307.74f), fx(-40.05f), fx(-6.5f)};
        g_->addBlip(shore, 0xFFE000FF, 4, 1);
        const int32_t garage[3] = {1555210, 131768, 0};   // qword_47B910 = (379.7, 32.17)
        g_->scriptGarages.setSafehouseLock(garage, true);
        shoreWatch_.stop();
        shoreWatch_.when([this] { return !g_->player.inWater; }, [this] { leftWater(); });   // WhenOutOfWater
        if (g_->player.inWater) {
            g_->showObjective(text(0x53A));
            inWaterHelpInit();
        }
        // Not ported: ScriptPlayer::SetIgnoredBy(false, false) (the port has no ignored-by flag on the player; the
        // SetIgnoredBy(true, true) of StartCutscene is not ported either)
    }
    bool inShoreCircle() const {   // Location::Contains(player): the circle at +0x1530, radius 5 (0x5000)
        const int32_t shore[3] = {fx(-307.74f), fx(-40.05f), fx(-6.5f)};
        int32_t p[3];
        g_->focus(p);
        const int64_t dx = (int64_t)p[0] - shore[0], dy = (int64_t)p[1] - shore[1];
        return dx * dx + dy * dy <= (int64_t)0x5000 * 0x5000;
    }
    ScriptProcess shoreWatch_;   // the Call()s of GetToShore, LeftWater and BackInWater, which Stop drops
    // LeftWater: out of the water in a vehicle, he waits to be in the water again (BackInWater) or in the circle
    // (OutOfWaterInHalo: PlayLeftWaterSequence); on foot, the current help goes and PlayLeftWaterSequence follows
    void leftWater() {
        shoreWatch_.stop();
        if (inVehicle()) {
            setDefaultCallbacks();   // Stop, then the virtual SetDefaultCallbacks
            shoreWatch_.when([this] { return g_->player.inWater; }, [this] { backInWater(); });   // WhenInWater
            // Entity::WhenEnters(Location): only the step from outside to inside counts
            auto inside = std::make_shared<bool>(inShoreCircle());
            shoreWatch_.when([this, inside] {
                const bool now = inShoreCircle(), entered = now && !*inside;
                *inside = now;
                return entered;
            }, [this] { playLeftWaterSequence(); });   // OutOfWaterInHalo
        } else {
            g_->hudText.deleteCurrentHelp();   // HUDImpl::DeleteCurrentHelp
            playLeftWaterSequence();
        }
    }
    // BackInWater: back to watching for the way out of the water
    void backInWater() {
        shoreWatch_.stop();
        setDefaultCallbacks();
        shoreWatch_.when([this] { return !g_->player.inWater; }, [this] { leftWater(); });   // WhenOutOfWater
    }
    // PlayLeftWaterSequence (SetState): the help process and the help go, the circle and its marker go,
    // StartCutscene(true); a screen that is black or fading first waits (LeftWaterWaitForFade), else the
    // CSS_KEN_A01_LeaveWater sequence (his words as he climbs out) plays: cLeaveWater::Begin deletes the queue;
    // PlayedWaterSequence -> WaitBeforeGetToShoreComplete: 30 frames -> GetToShoreComplete
    // Not ported: HUDImpl::SetElementStatus(2, 0) when the help process's +0xEC is set (element 2 has no handler in
    // HUDImpl::SetElementStatus; only 0 and 1 do something), and cLeaveWater's EndCutscene(0, false), which
    // getToShoreComplete's cutscene flags cover
    void playLeftWaterSequence() {
        shoreWatch_.stop();
        setDefaultCallbacks();
        inWaterHelp_.stop();               // cInWaterHelpText: cScriptProcessBase::Stop
        g_->hudText.clearHelp();           // PlayLeftWaterSequence: HUDImpl::ClearHelp
        g_->removeBlip(4);                 // Location::Delete, Marker::Delete
        g_->cutscene = g_->scriptCutscene = true;
        g_->hudText.deleteQueue();         // StartCutscene: HUDImpl::DeleteQueue (and ClearHelp for the bars case)
        g_->hudText.clearHelp();
        leftWaterWaitForFade();
    }
    // LeftWaterWaitForFade: a frame at a time while the screen is black or fading, then the sequence
    void leftWaterWaitForFade() {
        if (g_->screenFade.fullyFaded() || g_->screenFade.fading()) {
            wait(1, [this] { leftWaterWaitForFade(); });
            return;
        }
        g_->hudText.deleteQueue();         // cLeaveWater::Begin: StartCutscene(true) again, HUDImpl::DeleteQueue
        play("CSS_KEN_A01_LeaveWater.seq", [this] { wait(0x1E, [this] { getToShoreComplete(); }); }, false);
    }
    // GetToShoreComplete: the brief's "Meet with your Uncle Kenny to explain what happened.", the police chase set up
    // (FindACar does that), then FindACar
    void getToShoreComplete() {
        inWaterHelpCleanUp();   // (WaitBeforeGetToShoreComplete: HUDImpl::ClearHelp)
        g_->cutscene = g_->scriptCutscene = false;
        g_->seqCamera.active = false;
        // (SetPrimaryObjective(0x543): the mission brief, not on screen)
        // Not ported: WorldImpl::EnableAmbientBoats(true) (the port has no ambient boats)
        // +0x14E8 (the car's slot) is 0 for the one car Setup makes; +0x28D1 down so FindACar's first objective is the
        // first one
        findCarObjectiveShown_ = false;
        if (!chaseStarted_) policeChaseInit();   // cPoliceChase::Init
        setState(&KenA01::findACar);
    }
    // cKEN_A01::SetDefaultCallbacks, which cScriptProcessBase::SetState runs on every state change (and LeftWater,
    // BackInWater and GetToKennysCheckCar run after their Stop): while the player is alive, PlayerDead
    // (Entity::WhenDead) and PlayerBusted (ScriptPlayer::WhenBusted) are both Failed. Polled here as the player's
    // dead flag and the arrest (Game::arrested).
    ScriptProcess deathWatch_;
    void setDefaultCallbacks() {
        deathWatch_.stop();
        if (g_->player.dead) return;   // Entity::IsValid and IsAlive
        deathWatch_.when([this] { return g_->player.dead; }, [this] { failed(); });     // PlayerDead
        deathWatch_.when([this] { return g_->arrested(); }, [this] { failed(); });      // PlayerBusted
    }
    // Failed: Stop; cPoliceChase::CleanUp; WorldImpl::ReleaseWeather; the shore's marker and circle go; the Setup area
    // at +0x1568 is given back (Area::SetCarGensOff, SetRoadNodesOff and SetPedNodesOff(false), Location::Delete);
    // WorldImpl::MissionFinished(false, ..). The apartment street's road nodes come back with the mission's end.
    void failed() {
        deathWatch_.stop();
        shoreWatch_.stop();
        stateWatch_.stop();
        g_->onHotwire = nullptr;
        chaseCleanUp();
        g_->weather.force(*g_, 8);   // ReleaseWeather: gTimeCycle's forced weather back to 8 (none)
        g_->removeBlip(4);
        releaseSetupArea();
        g_->cutscene = g_->scriptCutscene = false;
        g_->showWinLose(g_->mainText(0x5C), 0x46);   // "MISSION FAILED" (cActStructure::UnloadCurrentMission)
        finish();
    }

    // ---- cPoliceChase: on the way to Kenny's, a getaway car (83, a criminal at the wheel) and two police cars (18) race
    // south past the player and turn east, then go their own way. A script's process: its callbacks (Stop drops them).
    // Not ported: Entity::~Entity's ped handle (the driver stays in the car, nothing else holds it) and
    // Entity::SetTimeSlicing(false) (the port steps every vehicle every frame).
    enum { kChaseCar, kCop1, kCop2, kChaseCars };
    struct ScriptArea {   // Area::SetToRectangularArea(centre, half sizes): sAreaPrimitive::IsInArea looks at x and y
        int32_t cx, cy, hx, hy;
        bool roadsOff = false;   // +0x68 bit 2
        bool carGensOff = false, pedNodesOff = false;   // +0x68 bits 3 and 4
        bool contains(const int32_t p[3]) const {
            const int32_t dx = (int32_t)((uint32_t)p[0] - (uint32_t)cx), dy = (int32_t)((uint32_t)p[1] - (uint32_t)cy);
            return dx >= -hx && dx <= hx && dy >= -hy && dy <= hy;
        }
    };
    static constexpr int32_t kChaseSpeed = 0x78;
    SceneCar chaseCars_[kChaseCars];                                        // +0xE8, the peds at +0x118
    ScriptArea roadsA_{-288440, -414207, 31457, 394465};                    // +0x158 (qword_478CE8, qword_47CFF0)
    ScriptArea roadsB_{189296, -794255, 490679, 27197};                     // +0x168 (qword_47DB80, qword_47B918)
    ScriptArea chaseTrigger_{-492175, -530861, 25887, 59207};               // +0x178 (qword_47A038, qword_47E348)
    ScriptArea chaseTurn_{-273408, -811274, 102277, 82637};                 // +0x188 (qword_47F910, qword_47F5F0)
    // Setup's areas (cKEN_A01 +0x1568 and +0x1578). SetToRectangularArea takes the half sizes' absolute values: the
    // binary has them negative.
    ScriptArea setupArea_{-1790627, -13127, 1436119, 1212231};              // (qword_47ACE0, qword_47CBC8)
    ScriptArea apartmentRoads_{1471918, -205762, 180695, 56545};            // (qword_47B908, qword_47A920)
    ScriptProcess chase_;
    bool chaseStarted_ = false;
    bool chaseOver_ = false;      // +0x198: past the turn

    Vehicle* chaseCar(int which) {   // Entity::IsValid: the car is still there
        if (!chaseCars_[which].uid) return nullptr;
        for (Vehicle& c : g_->cars) if (c.uid == chaseCars_[which].uid) return &c;
        return nullptr;
    }
    // Area::SetRoadNodesOff (sAreaPrimitive::SetRoadNodesOff): every road node in the area, counted
    void setRoadNodesOff(ScriptArea& area, bool off) {
        if (area.roadsOff == off) return;
        area.roadsOff = off;
        for (int i = 0; i < g_->roads.count(); ++i) {
            int32_t at[3];
            g_->roads.pos(i, at);
            if (!area.contains(at)) continue;
            if (off) g_->roads.incOffRef(i);
            else g_->roads.decOffRef(i);
        }
    }
    // sAreaPrimitive::SetCarSpawnersOff and sAreaPrimitive::SetPedNodesOff: nothing when the area is that way already;
    // else its bit, and the world's count for the kind stepped in every sector of the square around the centre
    // (GetCentre) that reaches the area's radius each way (GetXYRadius: the larger half size of a rectangle),
    // the far corner's sector not included. The corners wrap as 32-bit sums.
    void setSectorsOff(const ScriptArea& area, bool& flag, WorldSectors::OffKind kind, bool off) {
        if (flag == off) return;
        flag = off;
        const uint32_t r = (uint32_t)std::max(area.hx, area.hy);
        int lo[2], hi[2];
        WorldSectors::sectorOf((int32_t)((uint32_t)area.cx - r), (int32_t)((uint32_t)area.cy - r), lo[0], lo[1]);
        WorldSectors::sectorOf((int32_t)((uint32_t)area.cx + r), (int32_t)((uint32_t)area.cy + r), hi[0], hi[1]);
        if (off) g_->sectors.incOff(kind, lo, hi);
        else g_->sectors.decOff(kind, lo, hi);
    }
    void setCarGensOff(ScriptArea& area, bool off) {   // Area::SetCarGensOff
        setSectorsOff(area, area.carGensOff, WorldSectors::kCarSpawnersOff, off);
    }
    void setPedNodesOff(ScriptArea& area, bool off) {   // Area::SetPedNodesOff
        setSectorsOff(area, area.pedNodesOff, WorldSectors::kPedNodesOff, off);
    }
    // Area::ClearEntities(vehicles, peds, .., .., ..) with both set: iPosition::ClearEntities goes over the sectors of
    // the area's square and, in each, the vehicles (the sector's list 4) and the peds (list 0);
    // sClearPositionInArea::operator() destroys each one that is inside the area (sAreaPrimitive::IsInArea: a
    // rectangle takes no margin) and does not hold its sector (cEntity +0x38: the player, and the vehicle he is in).
    // Not ported: of iPosition::ClearEntities, the sector's list 5, which the first flag selects with the vehicles (no
    // constructor in the listing puts an entity on it); cEntity::Destroy for an entity a script holds (it leaves the
    // process list and is deleted
    // when the script lets go): the port leaves a script's cars and peds and the multiplayer mod's puppets as they
    // are; the pickups and props of the third and fourth flags, the ped type of iPosition::ClearEntities and
    // sClearVirtualPeds of the fifth, which this mission does not ask for.
    void clearEntities(const ScriptArea& area) {
        if (g_->multiplayerWorld.client()) return;   // (the world's cars and people are the host's)
        for (int i = (int)g_->cars.size() - 1; i >= 0; --i) {
            Vehicle& c = g_->cars[i];
            if (i == g_->playerCar || c.keep || !area.contains(c.pos)) continue;
            g_->peds.discardOccupants(c);   // (its people are on the peds' list and inside the area with it)
            g_->removeCar(i);
        }
        auto& peds = g_->peds.peds;
        for (size_t i = peds.size(); i-- > 0;) {
            const Pedestrians::Ped& p = peds[i];
            if (p.puppet.on || p.script.on || !area.contains(p.body.pos)) continue;
            for (Vehicle& c : g_->cars)
                for (int& user : c.seatUser) if (user == (int)p.uid) user = -1;
            peds.erase(peds.begin() + (long)i);
        }
    }
    // the Setup area given back (Failed and GetToKennys: the three switches off, then Location::Delete, whose
    // sAreaPrimitive destructor does the same three again and finds nothing left to undo)
    void releaseSetupArea() {
        setCarGensOff(setupArea_, false);
        setRoadNodesOff(setupArea_, false);
        setPedNodesOff(setupArea_, false);
    }
    // cEntity's callbacks, polled by the script process as the entity's listener polls them. cAreaCallback: WhenEnters
    // and WhenLeaves note whether it is inside when asked, and only a change from there counts; cVicinityCallback: on x
    // and y, at the radius squared in Q12.
    void whenEnters(int which, const ScriptArea& area, std::function<void()> fn) {
        const Vehicle* c = chaseCar(which);
        if (!c || area.contains(c->pos)) return;
        chase_.when([this, which, &area] { const Vehicle* v = chaseCar(which); return v && area.contains(v->pos); }, std::move(fn));
    }
    void whenLeaves(int which, const ScriptArea& area, std::function<void()> fn) {
        const Vehicle* c = chaseCar(which);
        if (!c || !area.contains(c->pos)) return;
        chase_.when([this, which, &area] { const Vehicle* v = chaseCar(which); return v && !area.contains(v->pos); }, std::move(fn));
    }
    static int64_t vicinity(int32_t radius) {
        return (int64_t)(int32_t)(uint32_t)((uint64_t)((int64_t)radius * radius) >> 12) << 12;
    }
    static int64_t flatDistance(const int32_t a[3], const int32_t b[3]) {
        const int64_t dx = (int32_t)((uint32_t)a[0] - (uint32_t)b[0]), dy = (int32_t)((uint32_t)a[1] - (uint32_t)b[1]);
        return dy * dy + dx * dx;
    }
    void whenDead(int which, std::function<void()> fn) {
        chase_.when([this, which] { const Vehicle* v = chaseCar(which); return v && v->dead(); }, std::move(fn));
    }
    void whenLeavesPlayer(int which, int32_t radius, std::function<void()> fn) {   // WhenLeavesVicinityOf(gScriptPlayer, ..)
        chase_.when([this, which, radius] {
            const Vehicle* v = chaseCar(which);
            if (!v) return false;
            int32_t me[3];
            g_->focus(me);
            return vicinity(radius) < flatDistance(me, v->pos);
        }, std::move(fn));
    }
    // Vehicle::SetGoTo(target, true, sensible, flags, 0x28000, 0x1000); WhenEntersVicinityOf and SetSpeed are the caller's
    void chaseGoTo(int which, const int32_t point[3], bool sensible, uint32_t flags) {
        if (Vehicle* v = chaseCar(which)) v->setToPhysics(true);
        SceneCar& c = chaseCars_[which];
        c.driving = true;
        c.driver.setGoTo(point, flags, true, sensible, 0x28000, 0x1000);
    }
    void chaseGoToCar(int which, uint32_t flags) {   // Vehicle::SetGoTo(SimpleMover(the chase car), true, false, flags, ..)
        if (Vehicle* v = chaseCar(which)) v->setToPhysics(true);
        SceneCar& c = chaseCars_[which];
        c.driving = true;
        c.driver.setGoToEntity(chaseCars_[kChaseCar].uid, flags, true, false, 0x28000, 0x1000);
    }
    void chaseWander(int which) {   // Vehicle::SetWandering(true, 0x21, 0x1000)
        Vehicle* v = chaseCar(which);
        if (!v) return;
        SceneCar& c = chaseCars_[which];
        if (g_->traffic.setWandering(*g_, *v, 0x21, 0x1000, c.speed, c.driver.carState().recovery)) {
            c.driving = false;
            c.driver.clear();
            g_->scriptCarControls.erase(v->uid);
        }
    }
    void chaseRelease(int which) {   // the script's Ped and Vehicle let go
        if (Vehicle* v = chaseCar(which)) {
            if (chaseCars_[which].driving) g_->scriptCarControls.erase(v->uid);
            v->keep = false;
        }
        chaseCars_[which] = SceneCar{};
    }
    void chaseDrive() {   // the cars' goto tasks, once a frame
        for (int i = 0; i < kChaseCars; ++i) {
            SceneCar& c = chaseCars_[i];
            Vehicle* v = chaseCar(i);
            if (!v || !c.driving) continue;
            Vehicle::Controls yoke;
            if (c.driver.process(*g_, *v, c.speed, yoke)) c.driving = false;
            g_->scriptCarControls[v->uid] = yoke;
        }
    }

    void policeChaseInit() {   // Init: its vehicles load (the port's are there), then WaitForTrigger
        chaseStarted_ = true;
        chase_.stop();
        setRoadNodesOff(roadsA_, true);
        setRoadNodesOff(roadsB_, true);
        chase_.when([this] {   // gScriptPlayer.WhenFullyInside(+0x178)
            int32_t p[3];
            g_->focus(p);
            return chaseTrigger_.contains(p);
        }, [this] { policeChaseCreate(); });
    }
    void chaseCreateCar(int which, int info, int pedType) {   // CreateACar
        static const int32_t at[kChaseCars][3] = {{-297943, -396410, 0}, {-277913, -319651, 0}, {-295526, -150159, 0}};   // dword_495B8C
        static const int32_t south[3] = {-289546, -1140285, 0};   // qword_47E750
        chaseCars_[which] = SceneCar{};
        const int j = g_->spawnCar(info, at[which], (int16_t)deg(0xB4));
        if (j < 0) return;
        Vehicle& c = g_->cars[j];
        c.keep = true;
        c.engineOn = true;
        chaseCars_[which].uid = c.uid;
        c.playerDamageOnly = true;   // SetPlayerDamageStatus(1)
        if (!g_->peds.createDriver(*g_, c, pedType, g_->traffic.zoneOrDefault(c.pos[0], c.pos[1], false), 0))
            fprintf(stderr, "cPoliceChase: no ped type %d in pedinfo.bin\n", pedType);
        c.doorsLocked = true;        // SetDoorsLocked(true)
        c.avoidanceFat = 3;          // SetFatForAvoidancePurposes(3)
        c.collisionDamageScale = g_->traffic.drivingProps().collisionDamageScale(6);   // SetCollisionDamageMultiplier(6)
        if (which == kChaseCar) chaseGoTo(which, south, false, 0);
        else if (which == kCop1) { chaseGoToCar(which, 0x20000021); c.siren = true; }   // ActivateRoofLights(true)
        else { chaseGoTo(which, south, true, 0x20000021); c.siren = true; }
        chaseCars_[which].speed = kChaseSpeed;
        launch(c, 60);   // SetVelocity(GetForward() x 60)
    }
    static void launch(Vehicle& c, int unitsPerSecond) {
        for (int k = 0; k < 3; ++k) c.vel[k] = c.fwd[k] * unitsPerSecond;
    }
    void policeChaseCreate() {   // CreateStuff
        chase_.stop();
        chaseOver_ = false;
        chaseCreateCar(kChaseCar, 0x53, 0x13);
        chaseCreateCar(kCop1, 0x12, 0xA);
        chaseCreateCar(kCop2, 0x12, 0xA);
        chaseDefaultCallbacks();
        whenEnters(kChaseCar, chaseTurn_, [this] { chaseTurn(); });
    }
    void chaseDefaultCallbacks() {   // DefaultCallbacks
        if (chaseCar(kChaseCar)) {
            whenDead(kChaseCar, [this] { chaseCarDead(); });
            whenLeavesPlayer(kChaseCar, chaseOver_ ? 0x64000 : 0xAA000, [this] { chaseCarDead(); });
        }
        if (chaseCar(kCop1)) {
            whenDead(kCop1, [this] { chaseCleanUp(); });
            whenLeavesPlayer(kCop1, chaseOver_ ? 0x4B000 : 0x7D000, [this] { copLeft(kCop1, kCop2); });
        }
        if (chaseCar(kCop2)) {
            whenDead(kCop2, [this] { chaseCleanUp(); });
            whenLeavesPlayer(kCop2, chaseOver_ ? 0x4B000 : 0x96000, [this] { copLeft(kCop2, kCop1); });
        }
    }
    void chaseTurn() {   // Turn
        static const int32_t east[3] = {3220561, -855695, 0};   // qword_478CF0
        chase_.stop();
        chaseDefaultCallbacks();
        if (chaseCar(kChaseCar)) {
            chaseCars_[kChaseCar].speed = 0xF;
            chaseGoTo(kChaseCar, east, false, 0);
            whenLeaves(kChaseCar, chaseTurn_, [this] { chaseTurnOver(); });
        }
        if (chaseCar(kCop1)) chaseCars_[kCop1].speed = 6;
        if (chaseCar(kCop2)) {
            whenEnters(kChaseCar, chaseTurn_, [this] { chaseSlowSecondCop(); });
            chaseCars_[kCop2].speed = 0x2D;
        }
    }
    void chaseTurnOver() {   // TurnOver
        static const int32_t east[3] = {3220561, -855695, 0};   // qword_478CF0
        chase_.stop();
        chaseOver_ = true;
        chaseDefaultCallbacks();
        if (chaseCar(kChaseCar)) {
            chaseGoTo(kChaseCar, east, true, 0x20000021);
            chaseCars_[kChaseCar].speed = kChaseSpeed;
            chase_.when([this] {   // WhenEntersVicinityOf(the point, 10)
                const Vehicle* v = chaseCar(kChaseCar);
                return v && vicinity(0xA000) >= flatDistance(east, v->pos);
            }, [this] { chaseCarWander(); });
        }
        if (chaseCar(kCop1)) { chaseGoToCar(kCop1, 0x20000021); chaseCars_[kCop1].speed = kChaseSpeed; }
        if (chaseCar(kCop2)) { chaseGoToCar(kCop2, 0x20000021); chaseCars_[kCop2].speed = kChaseSpeed; }
    }
    void chaseSlowSecondCop() {   // SlowDownSecondCop
        chaseCars_[kCop2].speed = 6;
        chaseGoToCar(kCop2, 0x20000021);
    }
    void chaseCarWander() {   // ChaseCarWander
        chase_.stop();
        chaseWander(kChaseCar);
        chaseDefaultCallbacks();
    }
    void copLeft(int cop, int other) {   // CopOneLeft, CopTwoLeft
        chaseWander(cop);
        chaseRelease(cop);
        if (!chaseCar(other)) chaseCleanUp();
    }
    void chaseCarDead() {   // ChaseCarDead
        chase_.stop();
        for (int cop : {kCop1, kCop2})
            if (Vehicle* v = chaseCar(cop)) {
                v->siren = false;   // ActivateRoofLights(false)
                chaseCars_[cop].speed = 6;
                chaseWander(cop);
            }
        chaseCleanUp();
    }
    void chaseCleanUp() {   // CleanUp
        chaseWander(kChaseCar);
        chaseRelease(kChaseCar);
        chaseWander(kCop1);
        chaseRelease(kCop1);
        chaseWander(kCop2);
        chaseRelease(kCop2);
        setRoadNodesOff(roadsA_, false);
        setRoadNodesOff(roadsB_, false);
        chase_.stop();
    }

    // cScriptProcessBase::SetState for the states from FindACar to GetToKennys: the process's Call()s of the old state
    // are dropped (stateWatch_, and the player's hotwire listener, onHotwire), SetDefaultCallbacks, and the state runs
    ScriptProcess stateWatch_;
    void setState(void (KenA01::*state)()) {
        stateWatch_.stop();
        g_->onHotwire = nullptr;
        setDefaultCallbacks();
        (this->*state)();
    }

    // FindACar: cCarToSteal's car on the street behind the jetty, marked on the radar. Only while the car is still the
    // one to steal (+0xE9), the player is within 80 of it and it is there and alive; else FindACarComplete. The
    // car's marker (+0x14C8) and the objective ("Get a car.", then "Get back in the car." from +0x28D1 up) come when
    // there is no marker; the help process starts once (+0x28D0). Entering a vehicle, or the car dying, is
    // FindACarComplete.
    // Not ported: ScriptPlayer::EnableMoreTextForEasyHotwire (it stores Pda +0x1738, which no code in the listing
    // reads), Entity::WhenInWater of the car (see carToStealStart), and the marker following the car (the port's blip is
    // a point; the car is parked until the player is in it, when FindACarComplete deletes it).
    bool findCarHelpStarted_ = false;    // +0x28D0
    bool findCarObjectiveShown_ = false; // +0x28D1
    bool hotwireFailed_ = false;         // +0x28D2
    void findACar() {
        const Vehicle* c = car();
        if (!(carToStealOn_ && carToStealIsPlayerNear() && c && !c->dead())) {
            setState(&KenA01::findACarComplete);
            return;
        }
        g_->suppressHotwireTimer = true;   // ScriptPlayer::SuppressHotwireTimelimit(true)
        bool marked = false;
        for (const RadarBlip& b : g_->blips) marked |= b.id == 1;
        if (!marked) {
            g_->addBlip(c->pos, 0x4080FFFF, 1, 4);   // HUDImpl::AddBlip(car, 4, 1)
            RadarBlip& mark = g_->blips.back();      // ChangeBlipStyle(marker, 9, 0, 1.0, false): palette 9, colour 9 - 5
            mark.palette = 9;
            mark.markerColour = 4;
            g_->showObjective(text(findCarObjectiveShown_ ? 0x53D : 0x53B));   // "Get back in the car." / "Get a car."
            findCarObjectiveShown_ = true;
        }
        if (!findCarHelpStarted_) {
            findCarHelpInit();
            findCarHelpStarted_ = true;
        }
        stateWatch_.when([this] { return g_->playerCar >= 0; }, [this] { setState(&KenA01::findACarComplete); });   // WhenEntersVehicle
        stateWatch_.when([this] { const Vehicle* v = car(); return v && v->dead(); }, [this] { setState(&KenA01::findACarComplete); });   // WhenDead
    }

    // cKEN_A01::CheckForHotwiring: in the car to steal, with its alarm not gone off, the car still the one to steal and the player
    // within 80 of it, and not after a failed hotwire (+0x28D2): wait for the outcome (WhenSucceedsHotwire,
    // WhenFailsHotwire, WhenExitsVehicle). Any other car, or any other case: on to Kenny's.
    void checkForHotwiring() {
        const Vehicle* c = g_->playerCar >= 0 ? &g_->cars[g_->playerCar] : nullptr;
        if (!c || c->uid != carUid_ || hotwireFailed_ || !carAlarmUnrung_ || !carToStealOn_ || !carToStealIsPlayerNear()) {
            setState(&KenA01::getToKennys);
            return;
        }
        g_->onHotwire = [this](bool success) {
            g_->onHotwire = nullptr;
            if (success) setState(&KenA01::hotwiringComplete);
            else setState(&KenA01::hotwiringFailed);
        };
        stateWatch_.when([this] { return g_->playerCar < 0; }, [this] { setState(&KenA01::hotwiringFailed); });   // WhenExitsVehicle
    }
    void hotwiringComplete() {   // cKEN_A01::HotwiringComplete: the queue cleared, the time limit back, on to Kenny's
        g_->hudText.deleteQueue();
        g_->suppressHotwireTimer = false;   // SuppressHotwireTimelimit(false) (EnableMoreTextForEasyHotwire: see findACar)
        setState(&KenA01::getToKennys);
    }
    void hotwiringFailed() {     // cKEN_A01::HotwiringFailed: the queue cleared, +0x28D2 up, back to FindACar
        g_->hudText.deleteQueue();
        hotwireFailed_ = true;
        setState(&KenA01::findACar);
    }

    const Vehicle* car() const {
        for (const Vehicle& c : g_->cars) if (c.uid == carUid_) return &c;
        return nullptr;
    }

    // cKEN_A01::FindACarComplete: the car's marker, the queue and the help go; in a vehicle CheckForHotwiring, else GetToKennys
    void findACarComplete() {
        g_->removeBlip(1);
        g_->hudText.deleteQueue();
        findCarHelp_.stop();
        g_->hudText.clearHelp();
        setState(inVehicle() ? &KenA01::checkForHotwiring : &KenA01::getToKennys);
    }

    // GetToKennys: the car to steal is no more (cCarToSteal's Stop and +0xE9), the restaurant's chevrons
    // The Setup area at +0x1568 is given back (SetCarGensOff, SetRoadNodesOff and SetPedNodesOff(false),
    // Location::Delete).
    // Not ported: Entity::Release of the copy at +0xF0 (see carToStealCleanup)
    // Not ported: cKEN_A01::SetupEnteredKennysCallback, which the watch at the end only partly is
    void getToKennys() {
        carToSteal_.stop();
        carToStealOn_ = false;
        releaseSetupArea();
        const int32_t kenny[3] = {fx(325.86f), fx(-57.59f), 0};
        g_->addChevron(kenny, 0xFFE000FF, 2, 180, 2, 7, 0);   // CreateChevron(.., 180, two, palette 7, style 0)
        const int32_t restaurant[3] = {0x145DC2, -0x39970, 0};   // qword_47C1B0
        g_->gps.plot(*g_, restaurant, false, 0x545);              // HUDImpl::PlotGPSRoute(restaurant, false, 0x545)
        g_->showObjective(text(0x53E));   // DisplayObjective(0x53E): "Meet Uncle Kenny at his restaurant."
        secondCount_ = 0;                 // GetToKennys: cSecondHelpText::Pause(210)
        secondHelpPause(0xD2);
        // GetToKennysCheckCar: on foot in the chevrons
        when([this, kenny] { return g_->playerCar < 0 && near(kenny, 1.5f); }, [this] { getToKennysComplete(); });
    }

    bool near(const int32_t at[3], float r) const {
        int32_t p[3];
        g_->focus(p);
        const float dx = (p[0] - at[0]) / 4096.f, dy = (p[1] - at[1]) / 4096.f;
        return dx * dx + dy * dy < r * r;
    }

    // GetToKennysComplete -> cCutscene_AtKennys::Begin (StartCutscene) -> LeftVehicle: CameraImpl::FadeToBlack(15,
    // true, false) fades only the second screen, which Android does not draw; the door handler walks him into the
    // restaurant (cDoorHandler::CreateDoor at heading 0, DoMainStuff(enter, true)), then IntroSetup
    void getToKennysComplete() {
        g_->removeBlip(2);
        setRoadNodesOff(apartmentRoads_, false);   // (Area::SetRoadNodesOff(false) of the area at +0x1578)
        g_->gps.clearScripted(true);   // HUDImpl::ClearScriptedGPSRoute(true)
        secondHelp_.stop();
        g_->contextHelp.clearHelp(*g_);
        if (g_->playerCar >= 0) g_->setStop(g_->cars[g_->playerCar], false);
        g_->hudText.deleteQueue();
        g_->cutscene = g_->scriptCutscene = true;
        g_->widescreen.set(true);   // cCutscene_AtKennys::Begin: StartCutscene(true)
        door_.start(*g_, kKennysDoor, 0, DoorHandler::kEnter, [this] { atKennysIntroSetup(); }, true);
    }

    // IntroSetup: the conversation (SCENE_02, WalkOut on its callback 0), the player's orders cleared and the wanted
    // level with them (ScriptPlayer::SetWantedLevel(0, false, true, true))
    void atKennysIntroSetup() {
        g_->hudText.deleteQueue();
        g_->scriptWalk.on = false;   // Ped::ClearAllOrders
        g_->wanted.scriptSetLevel(0, false, true, true);
        Sequence* s = play("CSS_KEN_A01_SCENE_02.seq", [this] { cutsceneAtKennysDoFadeIn(); }, false);
        if (s) s->setCallback(0, [this] { atKennysWalkOut(); });
    }

    // WalkOut: another door in the same place, and he walks out of it from inside (DoMainStuff(leave, true))
    void atKennysWalkOut() {
        door_.start(*g_, kKennysDoor, 0, DoorHandler::kLeave, nullptr, true);
    }

    // CutsceneAtKennysDoFadeIn: the apartment (364.08, 25.02), arrived at within 5 units
    void cutsceneAtKennysDoFadeIn() {
        g_->cutscene = g_->scriptCutscene = false;
        g_->seqCamera.active = false;
        const int32_t home[3] = {fx(364.08f), fx(25.02f), 0};
        g_->addBlip(home, 0xFFE000FF, 3, 1);
        g_->showObjective(text(0x53F));   // "Go to your apartment."
        const int32_t apartment[3] = {0x16C147, 0x19051, 0};   // qword_47A928
        g_->gps.plot(*g_, apartment, false, 0x546);              // HUDImpl::PlotGPSRoute
        goToSafehouse();                  // (CutsceneAtKennysComplete)
    }

    // ParkAtSafehouseComplete: the area, blip and route go, StartCutscene(false); to black over 15 frames unless it
    // is black already, and 60 frames on StartSafehouseCutscene; the player's car is told to stop (Vehicle::SetStop)
    void parkAtSafehouseComplete() {
        g_->removeBlip(3);
        g_->gps.clearScripted(true);   // HUDImpl::ClearScriptedGPSRoute(true)
        if (g_->playerCar >= 0) g_->setStop(g_->cars[g_->playerCar], false);
        g_->hudText.deleteQueue();
        g_->hudText.clearHelp();
        g_->cutscene = g_->scriptCutscene = true;
        g_->widescreen.set(false);   // StartCutscene(false)
        if (brightness() != 0) fadeToBlack(15);
        wait(0x3C, [this] { startSafehouseCutscene(); });
    }

    // StartSafehouseCutscene: cCutscene_AtSafehouse_Sequence::Start (CutsceneAtSafehouseComplete when it is done),
    // and SafehouseDoor 32 frames on
    void startSafehouseCutscene() {
        safehouseSetup();
        wait(0x20, [this] { safehouseDoor(); });
    }

    static constexpr int32_t kGarage[3] = {0x179A14, 0x16DC2, 0};   // qword_479CC0: (377.63, 22.86)
    int garage_ = -1;                // cCutscene_AtSafehouse_Sequence +0x578 (Garage)
    bool garageOpened_ = false;      // +0x584

    // Start (the apartment's building in its unbought state: group 13 to 0) -> Setup: StartCutscene, the garage
    // nearest the apartment, the player on foot put at (360.00, 25.07), the wanted level cleared, the tour's
    // callbacks; PlayTheSequence fades in at once if the screen is black
    void safehouseSetup() {
        if (g_->scriptSwaps.has(13, 1)) g_->world.swaps().setState(13, 0);   // WorldImpl::SetSwapState(13, 0)
        g_->hudText.deleteQueue();   // cCutscene_AtSafehouse_Sequence::Setup
        garage_ = g_->garages.closest(kGarage);
        garageOpened_ = false;
        if (g_->playerCar < 0) placePlayer(360.f, 25.07f, 0.f);   // qword_47D3A0
        g_->wanted.scriptSetLevel(0, false, true, true);
        g_->radio.enableRadio(false);   // SoundImpl::EnableRadio(false)
        Sequence* s = play("CSS_Ken_A01_Safehouse.seq", [this] { safehouseTidyUp(); }, false);
        if (brightness() == 0) fadeIn(0);
        if (!s) return;
        auto click = [] { TheSound().playResident(0x22E, 0x7F); };   // SoundImpl::PlaySimpleSFX(0x22E, 0x7F, 2, ..)
        s->setCallback(0, click);   // Callback_TextLoad
        s->setCallback(1, click);   // Callback_TextSave
        s->setCallback(2, [this, click] {   // Callback_TextRadar: the garage's blip (sprite 0x74, drawn as a dot)
            click();
            g_->addBlip(kGarage, 0x30D010FF, 4);   // AddBlip(.., 4, short range), ChangeBlipStyle(.., 11, 1), SetBlipSprite(0x74)
            for (RadarBlip& b : g_->blips)
                if (b.id == 4) { b.palette = 11; b.sprite = 0x74; b.longRange = false; }
        });
        s->setCallback(3, click);   // Callback_TextSafehouse
        s->setCallback(4, [this, click] {   // Callback_TextGarage: it is bought, and opens
            click();
            g_->garages.open(garage_);
            garageOpened_ = true;
        });
        s->setCallback(5, click);   // Callback_TextGarage2
        s->setCallback(6, [this] { g_->hudText.deleteQueue(); });   // Callback_TidyUp: HUDImpl::DeleteQueue
    }

    // TidyUpEndOfSafehouse (the sequence's end or skip): the queue cleared, the garage shuts again if it was opened,
    // the blip goes, EndCutscene, then CutsceneAtSafehouseComplete: 60 frames on, Passed
    void safehouseTidyUp() {
        g_->hudText.deleteQueue();
        if (garageOpened_) g_->garages.close(garage_);
        g_->removeBlip(4);
        // WorldImpl::PurchaseSafehouse((377.63, 22.86), true): the first safehouse, free (cSafehouseManager::Purchase)
        // Always complete cutscene cleanup even if safehouse 0 was already owned or tables are absent, so control returns to the player.
        g_->safehouses.purchase(*g_, 0, true);
        // the apartment's building (group 13) bought: WorldImpl::SetSwapState(13, 1), its entry's state too
        if (g_->scriptSwaps.has(13, 1)) g_->scriptSwaps.set(*g_, 13, 1);
        g_->cutscene = g_->scriptCutscene = false;
        g_->widescreen.set(false);   // EndCutscene
        g_->radio.enableRadio(true);   // SoundImpl::EnableRadio(true)
        g_->seqCamera.active = false;
        wait(0x3C, [this] { passed(); });
    }

    // SafehouseDoor: the safehouses are enabled again and the garage gets its chevrons (CreateChevron at
    // -270 degrees, four, palette 11 (green), style 2: not on the radar; Marker::SetRadius(3))
    void safehouseDoor() {
        g_->safehouses.disable(*g_, false);
        g_->safehouses.setOnMission(*g_,false);
        g_->addChevron(kGarage, 0x40C040FF, 5, -270, 1, 11, 2, 0x3000);
    }

    // Passed: Stop; the police chase cleaned up; the weather released; the markers go (the safehouse's chevrons); then
    // WorldImpl::MissionFinished
    // Not ported: SetAmbientTrucksEnabled(true) and SetEnableAmbientCriminal(true) (the port's Setup does not turn them off)
    void passed() {
        deathWatch_.stop();
        stateWatch_.stop();
        g_->onHotwire = nullptr;
        chaseCleanUp();
        g_->weather.force(*g_, 8);   // ReleaseWeather
        g_->removeBlip(5);
        g_->saveGame.setMissionPassed(SaveGame::kKenA01, SaveGame::kPassed, g_->stats.data());   // (cActStructure::PassMission)
        g_->scriptSwaps.missionPassed(*g_, SaveGame::kKenA01Id);                // (DoLevelLocks)
        // (UnloadCurrentMission, after PassMission: ScriptPlayer::SetWantedLevel(0, false, true, true), a passed
        // mission leaves the player unwanted)
        g_->wanted.scriptSetLevel(0, false, true, true);
        g_->cutscene = g_->scriptCutscene = false;
        g_->seqCamera.active = false;
        g_->showWinLose(g_->mainText(0x5D), 0x5A);   // "MISSION PASSED" (UnloadCurrentMission, no reward to show)
        finish();
    }
};
}

std::unique_ptr<Mission> KenA02_Create();   // kena02.cpp ("Pursuit Farce", the dojo melee tutorial)

std::unique_ptr<Mission> Mission_Create(const std::string& name) {
    if (name == "kena01") return std::make_unique<KenA01>();
    if (name == "kena02") return KenA02_Create();
    for (const MissionFile& file : Mission_Files())
        if (name == file.name) return file.create();
    return nullptr;
}

void Mission_KenA01Enter(Mission& mission, Game& game, KenA01Entry entry) {
    KenA01* m = dynamic_cast<KenA01*>(&mission);
    if (!m) return;
    m->g_ = &game;
    switch (entry) {
        case KenA01Entry::PlayerSurfaces: m->playerSurfaces(); break;
        case KenA01Entry::GetToShore: m->getToShore(); break;
        case KenA01Entry::FindACar:
            if (!game.cars.empty()) {
                m->carUid_ = game.cars[0].uid;
                m->carToStealStart(game.cars[0]);
            }
            m->setState(&KenA01::findACar);
            break;
        case KenA01Entry::PortIntroEnd: m->portIntroSequenceEnd(); break;
        case KenA01Entry::PortIntroEndSkipped: m->portIntroSequenceEndSkipped(); break;
        case KenA01Entry::LandingEnd: m->landingSkipped_ = false; m->landingEnd(); break;
        case KenA01Entry::LandingEndSkipped: m->landingSkipped_ = true; m->landingEnd(); break;
        case KenA01Entry::Setup: m->setup(); break;
    }
}
