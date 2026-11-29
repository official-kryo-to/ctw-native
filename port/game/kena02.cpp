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
// WHAT THIS PORT DOES (reachable + testable): the melee tutorial core. It spawns the dummy as a world prop,
// drives the player's combat state through MeleeActionTracker (the port now generates the real roundhouse 0x197
// and fly-kick 0x19d anims, so the tracker classifies all three moves), shows the mission's own help text for
// each step, and advances punch(8) -> roundhouse(6) -> fly-kick(5), then passes the mission.
//
// NOT PORTED YET, and passed over here (documented, not faked):
//   - the forced dojo camera (cForceCam / SetForceCam): the ForceCamVolume brick is ported+tested but applying it
//     needs the camera eye/target -> yaw/pitch conversion and FOV plumbing; left out so the follow camera stays.
//   - the dummy's wobble reactions (cDummy::UpdateWobbler): needs the engine `fastsin` convention confirmed, so
//     the dummy is a static target here (the tutorial counts the player's move edges, not the dummy's damage).
//   - the weapon-switch and shoot-the-dummy tutorial steps (need a scripted pistol-give and prop-hit detection),
//     the dumpster pistol pickup (cDumpsterScene), the teacher ped and its intro/outro, the Ling scene
//     (MakePlayerFaceLing), the ground/roof thugs + cover combat segment, and the return to the restaurant.
//   - recording the save-game "mission passed" flag: the KEN_A02 mission-status index is not known from the
//     binary (kena01 uses SaveGame::kKenA01 = 37); the mission still passes and shows MISSION PASSED.
// The mission therefore passes after the fly-kick step (a deliberate truncation of the longer original).
#include "mission.h"
#include "game.h"
#include "meleeactions.h"
#include <cstdint>
#include <cmath>

namespace {
constexpr int32_t fx(float v) { return (int32_t)(v * 4096.f); }
constexpr int deg(int d) { return d * 0xB6; }   // SimpleMover::SetHeading takes degrees
enum { kDummyProp = 1 };                         // our ScriptProp id for the dojo training dummy

// cDummy::MakeDummy (SetUpMission): the training dummy, DynamicProp model 0x70, at (342.81, -94.93), heading 100.
const int32_t kDummy[3] = {fx(342.81f), fx(-94.93f), 0};
constexpr int kDummyHeading = 100;

// The dojo staging, from the binary (observations):
//   cTeacher::MakeTeacher 0x00ac47c4: the instructor ped (CreatePed ePedType 6, ePedSubType 8, SetMale(0),
//   SetTargetable(0), SetIdle(3)) at (330.88, -102.33) heading 80. Ported as a generic standing puppet (the
//   specific character model is not loadable through the port's puppet path, and there is no dialogue system).
//   SetupScene 0x00ac6d94: the player is sent to a mark by the dummy, (347.62, -93.88), then turned to face the
//   instructor (MakePlayerFaceLing 0x00ac6f20: TurnTo the same ped).
const int32_t kTeacher[3] = {fx(330.88f), fx(-102.33f), 0};
constexpr int kTeacherHeading = 80;
const int32_t kPlayerMark[3] = {fx(347.62f), fx(-93.88f), 0};

// cKEN_A02 .gxt string keys (E_KEN_A02.gxt via loadText; ids >= 0x52F are the mission's own strings).
enum {
    kObjIntro       = 0x548,   // DisplayObjective in SetUpMission
    kHelpPunch      = 0x52f,   // DisplayMissionHelpKey, punch step
    kHelpRoundhouse = 0x531,   // roundhouse step
    kHelpFlyKick    = 0x532,   // fly-kick step
};

// Tutorial thresholds (observations, each corroborated by two sites in the binary).
constexpr int kPunchTarget = 8;        // PlayerHasPunched cmp #8 / PunchesCanBePassed > 7
constexpr int kRoundhouseTarget = 6;   // PlayerDoneRoundhouse cmp #6 / RoundhouseCanBePassed > 5
constexpr int kFlyKickTarget = 5;      // PlayerDoneFlyingKick cmp #5 / FlyKicksCanBePassed cmp #5

class KenA02 : public Mission {
public:
    void start(Game& game) override {
        g_ = &game;
        loadText(game.dataDir, "KEN_A02");   // cKEN_A02::Init: InitMissionText("KEN_A02")
        setUpMission();
    }
    ~KenA02() override { if (g_) cleanup(); }   // dev-menu "Stop the mission" resets us without a pass

    // cMission +0x18 mission id. The concrete KEN_A02 id is not resolved from the binary, and this dev-launched
    // tutorial passes without the reward / level-lock path (the only consumer of id()), so a placeholder is
    // returned rather than inventing an id. (kena01 returns SaveGame::kKenA01Id = 0x3B1.)
    int id() const override { return -1; }

private:
    Game* g_ = nullptr;
    MeleeActionTracker melee_;   // the player combat-action detector cKEN_A02 reads (CountPunches/Roundhouse/FlyKicks)
    int base_ = 0;               // the counter baseline captured when the current step starts
    uint32_t teacher_ = 0;       // the instructor puppet's ped uid (cTeacher's ped)

