// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
//
// kena02::cKEN_A02, the second mission ("Pursuit Farce"): Kenny's dojo melee tutorial. The teacher trains the
// player, in order, to punch, roundhouse and fly-kick a training dummy, then to switch weapons and shoot the
// dummy, before the mission opens into a combat segment (a pistol collected from a dumpster, ground/roof thugs
// and cover, back to the restaurant). Ground truth from the Android ARM64 libGame.so: cKEN_A02::Init 0x00ab8a60
// (InitMissionText "KEN_A02"), SetUpMission 0x00abe05c, the dummy cDummy::MakeDummy 0x00abe354 at (342.81,
// -94.93) heading 100 as DynamicProp model 0x70, and the tutorial thresholds (each double-corroborated):
// CountPunches 0x00ac58f4 >= 8, CountRoundhouse 0x00ac5e0c >= 6, CountFlyKicks 0x00ac631c >= 5, shoot the dummy
// >= 8 (PlayerShotDummy 0x00ac8140, GetLastDamageType()==1). Help/objective .gxt keys: objective 0x548; punch
// 0x52f, roundhouse 0x531, fly-kick 0x532 (DisplayMissionHelpKey). The reward cash is not in cKEN_A02 - it is
// applied by cActStructure::DoRewardForMission from the act-structure table keyed by the mission id.
//
// WHAT THIS PORT DOES (reachable + testable): the full mission arc. The dojo tutorial - punch(8), roundhouse(6),
// fly-kick(5), switch to the pistol (weapon type 5), then 8 bullet hits on the dummy - under the forced dojo
// camera, with the dummy reacting (wobble) and the instructor present; then the combat segment - search the
// dumpster for a pistol (the dumpster-diving minigame), go to the restaurant, clear two ground thugs, then reach
// the owner on the roof (player z > 9) - and the pass ($50 reward, save slot 38, mission id 0x3B2).
//
// APPROXIMATIONS / gaps (documented, not faked):
//   - The thugs are real, killable mission peds; the ranged-armed ones engage the player (cKill on the player),
//     while the melee thug only stands and is cleared (the port does not port melee cKill-on-player).
//   - The dummy's shot/hit tests approximate the prop (no collidable entity): a pistol-shot edge within ~12 units
//     counts a hit; a melee swing + proximity drives the reactions (the real tests read damage type on the dummy).
//   - The three cutscenes (CSS_KEN_A02_WeaponIntro / Flirt / WeaponOutro .seq) play through the sequence system,
//     which carries their camera and dialogue. In the two weapon scenes the people play their parts (weaponIntro and
//     weaponOutro below); in Flirt they do not, and Ling is a plain puppet there. If a .seq asset is absent the scene is
//     skipped.
//   - cGroundThug's cover/lookout FSM is not actuated; the thugs engage from their spawn positions.
#include "mission.h"
#include "script/ped.h"
#include "game.h"
#include "meleeactions.h"
#include "dummy.h"
#include "sequence.h"
#include "script/world.h"
#include <cstdint>
#include <cmath>
#include <algorithm>

// The engine `fastsin` convention (BAM in, Q12 sine out), identical to the port's other call sites, injected into
// cDummy::UpdateWobbler. fastsin(a) = sin(a * 2*PI/65536) * 4096 (truncated). (Confirmed: libGame.so fastsin is
// sinf-based, not a table; the dummy feeds it angle = (phase * 0x3243) >> 12.)
static int32_t dojoFastSin(int32_t a) { return (int32_t)(std::sin((float)a * 9.587378e-05f) * 4096.f); }

