// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// kena02::cKEN_A02, "Pursuit Farce": in Kenny's dojo Ling teaches the player to punch, kick and shoot a dummy; she leads
// him to a pistol in a dumpster and to the restaurant, where she is shot. He goes after the men who did it, over the
// ground and on the roof, before they have beaten the restaurant's owner to death. Its people are in
// script/kena02_people.h, its cutscenes in script/kena02_scenes.h.
//
// Not ported: cContextHelp::SuppressContextHelp (no other hints to hold back)
// Not ported: ScriptPlayer::SetHotWiringSurpressed (the port has no such state)
// Not ported: WorldImpl::SetEmergencyServicesActive and WorldImpl::SetAmbientAccidentEnabled (nor these)
#include "actstructure.h"
#include "game.h"
#include "mission.h"
#include "script/covermanager.h"
#include "script/kena02_people.h"
#include "script/kena02_scenes.h"
#include <algorithm>
#include <memory>

namespace kena02 {
namespace {

constexpr int kPistol = 5, kPistolSlot = 2, kPistolPickup = 7;
constexpr int32_t kDojo[3] = {0x15E03D, -0x6043D, 0}, kDojoHalf[3] = {0xA2CD, -0xB39A, 0};
constexpr int32_t kDummyAt[3] = {0x156CF5, -0x5EEE1, 0}, kDojoBlip[3] = {0x15D47A, -0x5BFD7, 0};
constexpr int32_t kMark[3] = {0x15B6E1, -0x6675C, 0}, kPistolAt[3] = {0x15B999, -0x631C2, 0};
constexpr int32_t kDumpster[3] = {0x188A66, -0x56B5C, 0}, kRestaurant[3] = {0x1D1199, -0x38DC2, 0};
constexpr int32_t kLookout[3] = {0x1DA947, -0x6923D, 0}, kOwner[3] = {0x1D69C2, -0x42AE1, 0xC000};

class PickupHandle {   // Pickup: a script's hold on one
public:
    ~PickupHandle() { release(); }
    void create(Game& g, const int32_t at[3], int amount, int lifetime) {   // WorldImpl::CreatePickup
        release();
        g_ = &g;
        ref_ = script::World(g).CreatePickup(kPistolPickup, at, amount, lifetime);
        if (Pickups::Pickup* p = get()) ++p->hidden;
    }
    Pickups::Pickup* get() const { return g_ ? g_->pickups.find(ref_.uid) : nullptr; }
    script::EntityRef ref() const { return ref_; }
    bool collected() const { const auto* p = get(); return !p || (p->state != 0 && p->state != 3); }
    bool opened() const {   // a dumpster with its lid up
        const auto* p = get();
        if (!p) return false;
        for (const auto& d : g_->pickups.dumpsterProps()) if (d.key == p->prop && d.prop.prop == 0x50) return true;
        return p->state == 3;
    }
    void release() {
        if (Pickups::Pickup* p = get()) { if (p->hidden) --p->hidden; p->scriptOwned = false; }
        ref_ = {};
    }
private:
    Game* g_ = nullptr;
    script::EntityRef ref_;
};

class KenA02 : public Mission, private Actor {
public:
    ~KenA02() override;
    int id() const override { return 0x3B2; }
    void start(Game& game) override;
    bool testScene(const std::string& scene) override { scene_ = scene; return scene == "dojo" || scene == "restaurant"; }
    using Mission::tick;
protected:
    void onFrame(Game& game) override;
private:
    using State = void (KenA02::*)();
    using Actor::player;
    using Actor::wait;
    void to(State state) { setState([this, state] { (this->*state)(); }); }   // SetState
    CallBack goes(State state) { return process().call([this, state] { to(state); }); }
    void setDefaultCallbacks() override;
    script::HUDImpl hud() const { return script::HUD(*g_); }
    bool inDojo() const { return dojo_.Contains(*g_, player()); }
    bool onRoof() const { int32_t me[3]; playerPos(me); return me[2] > 0x9000; }
    int slot() const { return g_->playerWeapons.cur; }
    int ammo() const { const Weapon* w = g_->playerWeapons.inSlot(kPistolSlot); return w ? w->ammoCount() : 0; }
    void pistol(int rounds) { g_->playerWeapons.removeSlot(kPistolSlot); g_->giveWeapon(kPistol, rounds, false); }
    void keepWeapon(bool on) { g_->playerWeapons.noSwitchPrimary = g_->playerWeapons.noSwitchSecondary = on; }   // LockWeaponChangingOnPickup
    void controls(bool on) { g_->cutscene = g_->scriptCutscene = !on; }   // ScriptPlayer::EnableControls
    void help(int id, State next, int button = -1);
    bool timeUp();
    void count(script::PlayerHit how, int enough, State next, State again, State left);
    void leftDojo(State back, bool closes);
    void comeBack(State then) { script::WhenEntersVicinityOf(*g_, player(), kMark, 0xA000, goes(then)); }
    void isBack(State goBack, State then, bool blip) {   // the Player back ... states
        if (!inDojo()) { to(goBack); return; }
        stop();
        teacher_.deleteBlip();
        if (blip) dummy_.giveBlip();
        dummy_.open();
        to(then);
    }
    void afterHelp(State then);