    // cContextHelp::DisplayMissionHelpKey(id, true, frames, true): ids below 0x52F are E_MAIN.gxt's, the rest ours.
    void missionHelp(int id, unsigned frames) {
        g_->contextHelp.displayMissionHelpKey(*g_, id < 0x52F ? g_->mainText(id) : text(id), true, frames, true);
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
    }

    void setUpMission() {   // SetUpMission 0x00abe05c + SetupScene 0x00ac6d94: stage the dojo, then begin.
        // The training dummy (DynamicProp 0x70) and its blip.
        g_->scriptProps.push_back({kDummyProp, 0x70, {kDummy[0], kDummy[1], kDummy[2]},
                                   (uint16_t)deg(kDummyHeading), 0});
        g_->addBlip(kDummy, 0x40C040FFu, kDummyProp, 1);   // HUDImpl::AddBlip (a world marker on the dummy)

        // The instructor puppet, standing at its real position (cTeacher::MakeTeacher). It just watches; the
        // teacher's dialogue and the scripted camera beats live in relocated state pmfs the disassembly cannot
        // resolve, and the port has no subtitle system, so they are left out rather than invented.
        teacher_ = g_->peds.spawnPuppet(*g_, kTeacher, (int16_t)deg(kTeacherHeading), 1, 5, 5);
        for (auto& p : g_->peds.peds)
            if (p.uid == teacher_) {   // keep the puppet put (its goto target is its own spot)
                p.puppet.target[0] = kTeacher[0];
                p.puppet.target[1] = kTeacher[1];
                p.puppet.target[2] = kTeacher[2];
                break;
            }

        // SetupScene: put the player on his mark by the dummy and turn him to face the instructor (only on foot).
        if (g_->playerCar < 0 && !g_->player.dead) {
            g_->player.pos[0] = kPlayerMark[0];
            g_->player.pos[1] = kPlayerMark[1];
            g_->player.pos[2] = kPlayerMark[2];
            g_->player.placeOnGround(&g_->collision);
            const float dx = (float)(kTeacher[0] - kPlayerMark[0]), dy = (float)(kTeacher[1] - kPlayerMark[1]);
            g_->player.setHeading((int16_t)(std::atan2(dx, dy) * 10430.378f));   // Math::Get2DAngleFromTo convention
        }
        startPunch();   // the first step sets the objective line (SetPrimaryObjective 0x548 is per-step guidance here)
    }

    void startPunch() {   // SetUpPunching 0x00ac5554 -> CountPunches: WhenPunchObject, pass at >= 8.
        base_ = melee_.countPunches();
        missionHelp(kHelpPunch, 0x1C2);
        g_->showObjective(text(kHelpPunch), 0x20000);
        when([this] { return melee_.countPunches() - base_ >= kPunchTarget; }, [this] { startRoundhouse(); });
    }

    void startRoundhouse() {   // CountRoundhouse 0x00ac5e0c -> PlayerDoneRoundhouse, pass at >= 6.
        base_ = melee_.countRoundhouse();
        missionHelp(kHelpRoundhouse, 0x1C2);
        g_->showObjective(text(kHelpRoundhouse), 0x20000);
        when([this] { return melee_.countRoundhouse() - base_ >= kRoundhouseTarget; }, [this] { startFlyKick(); });
    }

    void startFlyKick() {   // CountFlyKicks 0x00ac631c -> PlayerDoneFlyingKick, pass at >= 5.
        base_ = melee_.countFlyKicks();
        missionHelp(kHelpFlyKick, 0x1C2);
        g_->showObjective(text(kHelpFlyKick), 0x20000);
        when([this] { return melee_.countFlyKicks() - base_ >= kFlyKickTarget; }, [this] { passed(); });
    }

    void cleanup() {   // the dummy, its blip and the instructor puppet go
        g_->removeBlip(kDummyProp);
        g_->removeScriptProp(kDummyProp);
        if (teacher_) { g_->peds.removePuppet(*g_, teacher_); teacher_ = 0; }
    }

    void passed() {   // SetStatePassed / Passed -> WorldImpl::MissionFinished(true). (Combat segment not ported.)
        cleanup();
        g_->contextHelp.clearHelp(*g_);
        g_->showWinLose(g_->mainText(0x5D), 0x5A);   // "MISSION PASSED" for 0x5A frames (no reward shown here)
        pass();
    }
};
}  // namespace

std::unique_ptr<Mission> KenA02_Create() { return std::make_unique<KenA02>(); }