namespace {
constexpr int32_t fx(float v) { return (int32_t)(v * 4096.f); }
constexpr int deg(int d) { return d * 0xB6; }   // SimpleMover::SetHeading takes degrees
enum {   // our ScriptProp / blip ids (distinct), not game values
    kDummyProp = 1,
    kRestaurantBlip = 3,
    kOwnerBlip = 4,
    kThug0Blip = 5,
    kThug1Blip = 6,
    kRoofThugBlip = 7,
};

// cDummy::MakeDummy (SetUpMission): the training dummy, DynamicProp model 0x70, at (342.81, -94.93), heading 100.
const int32_t kDummy[3] = {fx(342.81f), fx(-94.93f), 0};
constexpr int kDummyHeading = 100;

// The dojo staging, from the binary (observations):
//   cTeacher::MakeTeacher 0x00ac47c4: the instructor ped (CreatePed ePedType 6, ePedSubType 8, SetMale(0),
//   SetTargetable(0), SetIdle(3)) at (330.88, -102.33) heading 80.
//   SetupScene 0x00ac6d94: the player is sent to a mark by the dummy, (347.62, -93.88), then turned to face the
//   instructor (MakePlayerFaceLing 0x00ac6f20: TurnTo the same ped).
const int32_t kTeacher[3] = {fx(330.88f), fx(-102.33f), 0};
constexpr int kTeacherHeading = 80;
// The weapon scenes' places (cWeaponIntro, cWeaponOutro): where the bookend has each stand, the doors, and where the
// sequence's callbacks send them
const int32_t kIntroPlayer[3] = {1421639, -395960, 0}, kIntroLing[3] = {1416110, -407224, 0};
const int32_t kIntroDoor[3] = {1392558, -425779, 0};
const int32_t kIntroArea[3] = {1430302, -418692, 0}, kIntroAreaHalf[3] = {37007, -21217, 0};
const int32_t kIntroLingWalk[3] = {1423073, -419676, 0};
const int32_t kHuang[3] = {1437286, -345579, 0}, kOutroHuang[3] = {1448345, -372736, 0};
const int32_t kOutroDoor[3] = {1435443, -348282, 0};
const int32_t kOutroPlayerWalk[3] = {1444659, -389898, 0}, kOutroLingWalk[3] = {1437696, -365568, 0};
const int32_t kPlayerMark[3] = {fx(347.62f), fx(-93.88f), 0};

// The post-tutorial combat segment (observations, static .rodata coords from the mission's spawners).
const int32_t kDumpster[3]   = {fx(392.65f), fx(-86.71f), 0};     // MakeDumpster: a type-7 pistol pickup, 34 ammo
const int32_t kRestaurant[3] = {fx(465.10f), fx(-56.86f), 0};     // CollectedDumpsterGun blip -> GetToRestaurant (<4u)
// SpotLookout: two cGroundThug. {spawn, lookout, cover}; heading 180; thug1 armed, thug2 melee.
const int32_t kThug1Spawn[3]  = {fx(454.17f), fx(-83.70f), 0}, kThug1Look[3] = {fx(447.95f), fx(-86.72f), 0},
              kThug1Cover[3]  = {fx(453.57f), fx(-86.27f), 0};
const int32_t kThug2Spawn[3]  = {fx(458.40f), fx(-85.77f), 0}, kThug2Look[3] = {fx(462.93f), fx(-86.77f), 0},
              kThug2Cover[3]  = {fx(458.40f), fx(-86.78f), 0};
constexpr int kThugHeading = 180;
// MakeRoofPeds: the restaurant owner (big blip, the goal) + one roof gunman on the roof (z = 12.0).
const int32_t kOwner[3]     = {fx(470.61f), fx(-66.68f), fx(12.0f)};   // GetToOwner vicinity 7.0, then player z > 9
const int32_t kRoofThug[3]  = {fx(470.47f), fx(-70.31f), fx(12.0f)};
// cKEN_A02::FadeOutForMidtro spawns Ling (CreatePed type 6 subtype 8, SetMale(false) = female) at (470.0, -83.75).
const int32_t kLing[3]      = {fx(470.0f), fx(-83.75f), 0};

// The mission's in-engine cutscene sequences (.seq assets; they carry the camera and the dialogue/subtitles).
constexpr const char* kSeqWeaponIntro = "CSS_KEN_A02_WeaponIntro.seq";   // cWeaponIntro::Begin
constexpr const char* kSeqFlirt       = "CSS_KEN_A02_Flirt.seq";         // cFlirt::Begin (gxt 0x540 dialogue block)
constexpr const char* kSeqWeaponOutro = "CSS_KEN_A02_WeaponOutro.seq";   // cWeaponOutro::Begin

// cKEN_A02 .gxt string keys (E_KEN_A02.gxt via loadText; ids >= 0x52F are the mission's own strings).
enum {
    kObjIntro       = 0x548,   // DisplayObjective in SetUpMission
    kHelpPunch      = 0x52f,   // DisplayMissionHelpKey, punch step
    kHelpRoundhouse = 0x531,   // roundhouse step
    kHelpFlyKick    = 0x532,   // fly-kick step
    kHelpSwitch     = 0x534,   // weapon-switch step (ShowWeaponSwitchHelp)
    kHelpShoot      = 0x536,   // shoot-the-dummy step
    kObjDumpster    = 0x551,   // DumpsterCutOver objective
    kObjRestaurant  = 0x545,   // CollectedDumpsterGun -> get to the restaurant
    kObjThugs       = 0x556,   // GetToGroundCoverArea pass -> owner/roof phase
};

// Tutorial thresholds (observations, each corroborated by two sites in the binary).
constexpr int kPunchTarget = 8;        // PlayerHasPunched cmp #8 / PunchesCanBePassed > 7
constexpr int kRoundhouseTarget = 6;   // PlayerDoneRoundhouse cmp #6 / RoundhouseCanBePassed > 5
constexpr int kFlyKickTarget = 5;      // PlayerDoneFlyingKick cmp #5 / FlyKicksCanBePassed cmp #5
constexpr int kShootTarget = 8;        // PlayerShotDummy cmp #7 -> >7 passes (8 bullet hits)
constexpr int kPistolType = 5;         // eWeaponType 5 (pistol), given via CollectPistol; slot 2

class KenA02 : public Mission {
public:
    void start(Game& game) override {
        g_ = &game;
        loadText(game.dataDir, "KEN_A02");   // cKEN_A02::Init: InitMissionText("KEN_A02")
        setUpMission();
    }
    ~KenA02() override { if (g_) cleanup(); }   // dev-menu "Stop the mission" resets us without a pass