    void setUpMission(); void doWeaponIntro(); void setUpCombatTutorial(); void setUpPunching();
    void waitUsingFists(); void backUsingFists(); void countPunches(); void countRoundhouse(); void countFlyKicks();
    void flyKicksDone(); void backFlyKicking(); void startPistolCutscene(); void setUpScene(); void setUpPistolCollecting();
    void collectPistol(); void showWeaponSwitchHelp(); void waitSwitchedWeapons();
    void showShootingHelp(); void countShots(); void shotDummy();
    void faceTeacher() { int32_t at[3]; if (teacher_.ped().GetPosition(at)) flirt_.turnPlayerTo(at); }
    void makePistol() { pistol_.create(*g_, kPistolAt, -1, 0); }
    void backSwitching() {   // cKEN_A02::PlayerBackWeaponSwitching
        if (inDojo() || !teacher_.attacked()) isBack(&KenA02::backToSwitching, &KenA02::showWeaponSwitchHelp, false);
    }
    void getToOwner() { script::WhenEntersVicinityOf(*g_, player(), kOwner, 0x7000, goes(&KenA02::gotToOwner)); }   // cKEN_A02::GetToOwner
    void waitToFail() { stop(); wait(40, [this] { missionFail(); }); }          // cKEN_A02::WaitBeforeFail
    void missionFail() { teacher_.remove(); to(&KenA02::failed); }              // cKEN_A02::SetStateMissionFailed
    void passed() { resetWorldDefaults(); missionPassed(*g_); }                 // cKEN_A02::Passed
    void showUnarmedHelp() { limit_ = frame() + 60; help(1333, &KenA02::waitUsingFists, TouchPad::kPause); }
    void getBackToFists() { comeBack(&KenA02::backUsingFists); }
    void showPunchingHelp() { help(1327, &KenA02::countPunches, TouchPad::kWeapon); }
    void leftPunching() { leftDojo(&KenA02::goBackToPunching, false); }
    void goBackToPunching() { comeBack(&KenA02::backPunching); }
    void backPunching() { isBack(&KenA02::goBackToPunching, &KenA02::showPunchingHelp, true); }
    void beforeRoundhouse() { afterHelp(&KenA02::showRoundhouseHelp); }
    void showRoundhouseHelp() { help(1329, &KenA02::countRoundhouse, TouchPad::kWeapon); }
    void leftRoundhouse() { leftDojo(&KenA02::goBackToRoundhouse, false); }
    void goBackToRoundhouse() { comeBack(&KenA02::backRoundhousing); }
    void backRoundhousing() { isBack(&KenA02::goBackToRoundhouse, &KenA02::showRoundhouseHelp, true); }
    void beforeFlyKick() { afterHelp(&KenA02::showFlyKickHelp); }
    void showFlyKickHelp() { help(1330, &KenA02::countFlyKicks, TouchPad::kBrake); }
    void leftFlyKicks() { leftDojo(&KenA02::goBackToFlyKicks, false); }
    void goBackToFlyKicks() { comeBack(&KenA02::backFlyKicking); }
    void waitPistolCutscene() { wait(60, [this] { to(&KenA02::startPistolCutscene); }); }
    void backToSwitching() { comeBack(&KenA02::backSwitching); }
    void leftShooting() { leftDojo(&KenA02::goBackToShooting, true); }
    void goBackToShooting() { comeBack(&KenA02::backShooting); }
    void backShooting() { isBack(&KenA02::goBackToShooting, &KenA02::showShootingHelp, true); }
    void fadeOutForTripSkip(); void tripSkipTriggered();
    void doWeaponOutro(); void releaseDojo(); void makeDumpster(); void closeToDumpster(); void dumpsterCutOver();
    void collectDumpsterGun(); void dumpsterOpened(); void collectedDumpsterGun(); void getToRestaurant();
    void gotToRestaurant(); void spotLookout(); void inGroundTrigger(); void getToGroundCover(); void getToRoofTrigger();
    void killRoofThugs(); void finishOffAll(); void allDead(); void gotToOwner(); void ownerRunningOff();
    void teacherHurtDuring(); void teacherHurtAfter(); void ownerDead();
    void resetWorldDefaults(); void failed();
    bool groundThugsDead() const { return !thugs_[0].blipped() && !thugs_[1].blipped() && !lookout_.ped().IsValid(); }
    static uint32_t frame() { return gEventManager().frameCounter; }