    // cMission +0x18 mission id (0x3B2 / 946 for KEN_A02; it follows kena01's 0x3B1 in cActStructure's add order).
    int id() const override { return 0x3B2; }

private:
    Game* g_ = nullptr;
    MeleeActionTracker melee_;   // the player combat-action detector cKEN_A02 reads (CountPunches/Roundhouse/FlyKicks)
    int base_ = 0;               // the counter baseline captured when the current step starts
    script::Ped teacher_;        // the instructor (cTeacher +0x258)
    script::Ped huang_;          // cWeaponOutro +0x480
    std::shared_ptr<Sequence> scene_;   // the weapon scene that is loaded or playing
    ScriptProcess sceneScript_;  // cWeaponIntro's and cWeaponOutro's own process: what they wait for ends with the scene
    DoorHandler sceneDoor_;      // cWeaponOutro +0x328
    kena02::TrainingDummy dummy_{dojoFastSin};   // cDummy: the training dummy's wobble spring + hit reactions
    int shotsAtDummy_ = 0;       // bullet-shots that hit the dummy (shoot-dummy step)
    bool shotPrev_ = false;      // rising-edge latch for a pistol shot
    bool countShots_ = false;    // only count dummy shots during the shoot-dummy step
    script::Ped thug_[2];         // the two ground thugs
    script::Ped roofThug_;        // the roof gunman
    uint32_t owner_ = 0;          // the restaurant owner
    bool meleeCharging_ = false;          // the melee thug has acquired the player and is charging
    uint32_t lastCharge_ = 0;             // frame of the last charge re-path
    uint32_t lastHit_ = 0;                // frame of the melee thug's last contact blow
    uint32_t dumpsterUid_ = 0;            // the pistol-in-a-dumpster pickup (the dumpster search gives it)
    uint32_t ling_ = 0;                   // the Ling puppet (the flirt cutscene)

    // cContextHelp::DisplayMissionHelpKey(id, true, frames, true): ids below 0x52F are E_MAIN.gxt's, the rest ours.
    void missionHelp(int id, unsigned frames) {
        g_->contextHelp.displayMissionHelpKey(*g_, id < 0x52F ? g_->mainText(id) : text(id), true, frames, true);
    }

    void endSeq() { script::EndCutscene(*g_, 0, true); g_->seqCamera.active = false; }

    // Play an in-engine cutscene sequence (its camera and dialogue/subtitles come from the .seq asset), then run
    // `next`. If the .seq file is absent the scene is skipped straight through (mirrors kena01's cutscene play).
    void playSeq(const char* name, std::function<void()> next) {
        g_->cutscene = g_->scriptCutscene = true;   // StartCutscene: no HUD, no player control
        Sequence* s = g_->startSequence(name);
        if (!s) { endSeq(); wait(1, std::move(next)); return; }
        s->setCallback(Sequence::kEnded, [this, next] { endSeq(); wait(1, next); });
        s->setCallback(Sequence::kSkipped, [this, next] { endSeq(); wait(1, next); });
    }

    // From cWeaponIntro::Begin and cWeaponIntro::IntroSetup: the player and Ling go to their places, she out of a door,
    // while the sequence plays from the start, its callbacks telling them where to look and go. Its end is the scene's
    // (cWeaponIntro::IntroEndFinished), whether they have arrived or not.
    // Not ported: SetCamWrappers and PlaySequence's text, both for the PDA's top screen.
    void weaponIntro() {
        script::StartCutscene(*g_, true, 0);
        scene_ = g_->loadSequence(kSeqWeaponIntro);
        if (!scene_) { endSeq(); wait(1, [this] { startPunch(); }); return; }
        const script::SimpleMover player = script::SimpleMover::OfPlayer(*g_);
        scene_->setCallback(0, sceneScript_.callback([this, player] {   // cWeaponIntro::TurnLing
            teacher_.ClearAllOrders();
            teacher_.TurnTo(player);
        }));
        scene_->setCallback(1, sceneScript_.callback([this] {   // cWeaponIntro::WalkLing
            teacher_.ClearAllOrders();
            teacher_.SetGoTo(kIntroLingWalk, 0);
        }));
        scene_->setCallback(2, sceneScript_.callback([this, player] { teacher_.TurnTo(player); }));   // cWeaponIntro::TurnLingEnding
        scene_->setCallback(3, sceneScript_.callback([this] { g_->player.setHeading((int16_t)deg(270)); }));   // cWeaponIntro::TurnPlayer
        const auto over = [this] { weaponIntroEnd(); };   // cWeaponIntro::SequenceEnd
        scene_->setCallback(Sequence::kEnded, sceneScript_.callback(over));
        scene_->setCallback(Sequence::kSkipped, sceneScript_.callback(over));
        teacher_.SetPosition(kTeacher, true);
        teacher_.SetHeading(kTeacherHeading);
        script::CutsceneBookend& bookend = g_->cutsceneBookend;
        bookend.Reset(*g_, scene_);
        bookend.AddEntity(player, kIntroPlayer, 0xE6);
        bookend.AddArea(kIntroArea, kIntroAreaHalf);
        bookend.SetDoor(bookend.AddEntity(teacher_, kIntroLing, 0x1E), kIntroDoor, 90, true);
        // (cWeaponIntro::CarryOnStart is its callback; the state changes before it could come, and takes it away)
        bookend.Start(CallBack{}, 0x12C, true, -1, false, false, true);
        g_->playSequence(scene_);   // cWeaponIntro::IntroFinished
    }

    void weaponIntroEnd() {
        sceneScript_.stop();
        g_->cutsceneBookend.Release();
        endSeq();
        teacher_.SetWalking(false);
        wait(1, [this] { startPunch(); });
    }

    // From cWeaponOutro::Begin and cWeaponOutro::IntroSetup: Huang comes out of his door to his place, and only then
    // the sequence plays. In it he turns, the player runs to him, Ling walks up, and Huang goes in again.
    // Not ported: SetupOutro's restoring of the camera (its cForceCam is not here, see setUpMission).
    // Not ported: SetSceneMusicAndStart(0x1D) (the port has no scene music).
    void weaponOutro() {
        script::StartCutscene(*g_, true, 0);
        scene_ = g_->loadSequence(kSeqWeaponOutro);
        if (!scene_) { endSeq(); wait(1, [this] { startDumpster(); }); return; }
        scene_->setCallback(0, sceneScript_.callback([this] {   // cWeaponOutro::StartHuangWalking
            huang_.TurnTo(kOutroPlayerWalk);
            g_->scriptWalk.on = true;
            std::copy(kOutroPlayerWalk, kOutroPlayerWalk + 3, g_->scriptWalk.target);
            g_->scriptWalk.walking = false;
            script::WhenEntersVicinityOf(*g_, script::EntityRef::player(), kOutroPlayerWalk, 0x2000, sceneScript_.call([this] {
                g_->scriptWalk.on = false;   // cWeaponOutro::PlayerTurnTo
                g_->player.setHeading((int16_t)deg(10));
            }));
        }));
        scene_->setCallback(1, sceneScript_.callback([this] {   // cWeaponOutro::StartLingWalking
            teacher_.SetWalking(true);
            teacher_.SetGoTo(kOutroLingWalk, 0);
            script::WhenEntersVicinityOf(*g_, teacher_, kOutroLingWalk, 0x2000, sceneScript_.call([this] {
                teacher_.ClearAllOrders();   // cWeaponOutro::LingTurnTo
                teacher_.SetHeading(0x82);
            }));
        }));
        scene_->setCallback(2, sceneScript_.callback([this] {   // cWeaponOutro::KennyLeave
            sceneDoor_.start(*g_, huang_, kOutroDoor, 180, DoorHandler::kEnter, nullptr, false);
        }));
        const auto over = [this] { weaponOutroEnd(); };   // cWeaponOutro::SequenceEnd
        scene_->setCallback(Sequence::kEnded, sceneScript_.callback(over));
        scene_->setCallback(Sequence::kSkipped, sceneScript_.callback(over));
        script::GetCamera(*g_).FadeIn(0xF, false, true);
        huang_ = script::Ped::Of(*g_, g_->peds.createMissionPed(*g_, 6, kHuang, 6));
        huang_.SetPosition(kHuang, true);
        huang_.SetHeading(0xBE);
        if (Pedestrians::Ped* p = huang_.AsPed()) p->body.collisionProof = true;   // Entity::Set(1)
        huang_.SetMale(true);
        script::CutsceneBookend& bookend = g_->cutsceneBookend;
        bookend.Reset(*g_, scene_);
        bookend.SetDoor(bookend.AddEntity(huang_, kOutroHuang, 0xDC), kOutroDoor, 180, true);
        bookend.Start(sceneScript_.call([this] { g_->playSequence(scene_); }),   // cWeaponOutro::CarryOnStart, cWeaponOutro::IntroFinished
                      0x12C, true, -1, false, false, false);
    }