    script::Area ground_, groundCover_, roof_, dojo_, wantedLow_, streets_, back_, cars_, pickups_;   // +0xF8, +0x108, +0x118, +0x138, +0x148, +0x158, +0x188, +0x168, +0xE8
    bool waited_ = false, ownerPhase_ = false, ownerDead_ = false;   // +0x618, +0x61B, +0x61C
    bool teacherHurt_ = false, prompted_ = false, wantedIsLow_ = false;   // +0x61E, +0x61F, +0x620
    bool walkedToMark_ = false, canPass_ = false, told_ = false;     // +0x621, +0x622, bHelpDisplayed
    int count_ = 0;                          // +0x5FCC
    uint32_t limit_ = 0;                     // +0x5FD4
    // +0x198 and +0x318, +0x498, +0x18D0, +0x1B30, +0x1DC8, +0x1EB0, +0x1FF0, +0x2118, +0x2200
    GroundThug thugs_[2]; RoofThug roofThug_; Dummy dummy_; Teacher teacher_; DumpHelp dumpHelp_; LookOut lookout_;
    Owner owner_; PromptTimer promptTimer_; ForceCam camera_;
    // +0x628, +0x2350, +0xAA0, +0x26C0, +0xE40, +0x1190, +0x1528
    Intro intro_; WeaponIntro weaponIntro_; Flirt flirt_; WeaponOutro weaponOutro_; DumpsterScene dumpsterScene_;
    LingShot lingShot_; Outro outro_;
    script::CoverManager groundCovers_, roofCovers_;   // +0x2B78, +0x4590
    PickupHandle dumpster_, pistol_;         // +0x5FA8, +0x5FB8
    script::Marker dumpsterBlip_, restaurantBlip_, dojoBlip_, pistolBlip_;   // +0x5FD8, +0x5FF0, +0x6008, +0x6020
    script::Ped ling_;                       // +0x6048
    script::VehicleType ambulance_;          // +0x6064
    std::string scene_;                      // PC extra: testScene
};

KenA02::~KenA02() {
    if (!g_) return;
    camera_.end(*g_);
    intro_.cancel(*g_); weaponIntro_.cancel(*g_); flirt_.cancel(*g_); weaponOutro_.cancel(*g_);
    dumpsterScene_.cancel(*g_); lingShot_.cancel(*g_); outro_.cancel(*g_);
}

void KenA02::start(Game& game) {   // cKEN_A02::Init, cKEN_A02::ShowIntro
    g_ = &game;
    loadText(game.dataDir, "KEN_A02");
    clearHud(game);
    const auto area = [&](script::Area& a, int32_t x, int32_t y, int32_t w, int32_t h) {
        const int32_t centre[3] = {x, y, 0}, half[3] = {w, h, 0};
        a.SetToRectangularArea(game, centre, half);
    };
    area(ground_, 0x1C3DC2, -0x68EE1, 0x7148, 0x530A);
    area(roof_, 0x1C7DEB, -0x4671E, 0x41EB, 0x988F);
    area(groundCover_, 0x1C5B47, -0x551D6, 0xD6F6, 0x4D5C);
    dojo_.SetToRectangularArea(game, kDojo, kDojoHalf);
    area(wantedLow_, 0x1C1FD6, -0x59D70, 0x1DE8F, 0x1DFAE);
    area(streets_, 0x1C135C, -0x65F85, 0x30CA4, 0x3A4CC);
    static constexpr int32_t kTripSkip[3] = {1870397, -231751, 0};
    game.tripSkip.add(kTripSkip, 90);
    game.wanted.setMaxLevel(0);
    script::World(game).SetAmbientCopPercentageMultiplier(0);
    ambulance_.Load(game, 8);
    wait(1, [this] {
        stop();
        if (scene_ == "dojo") {   // PC extra (testScene): in the street by the dojo
            script::ScriptPlayer{*g_}.WarpToPosition(kMark);
            g_->world.loadAllNow(kMark[0] / 4096.f, kMark[1] / 4096.f);
            to(&KenA02::setUpMission);
            return;
        }
        if (scene_ == "restaurant") {   // PC extra (testScene): as Ling is shot
            g_->tripSkip.setCurrent(0);
            to(&KenA02::tripSkipTriggered);
            return;
        }
        intro_.done = [this] { to(&KenA02::setUpMission); };
        intro_.begin(*g_);
    });
}

void KenA02::onFrame(Game& game) {
    Actor::tick(game);
    intro_.tick(game); weaponIntro_.tick(game); flirt_.tick(game); weaponOutro_.tick(game);
    dumpsterScene_.tick(game); lingShot_.tick(game); outro_.tick(game);
    dummy_.tick(game); teacher_.tick(game); dumpHelp_.tick(game); promptTimer_.tick(game);
    groundCovers_.tick(game); roofCovers_.tick(game);
    lookout_.tick(game); thugs_[0].tick(game); thugs_[1].tick(game); roofThug_.tick(game); owner_.tick(game);
    camera_.tick(game);
}

void KenA02::setDefaultCallbacks() {   // cKEN_A02::SetDefaultCallbacks
    if (!g_->player.dead) listen([this] { return g_->player.dead; }, [this] { to(&KenA02::failed); });
    listen([this] { return g_->arrested(); }, [this] { to(&KenA02::failed); });
    if (ownerPhase_) script::WhenLeavesVicinityOf(*g_, player(), kOwner, 0x3C000, process().call([this] { ownerDead(); }));
    teacher_.onFled = process().callback([this] { teacherHurtDuring(); });
    teacher_.onAttackedAfter = teacher_.onDead = process().callback([this] { teacherHurtAfter(); });
    if (owner_.ped().IsAlive()) owner_.ped().WhenDead(process().call([this] { ownerDead(); }));
    if (wantedIsLow_)
        script::WhenLeaves(*g_, player(), wantedLow_, process().call([this] {   // cKEN_A02::SetWantedLevelNormal
            script::ScriptPlayer{*g_}.SetWantedMultiplier(100);
            wantedIsLow_ = false;
        }));
    else
        script::WhenEnters(*g_, player(), wantedLow_, process().call([this] {   // cKEN_A02::SetWantedLevelLow
            script::ScriptPlayer{*g_}.SetWantedMultiplier(15);
            wantedIsLow_ = true;
        }));
}

// ---- the dojo

void KenA02::setUpMission() {   // cKEN_A02::SetUpMission, cKEN_A02::GetToDojo
    waited_ = ownerPhase_ = ownerDead_ = teacherHurt_ = prompted_ = wantedIsLow_ = walkedToMark_ = canPass_ = false;
    dojo_.ClearEntities(true, true, true);
    hud().SetPrimaryObjective(1346);
    // (its way to FadeOutForTripSkip from here is never taken: it has just cleared the flag it asks)
    hud().DisplayObjective(1352);
    dummy_.make(*g_, kDummyAt, 100);
    dummy_.initialProofs();
    dojoBlip_ = hud().AddBlip(kDojoBlip, script::kMarker3D, script::kLongRange);
    setState([this] {
        script::WhenEntersVicinityOf(*g_, player(), kDojoBlip, 0x4000, process().call([this] {   // cKEN_A02::PlayerAtDojo
            dojoBlip_.Delete();
            to(&KenA02::doWeaponIntro);
        }));
        g_->tripSkip.setCallback(goes(&KenA02::fadeOutForTripSkip));
    });
}

void KenA02::fadeOutForTripSkip() {   // cKEN_A02::FadeOutForTripSkip
    const auto camera = script::GetCamera(*g_);
    if (camera.IsScreenFaded(true, false)) tripSkipTriggered();
    else camera.FadeToBlack(15, process().call([this] { tripSkipTriggered(); }), true, true);
}

void KenA02::tripSkipTriggered() {   // cKEN_A02::TripSkipTriggered: outside the restaurant, with the dumpster's pistol
    static constexpr int32_t kAt[3] = {1916108, -236707, 0};
    dummy_.cleanup();
    dojoBlip_.Delete();
    g_->tripSkip.restore(*g_);
    script::ScriptPlayer{*g_}.WarpToPosition(kAt);
    g_->player.setHeading((int16_t)(0x10E * 0xB6));
    const Weapon* gun = g_->playerWeapons.inSlot(kPistolSlot);
    if (!gun || gun->type != kPistol || gun->ammoCount() <= 0x21) pistol(17);
    to(&KenA02::gotToRestaurant);
}

void KenA02::doWeaponIntro() {   // cKEN_A02::DoWeaponIntro, cKEN_A02::SetForceCam
    teacher_.make(*g_);
    weaponIntro_.setCamera = [this] { camera_.set(*g_, kDojo, kDojoHalf, kDummyAt, 0x5000); };
    weaponIntro_.done = [this] { to(&KenA02::setUpCombatTutorial); };
    weaponIntro_.begin(*g_, teacher_.ped());
}

void KenA02::setUpCombatTutorial() {   // cKEN_A02::SetUpCombatTutorial
    static constexpr int32_t kBack[3] = {0x137D84, -0x68E51, 0}, kBackHalf[3] = {0xCCB8, -0x38C66, 0};
    hud().SetPrimaryObjective(1347);
    back_.SetToRectangularArea(*g_, kBack, kBackHalf);
    back_.ClearEntities(false, true);
    back_.SetPedNodesOff(true); back_.SetRoadNodesOff(true);
    dojo_.ClearEntities(true, false);
    teacher_.monitorPosition();
    dummy_.open();
    to(slot() == 0 ? &KenA02::setUpPunching : &KenA02::showUnarmedHelp);
}

void KenA02::help(int id, State next, int button) {   // the Show...Help states
    clearHud(*g_);
    missionHelp(*g_, id, 0);
    if (button >= 0) g_->flashButton(button, 7);   // cIPhonePad::FlashButton
    waited_ = canPass_ = false;
    to(next);
}

bool KenA02::timeUp() {   // a help stays for a while before what it asks for is looked at
    if (waited_) return true;
    if (frame() > limit_) waited_ = true;
    return false;
}

void KenA02::leftDojo(State back, bool closes) {   // the Player left ... callbacks
    if (teacher_.attacked()) return;
    stop();
    clearHud(*g_);
    hud().DisplayObjective(1374);
    dummy_.deleteBlip();
    if (closes) dummy_.close();
    teacher_.blip();
    to(back);
}

void KenA02::afterHelp(State then) {   // cKEN_A02::WaitBeforeRoundhouseText, cKEN_A02::WaitBeforeFlyKickHelp
    clearHud(*g_);
    count_ = 0;
    wait(30, [this, then] { to(then); });
}

void KenA02::count(script::PlayerHit how, int enough, State next, State again, State left) {
    script::WhenPlayerHitsObject(*g_, how, process().call([this, enough, next] {
        if (dummy_.hitByPlayer() && ++count_ >= enough && canPass_) to(next);
    }));
    if (inDojo()) script::WhenLeaves(*g_, player(), dojo_, process().call([this, left] { (this->*left)(); }));
    if (!canPass_) wait(150, [this, enough, next, again] {
        canPass_ = true;
        to(count_ >= enough ? next : again);
    });
}

void KenA02::waitUsingFists() {   // cKEN_A02::WaitUntilPlayerUsingFists
    if (teacher_.attacked()) return;
    if (!inDojo()) { leftDojo(&KenA02::getBackToFists, false); return; }
    if (!timeUp() || slot() != 0) { wait(10, [this] { waitUsingFists(); }); return; }
    stop();
    clearHud(*g_);
    wait(30, [this] { to(&KenA02::setUpPunching); });
}

void KenA02::backUsingFists() {   // cKEN_A02::PlayerBackUsingFists
    if (!inDojo()) { to(&KenA02::getBackToFists); return; }
    if (slot() == 0) { to(&KenA02::setUpPunching); return; }
    stop();
    teacher_.deleteBlip();
    to(&KenA02::showUnarmedHelp);
}

void KenA02::setUpPunching() {   // cKEN_A02::SetUpPunching
    count_ = 0;
    dummy_.giveBlip();
    dummy_.open();
    to(&KenA02::showPunchingHelp);
}

void KenA02::countPunches() {   // cKEN_A02::CountPunches, PlayerHasPunched and PunchesCanBePassed
    if (!teacher_.attacked()) count(script::kPunch, 8, &KenA02::beforeRoundhouse, &KenA02::countPunches, &KenA02::leftPunching);
}

void KenA02::countRoundhouse() {   // cKEN_A02::CountRoundhouse, PlayerDoneRoundhouse and RoundhouseCanBePassed
    count(script::kRoundhouse, 6, &KenA02::beforeFlyKick, &KenA02::countRoundhouse, &KenA02::leftRoundhouse);
}

void KenA02::countFlyKicks() {   // cKEN_A02::CountFlyKicks, PlayerDoneFlyingKick and FlyKicksCanBePassed
    g_->controllerInstructions.activate(ControllerInstructions::FlyingKick, 5.f, OS_TimeAccurate());
    if (!teacher_.attacked()) script::WhenPlayerHitsObject(*g_, script::kKick, process().call([this] {
        if (dummy_.hitByPlayer() && ++count_ >= 5 && canPass_ && !teacher_.attacked()) {
            teacher_.ped().SetPlayAnim(0x112, 0xF6, false);
            flyKicksDone();
        }
    }));
    if (!canPass_) wait(150, [this] {
        canPass_ = true;
        if (count_ >= 5 && !teacher_.attacked()) flyKicksDone();
        else to(&KenA02::countFlyKicks);
    });
    script::WhenLeaves(*g_, player(), dojo_, process().call([this] { leftFlyKicks(); }));
}

void KenA02::flyKicksDone() {
    clearHud(*g_);
    dummy_.deleteBlip();
    dummy_.close();
    to(&KenA02::waitPistolCutscene);
}

void KenA02::backFlyKicking() {   // cKEN_A02::PlayerBackFlykicking
    if (inDojo() && count_ >= 5 && canPass_) {
        clearHud(*g_);
        teacher_.deleteBlip();
        to(&KenA02::waitPistolCutscene);
    } else isBack(&KenA02::goBackToFlyKicks, &KenA02::showFlyKickHelp, true);
}

void KenA02::startPistolCutscene() {   // cKEN_A02::StartPistolCutscene
    if (!inDojo()) { to(&KenA02::leftFlyKicks); return; }
    if (teacher_.attacked()) return;
    dummy_.deleteBlip();
    dummy_.close();
    camera_.setZoom(false);
    controls(false);
    flirt_.setup = [this] { setUpScene(); };
    flirt_.faceLing = [this] {   // cKEN_A02::MakePlayerFaceLing
        if (walkedToMark_) faceTeacher();
    };
    flirt_.makePistol = [this] { makePistol(); };
    flirt_.done = [this] { to(&KenA02::setUpPistolCollecting); };
    flirt_.begin(*g_);
}

void KenA02::setUpScene() {   // cKEN_A02::SetupScene (the dummy's Entity::Set(1) and Set(0) after it: nothing runs into it meanwhile)
    static constexpr int32_t kTo[3] = {0x15B9EB, -0x5DE14, 0};
    if (playerDistance(kPistolAt) >= 0x3000) { faceTeacher(); return; }
    walkedToMark_ = true;
    if (g_->player.dead) return;
    g_->scriptWalk.on = true;
    std::copy(kTo, kTo + 3, g_->scriptWalk.target);
    g_->scriptWalk.walking = false;
}

void KenA02::setUpPistolCollecting() {   // cKEN_A02::SetUpPistolCollecting, cKEN_A02::ShowCollectPistolHelp
    hud().SetPrimaryObjective(1351);
    if (!pistol_.get()) makePistol();
    if (pistol_.get()) pistolBlip_ = hud().AddBlip(pistol_.ref(), script::kRadarOnly, script::kLongRange);
    keepWeapon(true);
    controls(true);
    dummy_.open();
    setState([this] {
        missionHelp(*g_, 1331, 0);
        waited_ = canPass_ = false;
        limit_ = frame() + 60;
        to(&KenA02::collectPistol);
    });
}

void KenA02::collectPistol() {   // cKEN_A02::CollectPistol
    if (teacher_.attacked()) return;
    if (!waited_) {
        if (pistol_.collected()) pistolBlip_.Delete();
        timeUp();
    } else if (pistol_.collected()) {
        stop();
        clearHud(*g_);
        keepWeapon(true);
        pistolBlip_.Delete();
        if (ammo() != -1) pistol(-1);
        setState([this] { wait(30, [this] { to(&KenA02::showWeaponSwitchHelp); }); });   // cKEN_A02::WaitShowWeaponSwitchHelp
        return;
    } else if (ammo() == 999) pistol(998);   // (or he could not take it)
    wait(10, [this] { collectPistol(); });
}

void KenA02::showWeaponSwitchHelp() {   // cKEN_A02::ShowWeaponSwitchHelp
    if (teacher_.attacked()) { clearHud(*g_); return; }
    limit_ = frame() + 60;
    if (slot() != 0) help(1332, &KenA02::waitSwitchedWeapons);
    else help(1328, &KenA02::waitSwitchedWeapons, TouchPad::kPause);
}

void KenA02::waitSwitchedWeapons() {   // cKEN_A02::WaitUntilPlayerSwitchedWeapons
    if (!inDojo()) { leftDojo(&KenA02::backToSwitching, true); return; }
    if (!timeUp() || slot() != kPistolSlot) { wait(10, [this] { waitSwitchedWeapons(); }); return; }
    stop();
    clearHud(*g_);
    count_ = 0;
    keepWeapon(false);
    wait(30, [this] { to(&KenA02::showShootingHelp); });
}

void KenA02::showShootingHelp() {   // cKEN_A02::ShowShootingHelp
    dummy_.giveBlip();
    dummy_.open();
    dummy_.shotsOnly();
    help(1334, &KenA02::countShots, TouchPad::kWeapon);
}

void KenA02::countShots() {   // cKEN_A02::CountShots
    if (dummy_.prop().IsValid()) dummy_.prop().WhenDamaged(process().call([this] { shotDummy(); }));
    if (inDojo()) script::WhenLeaves(*g_, player(), dojo_, process().call([this] { leftShooting(); }));
}

void KenA02::shotDummy() {   // cKEN_A02::PlayerShotDummy
    if (dummy_.prop().GetLastDamageType() != 1) { dummy_.restoreHealth(); return; }
    g_->stats.incBulletsThatHit();
    if (++count_ == 7) dummy_.breakable();
    if (count_ <= 7) return;
    stop();
    dummy_.cleanup();
    clearHud(*g_);
    to(&KenA02::doWeaponOutro);
}

void KenA02::doWeaponOutro() {   // cKEN_A02::DoWeaponOutro, cKEN_A02::SetupOutro
    teacher_.rest();
    weaponOutro_.setup = [this] { camera_.end(*g_); };
    weaponOutro_.done = [this] { to(&KenA02::releaseDojo); };
    weaponOutro_.begin(*g_, teacher_.ped());
}

// ---- the dumpster

void KenA02::releaseDojo() {   // cKEN_A02::ReleaseDojo (the ped's Entity::SetVisible(true): nothing has hidden her)
    static constexpr int32_t kOutside[3] = {0x1690F5, -0x58733, 0}, kNorth[3] = {0x209DD7, -0x33170, 0}, kNorthHalf[3] = {-0x2C985, -0x1ABD7, 0};
    back_.Delete();   // (its nodes come back with it)
    dummy_.cleanup();
    camera_.end(*g_);
    script::World(*g_).SetPedDensity(100);
    g_->playerWeapons.removeSlot(kPistolSlot);
    cars_.SetToCircularArea(*g_, kOutside, 0x6000); cars_.ClearEntities(true, false);
    pickups_.SetToCircularArea(*g_, kDumpster, 0xA000); pickups_.ClearEntities(false, false, true);
    streets_.ClearEntities(true, false); streets_.SetRoadNodesOff(true);
    script::Area north;
    north.SetToRectangularArea(*g_, kNorth, kNorthHalf); north.ClearEntities(true, false);
    hud().SetPrimaryObjective(1348);
    hud().DisplayObjective(1360);
    controls(true);
    teacher_.lead();
    wait(30, [this] {   // cKEN_A02::SetStateMakeDumpster
        g_->pickups.dumpstersLocked = false;
        to(&KenA02::makeDumpster);
    });
}

void KenA02::makeDumpster() {   // cKEN_A02::MakeDumpster, cKEN_A02::GetToDumpster
    dumpster_.create(*g_, kDumpster, 34, -1);
    if (Pickups::Pickup* p = dumpster_.get()) g_->pickups.setAsDumpster(*g_, *p, 0);
    script::World(*g_).SetAmbientCopPercentageMultiplier(100);
    g_->wanted.setMaxLevel(7);
    setState([this] {
        script::WhenEntersVicinityOf(*g_, player(), dumpster_.ref(), 0xC000, process().call([this] { closeToDumpster(); }));
    });
}

void KenA02::closeToDumpster() {   // cKEN_A02::CloseToDumpster
    stop();
    clearHud(*g_);
    teacher_.deleteBlip();
    dumpsterScene_.walkIn = [this] { teacher_.walkToDumpster(); };
    dumpsterScene_.done = [this] { to(&KenA02::dumpsterCutOver); };
    dumpsterScene_.begin(*g_);
}

void KenA02::dumpsterCutOver() {   // cKEN_A02::DumpsterCutOver
    hud().DisplayObjective(1361);
    dumpsterBlip_ = hud().AddBlip(dumpster_.ref(), script::kRadarOnly, script::kLongRange);
    to(&KenA02::collectDumpsterGun);
}

void KenA02::collectDumpsterGun() {   // cKEN_A02::CollectDumpsterGun
    if (!dumpster_.get()) return;
    listen([this, was = false]() mutable {
        const bool now = dumpster_.opened(), edge = now && !was;
        was = now;
        return edge;
    }, [this] { dumpsterOpened(); });
}

void KenA02::dumpsterOpened() {   // cKEN_A02::DumpsterOpened
    dumpsterBlip_.Delete();
    listen([this] { return dumpster_.collected(); }, [this] { to(&KenA02::collectedDumpsterGun); });
    script::WhenLeavesVicinityOf(*g_, player(), kDumpster, 0x5000, goes(&KenA02::dumpsterCutOver));
}

void KenA02::collectedDumpsterGun() {   // cKEN_A02::CollectedDumpsterGun
    hud().SetPrimaryObjective(1349);
    dumpHelp_.start(*g_);
    restaurantBlip_ = hud().AddBlip(kRestaurant, script::kMarker3D, script::kLongRange);
    teacher_.goToRestaurant();
    told_ = false;
    to(&KenA02::getToRestaurant);
}

void KenA02::getToRestaurant() {   // cKEN_A02::GetToRestaurant
    if (!told_ && !g_->dumpsterApp.active()) {
        hud().DisplayObjective(1389);
        told_ = true;
    }
    if (script::ScriptPlayer{*g_}.GetVehicle() || playerDistance(kRestaurant) >= 0x4000) {
        wait(10, [this] { getToRestaurant(); });
        return;
    }
    to(&KenA02::gotToRestaurant);
}

void KenA02::gotToRestaurant() {   // cKEN_A02::GotToRestaurant, cKEN_A02::FadeOutForMidtro
    static constexpr int32_t kAt[3] = {0x1D6000, -0x53C00, 0};
    stop();
    clearHud(*g_);
    dumpHelp_.end();
    g_->tripSkip.setCurrent(0);
    restaurantBlip_.Delete();
    setState([this] {
        ling_ = script::Ped::Of(*g_, g_->peds.createMissionPed(*g_, 6, kAt, 8));
        ling_.SetMale(false);
        ling_.SetPosition(kAt, true);
        teacher_.deleteBlip();
        lingShot_.removeOtherLing = [this] {   // cKEN_A02::DeleteLing
            static constexpr int32_t kPlace[3] = {0x1D591E, -0x3807A, 0};
            teacher_.remove();
            ling_.SetPosition(kPlace, true); ling_.SetHeading(235);
        };
        lingShot_.done = [this] { to(&KenA02::spotLookout); };
        lingShot_.begin(*g_, ling_);
    });
}

// ---- the thugs

void KenA02::spotLookout() {   // cKEN_A02::SetStateSpotLookout, GiveGroundThugsSmallBlips, SpotLookout and LookoutSpotted
    static constexpr int32_t kAt[2][3] = {{1860280, -342835, 0}, {0x1CA666, -0x55C51, 0}};
    static constexpr int32_t kLook[2][3] = {{1834803, -355205, 0}, {0x1CEEE1, -0x56C51, 0}};
    static constexpr int32_t kCover[2][3] = {{0x1C591E, -0x56451, 0}, {0x1CA666, -0x56C7A, 0}};
    hud().SetPrimaryObjective(1350);
    hud().DisplayObjective(1363);
    lookout_.remake(*g_);
    for (int i = 0; i < 2; ++i) thugs_[i].make(*g_, kAt[i], 180, kLook[i], kCover[i], i == 0);
    for (GroundThug& thug : thugs_) if (thug.ped().IsAlive()) thug.giveSmallBlip();
    script::World(*g_).ForceWeather(4, false);
    setState([this] {
        script::WhenEntersVicinityOf(*g_, player(), kLookout, 0x23000, process().call([this] {
            missionHelp(*g_, 1337, 240);
            setState([this] {   // cKEN_A02::GetToGroundTriggerArea
                script::WhenEnters(*g_, player(), ground_, process().call([this] { inGroundTrigger(); }));
            });
        }));
    });
}

void KenA02::inGroundTrigger() {   // with cKEN_A02::ExpandGroundThugsBlips and cKEN_A02::MakeGroundThugsTargetable
    static constexpr int32_t kNode[3] = {1857822, -353361, 0}, kOpen[3] = {1834803, -355205, 0};
    stop();
    for (GroundThug& thug : thugs_) if (thug.ped().IsValid() && thug.smallBlip()) thug.giveBigBlip();
    for (GroundThug& thug : thugs_) if (thug.ped().IsValid()) thug.ped().SetTargetable(true);
    groundCovers_.AddNode(kNode, kOpen, 180, script::kPopOutOpen, 0x5000, 0x19000);
    if (thugs_[0].ped().IsValid()) groundCovers_.AddPed(*g_, thugs_[0].ped(), script::kPresetAttack, true);
    groundCovers_.SetTarget(playerMover());
    groundCovers_.start(*g_);
    if (thugs_[1].ped().IsValid()) thugs_[1].toLookout();
    to(&KenA02::getToGroundCover);
}

void KenA02::getToGroundCover() {   // cKEN_A02::GetToGroundCoverArea, cKEN_A02::MakeRoofPeds
    static constexpr int32_t kAt[3] = {1927045, -287989, 0xC000}, kAttack[3] = {1905745, -282091, 0xC000}, kCover[3] = {0x1D1E3D, -0x4A999, 0xC000};
    if (!groundCover_.Contains(*g_, player()) && !groundThugsDead()) {
        wait(10, [this] { getToGroundCover(); });
        return;
    }
    stop();
    hud().DisplayObjective(1366);
    owner_.make(*g_);
    owner_.giveBigBlip();
    roofThug_.make(*g_, kAt, 12, kAttack, kCover, owner_.ped());
    roofCovers_.AddNode(kCover, kAttack, 270, script::kPopOutOpen, 0x5000, 0x19000);
    roofCovers_.AddPed(*g_, roofThug_.ped(), script::kPresetAttack, true);
    if (roofThug_.ped().IsAlive()) roofThug_.giveSmallBlip();
    owner_.getKickedIn();
    promptTimer_.start(*g_);
    to(&KenA02::getToRoofTrigger);
}

void KenA02::getToRoofTrigger() {
    if ((onRoof() && roof_.Contains(*g_, player())) || roofThug_.attacked()) {
        roofThug_.hasBeenAttacked();
        roofCovers_.SetTarget(playerMover());
        roofCovers_.start(*g_);
        owner_.giveSmallBlip();
        owner_.saved();
        ownerPhase_ = true;
        to(&KenA02::killRoofThugs);
        return;
    }
    if (!prompted_ && onRoof() && roofThug_.ped().IsOnScreen()) {   // cKEN_A02::CheckAttackPrompt
        hud().DisplayObjective(1369);
        prompted_ = true;
    }
    wait(10, [this] { getToRoofTrigger(); });
}

void KenA02::killRoofThugs() {   // cKEN_A02::KillRoofThugs, cKEN_A02::CheckRoofPedsFallen
    int32_t at[3];
    if (roofThug_.blipped()) {
        if (roofThug_.ped().GetPosition(at) && at[2] < 0x2000) roofThug_.fallen();
        wait(30, [this] { killRoofThugs(); });
    } else if (groundThugsDead()) {
        promptTimer_.end();
        allDead();
    } else {
        hud().DisplayObjective(1370);
        ownerPhase_ = true;
        to(&KenA02::finishOffAll);
    }
}

void KenA02::finishOffAll() {   // cKEN_A02::FinishOffAllThugs
    if (groundThugsDead()) allDead();
    else wait(30, [this] { finishOffAll(); });
}

void KenA02::allDead() {   // to the owner, when he is not there yet
    if (onRoof() && playerDistance(kOwner) < 0x7000) { to(&KenA02::gotToOwner); return; }
    hud().DisplayObjective(1371);
    owner_.giveBigBlip();
    to(&KenA02::getToOwner);
}

void KenA02::gotToOwner() {   // cKEN_A02::GotToOwner
    if (!onRoof()) { to(&KenA02::getToOwner); return; }
    script::World(*g_).SetCarDensity(0);
    script::World(*g_).SetPedDensity(0);
    owner_.deleteBlip();
    to(&KenA02::ownerRunningOff);
}

void KenA02::ownerRunningOff() {   // cKEN_A02::OwnerRunningOff
    hud().DeleteQueue();
    owner_.leaveRoof();
    outro_.setup = [this] { owner_.remove(); };   // cKEN_A02::SetupRooftopOutro
    outro_.deleteLing = [this] { ling_.Delete(false); };   // cKEN_A02::DeleteDeadLing
    outro_.done = [this] {   // cKEN_A02::SetStateMissionPassed, cKEN_A02::WaitBeforePassing
        setState([this] { wait(60, [this] { stop(); to(&KenA02::passed); }); });
    };
    outro_.begin(*g_, ambulance_);
}

// ---- how it ends

void KenA02::teacherHurtDuring() {   // cKEN_A02::TeacherDamagedDuring
    static constexpr int32_t kOut[3] = {0x151800, -0x68214, 0};
    stop();
    clearHud(*g_);
    teacherHurt_ = true;
    dummy_.cleanup();
    pistolBlip_.Delete();
    wait(60, [this] { missionFail(); });
    script::WhenEntersVicinityOf(*g_, teacher_.ped(), kOut, 0x3000, process().call([this] { missionFail(); }));
}

void KenA02::teacherHurtAfter() {   // cKEN_A02::TeacherDamagedAfter
    stop();
    teacherHurt_ = true;
    dummy_.cleanup();
    to(&KenA02::waitToFail);
}

void KenA02::ownerDead() {   // cKEN_A02::OwnerDead, cKEN_A02::CleanUpAfterOwnerDead
    ownerDead_ = true;
    lookout_.attackRelease();
    for (GroundThug& thug : thugs_) if (thug.ped().IsValid()) thug.attackRelease();
    if (roofThug_.ped().IsValid()) roofThug_.attackRelease();
    if (owner_.ped().IsValid()) owner_.release();
    restaurantBlip_.Delete();
    to(&KenA02::waitToFail);
}

void KenA02::resetWorldDefaults() {   // cKEN_A02::ResetWorldDefaults
    script::World(*g_).ReleaseWeather();
    g_->playerWeapons.noSwitchPrimary = !(g_->saveGame.codeSection()[0xF] >> 6 & 1);   // Ped::RestoreAutoWeaponChangeFromSaveGame
    g_->playerWeapons.noSwitchSecondary = false;
    streets_.SetRoadNodesOff(false);
    back_.SetRoadNodesOff(false); back_.SetPedNodesOff(false);
}

void KenA02::failed() {   // cKEN_A02::Failed
    camera_.end(*g_);
    resetWorldDefaults();
    teacher_.deleteBlip();
    if (teacher_.ped().IsValid() && !teacher_.ped().IsAlive()) teacher_.remove();
    clearHud(*g_);
    const Weapon* gun = g_->playerWeapons.inSlot(kPistolSlot);
    if (gun && gun->type == kPistol && gun->ammoCount() == -1) pistol(17);   // (the one that never runs out stays in the dojo)
    const int reason = ownerDead_ ? 1372 : teacherHurt_ ? 1377 : 0;
    if (reason) missionFailed(*g_, text(reason), ActStructure::kMessage3);
    else missionFailed(*g_);
}

}   // namespace
}   // namespace kena02

std::unique_ptr<Mission> KenA02_Create() { return std::make_unique<kena02::KenA02>(); }