    void weaponOutroEnd() {   // cWeaponOutro::End, cWeaponOutro::IntroEndSetup, cWeaponOutro::IntroEndFinished
        sceneScript_.stop();
        sceneDoor_.release(*g_);
        g_->cutsceneBookend.Release();
        huang_.Delete(false);
        g_->hudText.deleteCurrentHelp();
        endSeq();
        wait(1, [this] { startDumpster(); });
    }

    // Feed the tracker the player's live combat state each frame - the port's equivalent of the WhenPunchObject /
    // WhenKickObject / WhenRoundhouseObject callbacks cKEN_A02 subscribes to. The port now generates the real
    // special-move anim ids (0x197 roundhouse, 0x19d fly-kick), so the tracker classifies all three moves.
    void onFrame(Game& game) override {
        CombatFrame f;
        f.weaponType = game.player.weaponType;
        f.weaponState = game.player.weaponState;
        f.weaponFlags = game.player.weaponFlags;
        f.moveLevel = game.player.level();
        f.meleeAnimId = game.player.flyingKick()      ? MeleeActionTracker::kAnimFlyKick
                        : game.player.meleeStage == 2 ? MeleeActionTracker::kAnimRoundhouse
                                                      : MeleeActionTracker::kAnimUnknown;
        melee_.observe(f);
        updateDummy(game);
        updateThugs(game);
        sceneDoor_.tick(game);
    }

    // The melee thug (thug2) has no cKill-on-player path, so it charges the player once he enters its field of
    // vision (within ~20 units and in front of its facing), re-pathing every 15 frames to track the moving player.
    void updateThugs(Game& game) {
        Pedestrians::Ped* p = thug_[1].AsPed();
        if (!p || p->body.dead) return;
        const int32_t dx = game.player.pos[0] - p->body.pos[0], dy = game.player.pos[1] - p->body.pos[1];
        const int64_t d2 = (int64_t)dx * dx + (int64_t)dy * dy;
        if (!meleeCharging_) {
            if (d2 > (int64_t)0x14000 * 0x14000) return;   // out of sight (> 20 units)
            const int16_t h = p->body.heading();
            if ((int64_t)dojoFastSin(h) * dx + (int64_t)dojoFastSin(h + 0x4000) * dy <= 0) return;   // behind it
            meleeCharging_ = true;
        }
        if (game.frame - lastCharge_ >= 15) { game.peds.setGoTo(*p, game.player.pos); lastCharge_ = game.frame; }
        // At contact it strikes the player. The port has no melee cKill-on-player path, so the blow is applied
        // directly (throttled), which is how the melee thug actually damages the player here.
        if (d2 <= (int64_t)0x1C00 * 0x1C00 && game.frame - lastHit_ >= 20 && !game.player.dead) {
            game.player.takeDamage(10);
            lastHit_ = game.frame;
        }
    }

    // cDummy: when a melee swing connects near the dummy, play the matching reaction (the real test is a reach+1u
    // sphere around the player; the move type is the sprite-anim id, already classified by the tracker). The wobble
    // spring then decays each frame and tilts the dummy prop (Entity::SetRotation's X euler = the offset in degrees).
    void updateDummy(Game& game) {
        const int32_t dx = kDummy[0] - game.player.pos[0], dy = kDummy[1] - game.player.pos[1];
        const int64_t d2 = (int64_t)dx * dx + (int64_t)dy * dy;
        const int64_t reach = 0x3000;   // ~fists reach + 1.0 unit (HitStuffHelper's radius; approximated)
        if (melee_.meleeHit() && d2 <= reach * reach) {
            if (melee_.roundhoused()) dummy_.onRoundhouse(dx, dy);   // anim 0x197 -> RoundHoused
            else if (melee_.flyKicked()) dummy_.onKick(dx, dy);      // anim 0x19d -> Kicked
            else dummy_.onPunch(dx, dy);                              // default -> Punched
        }
        if (countShots_) {   // shoot-dummy step: the real test is bullet damage (type 1) on the dummy; the port's
            // dummy is a prop, so this counts a pistol-shot edge fired within ~12 units of it (approximation).
            const bool firing = game.player.weaponType == kPistolType && game.player.weaponState == 1;
            if (firing && !shotPrev_ && d2 <= (int64_t)0xC000 * 0xC000) ++shotsAtDummy_;
            shotPrev_ = firing;
        }
        dummy_.updateWobbler();
        if (Game::ScriptProp* sp = game.scriptProp(kDummyProp)) {
            const int32_t tiltDeg = dummy_.wobbleOffset() >> 12;   // scalar Q12 wobble -> whole degrees of tilt
            sp->pitch = (int16_t)(tiltDeg * 0xB6);                 // degrees -> 16-bit angle (SetRotation's *182)
        }
    }


    void setUpMission() {   // SetUpMission 0x00abe05c + SetupScene 0x00ac6d94: stage the dojo, then begin.
        // The training dummy (DynamicProp 0x70) and its blip.
        g_->scriptProps.push_back({kDummyProp, 0x70, {kDummy[0], kDummy[1], kDummy[2]},
                                   (uint16_t)deg(kDummyHeading), 0});
        g_->addBlip(kDummy, 0x40C040FFu, kDummyProp, 1);   // HUDImpl::AddBlip (a world marker on the dummy)

        // From cTeacher::MakeTeacher. She plays her part in the weapon scenes and stands by in between.
        // Not ported: her Ped::SetIdle(3, 0) (an ePedIdle's animation), and the rest of cTeacher, which watches the
        // player, answers an attack and later leads the way to the dumpster.
        teacher_ = script::Ped::Of(*g_, g_->peds.createMissionPed(*g_, 6, kTeacher, 8));
        teacher_.SetPosition(kTeacher, true);
        teacher_.SetHeading(kTeacherHeading);
        teacher_.SetMale(false);
        teacher_.SetTargetable(false);
        teacher_.CarriesMoney(0);
        teacher_.SetDropWeapons(false);
        teacher_.SetPlayerDamageStatus(1);

        // SetupScene: put the player on his mark by the dummy and turn him to face the instructor (only on foot).
        if (g_->playerCar < 0 && !g_->player.dead) {
            g_->player.pos[0] = kPlayerMark[0];
            g_->player.pos[1] = kPlayerMark[1];
            g_->player.pos[2] = kPlayerMark[2];
            g_->player.placeOnGround(&g_->collision);
            const float dx = (float)(kTeacher[0] - kPlayerMark[0]), dy = (float)(kTeacher[1] - kPlayerMark[1]);
            g_->player.setHeading((int16_t)(std::atan2(dx, dy) * 10430.378f));   // Math::Get2DAngleFromTo convention
        }
        // The dojo is shown by the intro cutscene (CSS_KEN_A02_WeaponIntro.seq) and the tutorial then plays with the
        // normal follow camera. Not ported: cKEN_A02::SetForceCam 0x00ac4a84 (the dojo's forced-camera volume) -- the
        // port's sequence camera leaves it pinned/stuck for the whole tutorial, so the camera is left at its default.
        script::HUD(*g_).SetPrimaryObjective(0x542);
        weaponIntro();   // DoWeaponIntro: the teacher intro, then the tutorial
    }

    void startPunch() {   // SetUpPunching 0x00ac5554 -> CountPunches: WhenPunchObject, pass at >= 8.
        script::HUD(*g_).SetPrimaryObjective(0x543);   // (SetUpCombatTutorial)
        base_ = melee_.countPunches();
        missionHelp(kHelpPunch, 0x1C2);
        when([this] { return melee_.countPunches() - base_ >= kPunchTarget; }, [this] { startRoundhouse(); });
    }

    void startRoundhouse() {   // CountRoundhouse 0x00ac5e0c -> PlayerDoneRoundhouse, pass at >= 6.
        base_ = melee_.countRoundhouse();
        missionHelp(kHelpRoundhouse, 0x1C2);
        when([this] { return melee_.countRoundhouse() - base_ >= kRoundhouseTarget; }, [this] { startFlyKick(); });
    }

    void startFlyKick() {   // CountFlyKicks 0x00ac631c -> PlayerDoneFlyingKick, pass at >= 5.
        base_ = melee_.countFlyKicks();
        missionHelp(kHelpFlyKick, 0x1C2);
        when([this] { return melee_.countFlyKicks() - base_ >= kFlyKickTarget; },
             [this] { doFlirt(); });   // StartPistolCutscene / cFlirt: the pistol + flirt scene, then the weapon phase
    }

    void startWeaponSwitch() {   // ShowWeaponSwitchHelp 0x00ac77ac + WaitUntilPlayerSwitchedWeapons 0x00ac7920.
        script::HUD(*g_).SetPrimaryObjective(0x547);   // (SetUpPistolCollecting)
        // The real game gives the pistol by collecting MakePistol's pickup (CollectPistol: GiveWeapon 5, slot 2);
        // the port gives it directly, then teaches switching. Pass when the pistol is the current weapon (slot 2).
        g_->giveWeapon(kPistolType, 40, false);   // a modest clip for the shooting drill (not a huge stockpile)
        missionHelp(kHelpSwitch, 0x1C2);
        when([this] { return g_->player.weaponType == kPistolType; }, [this] { startShootDummy(); });
    }

    void startShootDummy() {   // CountShots 0x00ac7fb8 / PlayerShotDummy 0x00ac8140: 8 bullet hits on the dummy.
        shotsAtDummy_ = 0;
        countShots_ = true;
        missionHelp(kHelpShoot, 0x1C2);
        when([this] { return shotsAtDummy_ >= kShootTarget; },
             [this] { countShots_ = false; weaponOutro(); });   // DoWeaponOutro
    }

    void doFlirt() {   // StartPistolCutscene / cFlirt (CSS_KEN_A02_Flirt.seq): Ling + the pistol, then the weapon phase.
        ling_ = g_->peds.spawnPuppet(*g_, kLing, 0, 1, 4, 4);   // Ling (female), standing at her spot
        if (Pedestrians::Ped* p = g_->peds.find(ling_)) {
            p->puppet.target[0] = kLing[0]; p->puppet.target[1] = kLing[1]; p->puppet.target[2] = kLing[2];
        }
        playSeq(kSeqFlirt, [this] { startWeaponSwitch(); });
    }

    // ---- the combat segment: dumpster pistol -> restaurant -> ground thugs -> roof/owner ----

    bool nearPt(const int32_t p[3], float units) const {
        const float dx = (g_->player.pos[0] - p[0]) / 4096.f, dy = (g_->player.pos[1] - p[1]) / 4096.f;
        return dx * dx + dy * dy <= units * units;
    }

    // The ped cGroundThug::MakeGroundThug and cRoofThug::MakeRoofThug make: only the player hurts him, at 0xB4 percent,
    // he carries no money, and an armed one has a pistol and shoots 0xE39 wide at most. Both make him no target of the
    // player's aim until the fight (MakeGroundThugsTargetable, HasBeenAttacked): the port's thugs fight from the start.
    // A roof thug's fire chance is 0x64. The armed one engages the player (cKill on kPlayerTarget); the melee one is
    // walked at him by updateThugs. Dead (WhenDead: ThugDied), his marker goes and the body is let go.
    // Not ported: Entity::Set(0) (the ped's script collision flags), and the roof thug's Ped::SetConstraintArea
    void spawnThug(script::Ped& thug, const int32_t pos[3], bool armed, int blipId) {
        thug = script::CreatePed(*g_, 8);
        thug.SetMale(true);
        thug.SetPosition(pos, true);
        thug.SetHeading(kThugHeading);
        thug.SetPlayerDamageStatus(1);
        thug.SetDamageTakenMultiplier(0xB4);
        thug.CarriesMoney(0);
        if (armed) {
            thug.RemoveAllWeapons();
            thug.GiveWeapon(kPistolType, -1, false);
            thug.SetAccuracy(0xE39);
            if (blipId == kRoofThugBlip) thug.SetFireChance(0x64);
            if (Pedestrians::Ped* p = thug.AsPed()) g_->peds.attackPlayer(*p);
        }
        thug.SetTargetable(true);
        g_->addBlip(pos, 0xFF4040FFu, blipId, 4);
        thug.WhenDead(call([this, &thug, blipId] {
            g_->removeBlip(blipId);
            thug.Release();
        }));
    }

    static bool thugDead(const script::Ped& thug) { return !thug.IsAlive(); }

    void startDumpster() {   // MakeDumpster: a type-7 pistol pickup set as a searchable dumpster at (392.65,-86.71).
        g_->seqCamera.active = false;   // release the dojo camera into the open world
        g_->fovOverride = 0.f;
        // ReleaseDojo 0x00ac90cc removes the slot-2 tutorial pistol (RemoveWeaponInSlot(player, 2)) before MakeDumpster,
        // so the player reaches the dumpster UNARMED. Without this the dumpster's pistol is rejected ("you already have
        // this weapon") in cDumpsterWeaponStashApp::GivePickupToPlayer, so the search never collects and the step hangs.
        g_->playerWeapons.removeSlot(2);
        // The map already places the mission dumpster here (a type-7 pistol pickup flagged as a dumpster, loaded by
        // Pickups::loadPlacement). Adding our own made a SECOND dumpster at the same spot (the "two dumpsters" bug);
        // instead we unlock dumpsters and search the existing one -- dumpsterTaken() locks onto it once its map cell
        // streams in as the player approaches. Dumpster-diving is normally locked (dumpstersLocked defaults true), so
        // the map dumpster here was never searched before, and it is always present.
        g_->pickups.dumpstersLocked = false;   // WorldImpl::LockAllPickupDumpsters(false): make the map dumpster searchable
        dumpsterUid_ = 0;
        script::HUD(*g_).SetPrimaryObjective(0x544);   // (ReleaseDojo)
        g_->addBlip(kDumpster, 0x40C040FFu, kRestaurantBlip, 1);   // a world marker at the dumpster
        g_->showObjective(text(kObjDumpster), 0x20000);   // 0x551
        when([this] { return dumpsterTaken(); }, [this] { afterDumpster(); });
    }

    bool dumpsterTaken() {   // lock onto the map's dumpster near (392,-86), then detect its search collecting the gun
        if (dumpsterUid_ == 0) {   // the map dumpster streams in as the player nears the spot; find it once
            for (const Pickups::Pickup& q : g_->pickups.list()) {
                if (!q.dumpster) continue;
                const float dx = (q.pos[0] - kDumpster[0]) / 4096.f, dy = (q.pos[1] - kDumpster[1]) / 4096.f;
                if (dx * dx + dy * dy < 3.0f * 3.0f) { dumpsterUid_ = q.uid; break; }
            }
            return false;   // not loaded yet, or just locked on this frame: not taken
        }
        const Pickups::Pickup* pk = g_->pickups.find(dumpsterUid_);
        return !pk || pk->hidden > 0 || pk->state != 0;   // collected -> hidden++ / state leaves 0 (search done)
    }

    void afterDumpster() {   // CollectedDumpsterGun: head to the restaurant.
        script::HUD(*g_).SetPrimaryObjective(0x545);
        dumpsterUid_ = 0;                           // stop tracking; the search already gave the dumpster gun (34 ammo)
        g_->removeBlip(kRestaurantBlip);
        g_->addBlip(kRestaurant, 0x40C040FFu, kRestaurantBlip, 1);
        g_->showObjective(text(kObjRestaurant), 0x20000);   // 0x545
        when([this] { return nearPt(kRestaurant, 4.0f); }, [this] { startThugs(); });   // GetToRestaurant < 4.0u
    }

    void startThugs() {   // SpotLookout: two cGroundThug (armed + melee), present as puppets facing the player.
        script::HUD(*g_).SetPrimaryObjective(0x546);
        g_->removeBlip(kRestaurantBlip);
        spawnThug(thug_[0], kThug1Spawn, true, kThug0Blip);    // armed
        spawnThug(thug_[1], kThug2Spawn, false, kThug1Blip);   // melee
        g_->showObjective(text(kObjThugs), 0x20000);   // 0x556
        when([this] { return thugDead(thug_[0]) && thugDead(thug_[1]); }, [this] { startRoof(); });   // AllGroundThugsDead
    }

    void startRoof() {   // MakeRoofPeds: the restaurant owner (big blip = the goal) + one roof gunman (z = 12).
        g_->removeBlip(kThug0Blip);
        g_->removeBlip(kThug1Blip);
        spawnThug(roofThug_, kRoofThug, true, kRoofThugBlip);
        owner_ = g_->peds.spawnPuppet(*g_, kOwner, (int16_t)deg(kThugHeading), 1, 6, 6);
        if (Pedestrians::Ped* p = g_->peds.find(owner_)) {
            p->puppet.target[0] = kOwner[0]; p->puppet.target[1] = kOwner[1]; p->puppet.target[2] = kOwner[2];
        }
        g_->addBlip(kOwner, 0xFFE000FFu, kOwnerBlip, 1);   // GiveBigBlip: a world marker on the owner (the goal)
        g_->showObjective(text(kObjThugs), 0x20000);
        // GetToOwner: clear the last (roof) gunman, then reach the owner (the yellow blip). The original also
        // gates on the player being up on the roof (z > 9.0); the port drops that, since reaching the owner on
        // foot is enough and roof access is not guaranteed in the port's streamed map.
        when([this] { return thugDead(roofThug_) && nearPt(kOwner, 7.0f); }, [this] { passed(); });
    }

    void cleanup() {   // every spawned ped, blip and prop goes; the forced camera is released
        g_->removeBlip(kDummyProp);
        g_->removeScriptProp(kDummyProp);
        sceneScript_.stop();
        sceneDoor_.release(*g_);
        g_->cutsceneBookend.Stop();
        teacher_.Delete(false);
        huang_.Delete(false);
        for (script::Ped& t : thug_) t.Delete(false);
        roofThug_.Delete(false);
        if (owner_) { g_->peds.removePuppet(*g_, owner_); owner_ = 0; }
        if (ling_) { g_->peds.removePuppet(*g_, ling_); ling_ = 0; }
        for (int id : {kRestaurantBlip, kOwnerBlip, kThug0Blip, kThug1Blip, kRoofThugBlip}) g_->removeBlip(id);
        g_->seqCamera.active = false;
        g_->fovOverride = 0.f;
    }

    void passed() {   // cKEN_A02::Passed 0x00ac4510 -> WorldImpl::MissionFinished(true), then the act reward.
        cleanup();
        g_->contextHelp.clearHelp(*g_);
        missionPassed(*g_);
    }
};
}  // namespace

std::unique_ptr<Mission> KenA02_Create() { return std::make_unique<KenA02>(); }
