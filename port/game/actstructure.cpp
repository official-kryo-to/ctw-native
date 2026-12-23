// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "actstructure.h"
#include "game.h"
#include "script/world.h"
#include "sound.h"
#include <algorithm>
#include <cctype>

namespace {
// The missions in the order InitaliseMissionStructure's AddMission calls add them, which is the save's: the id, the
// script, the contact who gives it (0: an odd job or a random encounter, which has no act and no contact), whether it
// starts behind his door (SetMissionStartsInInterior), whether he wants something first (SetMissionBuyIn), and the
// missions to pass before it (AddPreReqForMission).
struct MissionInfo {
    uint16_t id;
    const char* script;
    uint16_t contact;
    bool interior, buyIn;
    uint16_t before[3];
};
constexpr MissionInfo job(uint16_t id) { return {id, "", 0, false, false, {}}; }
constexpr MissionInfo kTable[] = {
    job(0x337), job(0x336), job(0x338), job(0x339), job(0x33A), job(0x33B), job(0x33C), job(0x33D), job(0x33E),
    job(0x33F), job(0x340), job(0x341), job(0x342), job(0x343), job(0x344), job(0x345), job(0x346), job(0x347),
    job(0x348), job(0x34D), job(0x34E), job(0x34F), job(0x350), job(0x352), job(0x353), job(0x356), job(0x357),
    job(0x358), job(0x359), job(0x37C), job(0x37D), job(0x37E), job(0x37F), job(0x380), job(0x381), job(0x382),
    job(0x383),
    {0x3B1, "KEN_A01", 0x3A3, false, false, {}},
    {0x3B2, "KEN_A02", 0x3A3, true, false, {0x3BA}},
    {0x3B3, "KEN_A03", 0x3A3, true, false, {0x3BC}},
    {0x3B4, "KEN_A04", 0x3A3, false, false, {0x3B3}},
    {0x3B5, "KEN_A05", 0x3A3, false, true, {0x3B6, 0x3C1, 0x3CD}},
    {0x3B6, "KEN_A06", 0x3A3, true, false, {0x3B4}},
    {0x3B7, "KEN_A07", 0x3A3, true, false, {0x3B9}},
    {0x3B8, "KEN_A08", 0x3A3, false, false, {0x3B5}},
    {0x3B9, "KEN_A09", 0x3A3, false, false, {0x3B8, 0x3C3, 0x3D7}},
    {0x3BA, "KEN_A10", 0x3A3, true, false, {0x3B1}},
    {0x3BB, "KEN_A11", 0x3A3, true, false, {0x3B2}},
    {0x3BC, "KEN_A12", 0x3A3, true, false, {0x3BB}},
    {0x3BD, "KEN_B01", 0x3A3, true, false, {0x3D8}},
    {0x3BE, "KEN_B02", 0x3A3, true, false, {0x3DD}},
    {0x3D5, "HES_A01", 0x3A7, true, false, {0x3C2}},
    {0x3D6, "HES_A02", 0x3A7, true, false, {0x3B7, 0x3B2}},
    {0x3D7, "HES_A03", 0x3A7, true, true, {0x3D5}},
    {0x3D8, "HES_A04", 0x3A7, true, false, {0x3D6, 0x3B7}},
    {0x3D9, "HES_B01", 0x3A7, false, false, {0x3E5, 0x3E0, 0x3E9}},
    {0x3DA, "HES_B02", 0x3A7, false, false, {0x3DC}},
    {0x3DB, "HES_B03", 0x3A7, false, false, {0x3E7, 0x3E3, 0x3EB}},
    {0x3DC, "HES_B04", 0x3A7, true, false, {0x3D1}},
    {0x3DD, "HES_B05", 0x3A7, false, false, {0x3EC, 0x3E6}},
    {0x3DE, "HES_C01", 0x3A7, false, false, {0x3CB, 0x3D4}},
    {0x3DF, "HES_C01B", 0x3A7, false, false, {0x3DE}},
    {0x3BF, "JAO_A01", 0x3A5, true, false, {0x3B3}},
    {0x3C0, "JAO_A02", 0x3A5, true, false, {0x3BF}},
    {0x3C1, "JAO_A03", 0x3A5, false, false, {0x3C0}},
    {0x3C2, "JAO_A04", 0x3A5, false, false, {0x3B5}},
    {0x3C4, "JAO_B01", 0x3A5, false, false, {0x3BD}},
    {0x3C6, "JAO_B03", 0x3A5, false, false, {0x3C8}},
    {0x3C9, "JAO_B06", 0x3A5, true, false, {0x3C6}},
    {0x3CA, "JAO_C02", 0x3A5, false, false, {0x3BE}},
    {0x3CB, "JAO_C02B", 0x3A5, false, false, {0x3CA}},
    {0x3C3, "JAO_A05", 0x3A4, true, false, {0x3C2, 0x3CE}},
    {0x3C5, "JAO_B02", 0x3A4, true, false, {0x3C4, 0x3D0}},
    {0x3C7, "JAO_B04", 0x3A4, true, false, {0x3C9, 0x3D2}},
    {0x3C8, "JAO_B05", 0x3A4, true, false, {0x3C5}},
    {0x3EC, "JAO_B07", 0x3A4, true, false, {0x3E2}},
    {0x3CC, "ZHO_A01", 0x3A6, true, true, {0x3C0, 0x3B4}},
    {0x3CD, "ZHO_A02", 0x3A6, true, false, {0x3CF}},
    {0x3CE, "ZHO_A03", 0x3A6, false, false, {0x3B5}},
    {0x3CF, "ZHO_A04", 0x3A6, true, false, {0x3CC}},
    {0x3D0, "ZHO_B01", 0x3A6, true, false, {0x3D3}},
    {0x3D1, "ZHO_B02", 0x3A6, false, false, {0x3C8}},
    {0x3D2, "ZHO_B03", 0x3A6, false, false, {0x3D1, 0x3DA}},
    {0x3D3, "ZHO_B04", 0x3A6, true, false, {0x3BD}},
    {0x3D4, "ZHO_C01", 0x3A6, true, false, {0x3BE}},
    {0x3E4, "BIK_B01", 0x3AA, true, true, {0x3C7}},
    {0x3E5, "BIK_B02", 0x3AA, true, false, {0x3E4}},
    {0x3E6, "BIK_B03", 0x3AA, false, false, {0x3DB}},
    {0x3E7, "BIK_B04", 0x3AA, false, false, {0x3E1, 0x3EA}},
    {0x3E8, "KOR_B01", 0x3AC, false, false, {0x3C7}},
    {0x3E9, "KOR_B02", 0x3AC, false, false, {0x3E8}},
    {0x3EA, "KOR_B03", 0x3AC, false, false, {0x3D9}},
    {0x3EB, "KOR_B04", 0x3AC, false, false, {0x3EA}},
    {0x3E0, "MOB_B01", 0x3A8, false, false, {0x3E8}},
    {0x3E1, "MOB_B02", 0x3A8, true, false, {0x3D9}},
    {0x3E2, "MOB_B03", 0x3A8, true, false, {0x3DB}},
    {0x3E3, "MOB_B04", 0x3A8, false, false, {0x3E1}},
    {0x3EE, "XIN_01", 0x3ED, false, false, {0x3B1}},
    {0x3EF, "XIN_02", 0x3ED, false, false, {0x3EE}},
};
static_assert(sizeof kTable / sizeof *kTable == ActStructure::kMissions, "InitaliseMissionStructure adds 99 missions");
static_assert(kTable[ActStructure::kMission3B2].id == 0x3B2 && kTable[ActStructure::kMission3B4].id == 0x3B4 &&
              kTable[ActStructure::kMission3B5].id == 0x3B5 && kTable[ActStructure::kMission3C7].id == 0x3C7 &&
              kTable[SaveGame::kKenA01].id == SaveGame::kKenA01Id, "the save's places");

// A contact's positions (cContact::AddPos): where his missions start in the open, his door, and the place in
// front of it for those that start indoors; each row holds from its mission's passing on.
// Not ported: the rows of the contacts 0x3A4, 0x3A6 to 0x3A8, 0x3AA, 0x3AC and 0x3ED (no mission of theirs is in the port;
// a contact's rows come with his first one, and until then his missions get no launcher)
struct ContactRow { uint16_t mission; MissionLauncher::Place start, door, inside; };
constexpr ContactRow kKenny[] = {
    {0xFFFF, {{1368883, -225730, 0}, 90}, {{1333780, -244121, 0}, 0}, {{1335214, -232652, 0}, 180}},
    {0x3B6, {{-574668, 911523, 0}, 45}, {{-613785, 919961, 0}, 90}, {{-603463, 919961, 0}, -90}},
    {0x3BD, {{-6186598, 2095226, 20480}, 90}, {{-6172917, 2098298, 20480}, 270}, {{-6186598, 2095226, 20480}, 90}},
};
constexpr ContactRow kContact3A5[] = {
    {0xFFFF, {{274309, 563814, 0}, 210}, {{313958, 593920, 0}, 180}, {{313958, 584499, 0}, 0}},
    {0x3C1, {{-5993922, 4085022, 0}, 220}, {{-6025216, 4188446, 2048}, 180}, {{-6025912, 4175749, 0}, 0}},
    {0x3C2, {{-7904501, -4892426, 0}, 220}, {{-7906344, -4796334, 0}, 0}, {{-7904501, -4892426, 0}, 220}},
    {0x3C4, {{274309, 563814, 0}, 210}, {{313958, 593920, 0}, 180}, {{313958, 584499, 0}, 0}},
    {0x3C6, {{-5411840, -3921100, 0}, 180}, {{-5411962, -3931996, 0}, 0}, {{-5411840, -3921100, 0}, 180}},
    {0x3C9, {{-1047715, -3382272, 0}, 160}, {{-1059307, -3381944, 0}, 270}, {{-1047715, -3382272, 0}, 160}},
};
struct Contact { uint16_t id; const ContactRow* rows; int count; };
constexpr Contact kContacts[] = {{0x3A3, kKenny, 3}, {0x3A5, kContact3A5, 6}};
static_assert(sizeof kContacts / sizeof *kContacts == ActStructure::kContactsPorted, "each contact has his current row");
constexpr int kLauncherBlip = 0x7F02;   // the launchers' ids from here on, among Game::blips

const Contact* contactOf(int id, int& index) {
    for (index = 0; index < (int)(sizeof kContacts / sizeof *kContacts); ++index)
        if (kContacts[index].id == id) return &kContacts[index];
    return nullptr;
}

// cGXTFile::GetString(id, &number): the text with its number tag filled in ("%d" of the argument's first halfword)
std::u16string withNumber(const std::u16string& text, uint16_t number) {
    std::u16string out;
    for (char16_t c : text) {
        if (c != 0xFEFE) { out += c; continue; }
        for (char d : std::to_string(number)) out += (char16_t)d;
    }
    return out;
}
}  // namespace

// cPreReqManager::AddPreReq: three at the most
void ActStructure::PreReqs::add(int mission) { if (count <= 2) id[count++] = (uint16_t)mission; }

// cPreReqManager::RemovePreReq
void ActStructure::PreReqs::remove(int mission) {
    if (!count) return;
    for (uint16_t& i : id) if (i == mission) { i = kNone; --count; return; }
}

// cPreReqManager::GetNextPreReqMission
int ActStructure::PreReqs::next() const { return id[0] != kNone ? id[0] : id[1] != kNone ? id[1] : id[2]; }

ActStructure::ActStructure() { setupPreReqs(); }

void ActStructure::setupPreReqs() {
    for (int i = 0; i < kMissions; ++i) {
        preReqs_[i] = {};
        for (uint16_t b : kTable[i].before) if (b) preReqs_[i].add(b);
    }
}

// From cActStructure::Reset: nothing is running or asked for, the contacts are at their first positions, and the cap
// is four stars, handed to the player at once (ScriptPlayer::SetMaxWantedLevel(4)). The missions wait for the ones
// before them again (InitaliseMissionStructure); their statuses are the save's.
// Not ported: the rest of cActStructure::Reset (the end game's flags +2, +3 and +5)
void ActStructure::reset(Game& game) {
    for (MissionLauncher& l : launchers_) l.setup(game, false, false);
    titler_.stop();
    setupPreReqs();
    onMission_ = autoSave_ = replay_ = running_ = story_ = false;
    state_ = launcherCount_ = 0;
    request_ = kNone;
    for (int& row : contactRow_) row = 0;
    maxWantedLevel_ = 4;
    game.wanted.setMaxLevel(maxWantedLevel_);
}

void ActStructure::initialise(Game& game, bool story) {
    reset(game);
    running_ = true;
    story_ = story;
}

int ActStructure::slotOf(int id) {
    for (int i = 0; i < kMissions; ++i) if (kTable[i].id == id) return i;
    return -1;
}

std::string ActStructure::nameOf(int id) {
    std::string name;
    const int slot = slotOf(id);
    if (slot >= 0) for (const char* c = kTable[slot].script; *c; ++c) if (*c != '_') name += (char)std::tolower(*c);
    return name;
}

// WorldImpl::GetCurrentMissionTriggerPos: where the running mission starts in the open (its contact's current position), the
// origin without a mission, and half a unit north of it for a contact that is not on the list
// (cContactManager::GetCurrentPosForContact).
// Not ported: the positions of the contacts kContacts leaves out (their rows come with their first mission); a mission of
// theirs reads as one without a contact here.
void ActStructure::missionTrigger(int mission, int32_t out[3]) const {
    out[0] = out[1] = out[2] = 0;
    const int slot = slotOf(mission);
    if (slot < 0) return;
    int c;
    const Contact* contact = contactOf(kTable[slot].contact, c);
    if (contact) std::copy(contact->rows[contactRow_[c]].start.pos, contact->rows[contactRow_[c]].start.pos + 3, out);
    else out[1] = 0x800;
}

// cActStructure::IsMissionAvailable
bool ActStructure::isMissionAvailable(int id) const {
    const int slot = slotOf(id);
    return slot >= 0 && !preReqs_[slot].count;
}

// cActStructure::IsMissionPassed
bool ActStructure::isMissionPassed(const Game& game, int id) {
    const int slot = slotOf(id);
    return slot >= 0 && game.saveGame.isMissionPassed(slot);
}

void ActStructure::setStatus(Game& game, int slot, int status) {
    game.saveGame.setMissionPassed(slot, status, game.stats.data());
}

// cContact::CompleteMission, for every contact: the last row of that mission past the current one
void ActStructure::completeContacts(int id) {
    for (size_t c = 0; c < sizeof kContacts / sizeof *kContacts; ++c)
        for (int row = 0; row < kContacts[c].count; ++row)
            if (kContacts[c].rows[row].mission == id && row > contactRow_[c]) contactRow_[c] = row;
}

// cActStructure::PassMission: what it needed is passed with it, nothing waits for it any more, and what it unlocks
void ActStructure::passMission(Game& game, int id) {
    const int slot = slotOf(id);
    if (slot < 0) return;
    if (!game.saveGame.isMissionPassed(slot)) {
        completeContacts(id);
        setStatus(game, slot, kPassed);
        while (preReqs_[slot].count) passMission(game, preReqs_[slot].next());
    }
    for (PreReqs& p : preReqs_) p.remove(id);
    doLevelLocks(game, id);
}

// From cActStructure::DoLevelLocks: the buildings that change with the mission, the first safehouse for nothing once
// KEN_A01 is passed (WorldImpl::PurchaseSafehouse), and the map's dumpsters with KEN_A02.
// Not ported: the rest of cActStructure::DoLevelLocks (the gate of mission 0x3EB, the Ammu-Nation's and the context
// help's unlocks, the missions' emails, the gang turf, the two dealers, the trade stats app and the GPS lock of
// mission 0x3B3, and the end game after 0x3DF: the port has none of these systems' unlocks)
void ActStructure::doLevelLocks(Game& game, int id) {
    game.scriptSwaps.missionPassed(game, id);
    if (id == SaveGame::kKenA01Id || isMissionPassed(game, SaveGame::kKenA01Id)) game.safehouses.purchase(game, 0, true);
    if (id == 0x3B2) game.pickups.dumpstersLocked = false;
}

// From cActStructure::LoadSaveInfo: each mission's prerequisites from the save (cMission::LoadSaveInfo), and for one
// that is passed its buildings and the contacts' positions.
// A save the port wrote before it had this table has zeros there, where a written one has 0xFFFF for each absent
// mission: such a save's missions keep the table's, less the ones it has as passed.
// Not ported: the rest of cActStructure::LoadSaveInfo (the gate of mission 0x3EB, and +2: the end game, 0x3DF, seen)
void ActStructure::loadSaveInfo(Game& game) {
    uint16_t ids[3];
    game.saveGame.missionPreReqs(0, ids);
    const bool written = ids[0] != 0;
    for (int slot = 0; slot < kMissions; ++slot) {
        if (written) preReqs_[slot].count = game.saveGame.missionPreReqs(slot, preReqs_[slot].id);
        if (!game.saveGame.isMissionPassed(slot)) continue;
        if (!written) for (PreReqs& p : preReqs_) p.remove(kTable[slot].id);
        game.scriptSwaps.missionPassed(game, kTable[slot].id);
        completeContacts(kTable[slot].id);
    }
}

// cActStructure::UpdateSaveInfo (the statuses are in the save already)
void ActStructure::updateSaveInfo(Game& game) {
    for (int slot = 0; slot < kMissions; ++slot) game.saveGame.setMissionPreReqs(slot, preReqs_[slot].count, preReqs_[slot].id);
}

// From cActStructure::DoRewardForMission: the cash a mission pays the first time. Four random encounters pay by how
// far the player got with that character.
// Not ported: the rest of cActStructure::DoRewardForMission (the commodities of missions 0x3BD, 0x3C4, 0x3D2 and
// 0x3E5, PDAImpl::AddCommodityToStashInventory: the port has no stash; those pay nothing)
int32_t ActStructure::rewardFor(const Game& game, int id) {
    switch (id) {
    case 0x3B1: case 0x3B2: case 0x3B4: case 0x3B6: case 0x3B8: case 0x3BA: case 0x3BB: case 0x3BC: case 0x3BF: return 0x32;
    case 0x3C0: return 0x64;
    case 0x3C1: case 0x3CC: case 0x3CF: return 0x96;
    case 0x3C2: case 0x3CD: case 0x3D1: case 0x3D8: case 0x3DB: case 0x3DC: case 0x3DD: case 0x3E9: case 0x3EA:
    case 0x3EE: case 0x3EF: return 0xC8;
    case 0x3C9: case 0x3E0: case 0x3E2: return 0xFA;
    case 0x3C3: case 0x3CE: return 0x12C;
    case 0x3B9: return 0x190;
    case 0x3E7: return 0x1F4;
    case 0x3C5: return 0x2BC;
    case 0x3D0: return 0x3E8;
    case 0x3E3: return 0x5DC;
    case 0x3EB: return 0x9C4;
    case 0x3DE: return 0x1388;
    case 0x37D: return 0x14;
    case 0x37F: return 0x4B;
    case 0x381: return 0xA;
    case 0x37C: return game.saveGame.randomEncounter(0) == 1 ? 0x32 : 0;
    case 0x37E: return game.saveGame.randomEncounter(2) == 1 ? 0x64 : 0;
    case 0x380: {
        const int stage = game.saveGame.randomEncounter(4);
        return stage == 1 ? 0xFA : stage == 2 ? 0x1F4 : 0;
    }
    case 0x382: return game.saveGame.randomEncounter(6) == 1 ? 0xC8 : 0;
    default: return 0;
    }
}

// From cActStructure::UnloadCurrentMission, reached by WorldImpl::MissionFinished. Passed: PassMission (0x3CB and
// 0x3DF, a mission's second part, pass their first as well), the player is not wanted any more, "MISSION PASSED" with
// the reward under it or, with none or on a replay, the script's own line. Failed: "MISSION FAILED" and why. The two
// message kinds 1 and 2 show their own text; 1 (and 5) is not counted as a failure. Passed with the plain message,
// WorldImpl::MissionFinished plays the jingle.
// The script itself is released by the game once it has finished (Game::tick).
// Not ported: the rest of cActStructure::UnloadCurrentMission (cMissionRestarter::Start, the offer to try a failed
// mission again; the replay levels' EndMissionReplay, the ambient trucks, the ped types' friends and the mission field
// of the PDA: the port has none of them)
int32_t ActStructure::missionFinished(Game& game, int id, bool passed, int message, const std::u16string& reason) {
    int32_t cash = 0;
    if (passed) {
        if (id == 0x3CB || id == 0x3DF) {
            passMission(game, id);
            id = id == 0x3CB ? 0x3CA : 0x3DE;
        }
        passMission(game, id);
        game.wanted.scriptSetLevel(0, false, true, true);
        if (message == kPlain) {
            cash = replay_ ? 0 : rewardFor(game, id);
            if (cash) {
                game.hudText.displayWinLose(game.mainText(0x5D), withNumber(game.mainText(0x5E), (uint16_t)cash), 5, 0x32,
                                            true, true, true);
                game.giveMoney((uint32_t)cash);
            } else {
                game.hudText.displayWinLose(game.mainText(0x5D), reason, 5, 0x5A, true, true, false);
            }
        }
        game.stats.incMissionsPassed();
        game.saveGame.setLastMissionPassed(id);
        autoSave_ = true;
    } else {
        game.contextHelp.clearHelp(game);
        if (message == kPlain || message == kMessage3)
            game.hudText.displayWinLose(game.mainText(0x5C), reason, 5, 0x46, true, true, false);
        if ((message & ~4) != kMessage1) game.stats.incMissionsFailed();
    }
    if (message == kMessage1 || message == kMessage2)
        game.hudText.displayWinLose(game.mainText(message == kMessage1 ? 0x60 : 0x61), reason, 3, 0x32, true, true, false);
    if (passed && message == kPlain) TheSound().playResident(0x262, 0x7F);   // cAudioManager::PlayMissionComplete
    return cash;
}

// From cActStructure::SetOnMission, and the same lines in LaunchMission: the flag at +1; going on a mission the
// safehouses are told (WorldImpl::SetSafehouseOnMission(true)) and the contact halos are switched off, which leaves
// +0x2E10 at 1, so the defaults and the halos are given again when the mission is over.
// Not ported: the rest of cActStructure::SetOnMission (the utility garages' and nearest safehouse's blips, the
// ambient car and foot missions suspended, the ambient trucks, the trip taxi and the routes to the mission markers:
// the port has none of them)
void ActStructure::setOnMission(Game& game, bool on) {
    onMission_ = on;
    if (!on) { replay_ = false; return; }
    game.safehouses.setOnMission(game, true);
    switchContactHalos(game, false);
}

// From cActStructure::LaunchMission, for a mission whose script Game::startMission has made. A mission launched out of
// its turn (the dev menu, --mission) passes the ones before it, as in the original.
// (A mission already passed is a replay here: it keeps its status and pays nothing.)
// The trip skip learns of the try and its help is triggered; then cMission::Launch has the brief start anew with the
// mission's name, whose text has the mission's id (not for the second parts, which go on in the first's).
// Not ported: the rest of cActStructure::LaunchMission (the restarter's Stop, the player made visible, the GPS
// route switched off, the odd jobs' medals, passing a mission without playing it and the warp to its place,
// WarpToMissionPos: nothing in the port asks for them)
void ActStructure::launchMission(Game& game, int id) {
    setOnMission(game, true);
    const int slot = slotOf(id);
    if (slot < 0) return;
    game.saveGame.setLastMissionPlayed(id);
    game.tripSkip.launchMission(id);
    game.contextHelp.triggerTripSkipHelp(game);
    if (id != 0x3CB && id != 0x3DF) game.hudText.brief.setTitle(game.mainText(id));
    replay_ = game.saveGame.isMissionPassed(slot);
    if (replay_) return;
    while (preReqs_[slot].count) passMission(game, preReqs_[slot].next());
    if (kTable[slot].buyIn) return;   // (WasBuyInSuccessful: no buy-in can be done yet)
    if (id < 0x345 || id > 0x347) game.stats.incMissionRetries();
    setStatus(game, slot, kLaunched);
}

// From cActStructure::RequestMission: a story mission's player is healthy and unwanted (the second parts 0x3CB and
// 0x3DF, and the odd jobs but 0x34D to 0x356, only give the controls back), and the mission waits for the next update.
// Not ported: the rest of cActStructure::RequestMission (StopStreamedAmbients: the port streams no ambient scripts)
void ActStructure::requestMission(Game& game, int id) {
    const int slot = slotOf(id);
    const bool job = slot < 0 || !kTable[slot].contact;
    if (job ? (uint32_t)id - 0x357u <= 0xFFFFFFF5u : id == 0x3CB || id == 0x3DF) {
        game.cutscene = game.scriptCutscene = false;   // EnableControls(true)
    } else if (!job) {
        game.player.setHealth(0xFF);
        game.wanted.scriptSetLevel(0, false, true, true);
    }
    request_ = id;
}

// (cMissionLauncher::Launch's titler: one for all the launchers, as the original's at +0x4770)
void ActStructure::showTitle(Game& game, int id) { titler_.show(game, id); }

// From cActStructure::Update: with no mission active (WorldImpl::IsMissionActive: a mission script loaded, or the
// flag at +1), in the story KEN_A01 is started again until it is passed, once a death or arrest has been seen to; else
// the world's defaults and the halos (state 1), then the save told and written if it is set to (state 2). A requested
// mission is launched.
// Not ported: the rest of cActStructure::Update (the end game after 0x3DF, CheckOJRewards, the environment overlay
// after the first mission, SetDeathArrestOverride: KEN_A01 waits for the hospital or the station to be over)
// A Game whose structure was not initialised (one with a mission of its own) has no halos: its defaults are given
// every frame no mission runs, as the original gives them every frame until the halos are placed.
void ActStructure::update(Game& game) {
    for (int i = 0; i < launcherCount_; ++i) launchers_[i].tick(game);
    if (game.mission || onMission_) return;
    if (running_ && story_ && !isMissionAvailable(0x3BA) && request_ != SaveGame::kKenA01Id) {
        if (game.deathArrestExecuted()) return;
        request_ = SaveGame::kKenA01Id;
    } else if (request_ == kNone) {
        if (state_ <= 1) resetWorldDefaults(game);
        if (state_ == 2) {
            updateSaveInfo(game);
            if (autoSave_ && game.saveGame.autoSaveEnabled()) {   // DoAutoSave: SaveGameImpl::QuickSave(-1, false)
                game.saveGame.setCurrentSafehouse(game.safehouses.nearestOwned(game, false));
                game.saveGame.saveCurrent(game, -1, false, false);
            }
            autoSave_ = false;
            state_ = 4;
        }
    }
    if (request_ == kNone) return;
    const int id = request_;
    request_ = kNone;
    game.startMission(nameOf(id));
}

// From cActStructure::SwitchContactHalos: every launcher off, then one for each mission that is available and not
// passed, ten at the most. A contact's launcher is not placed while the player stands within 4 units of it (the
// caller asks again next frame). Returns whether all of them are.
// From cMission::IsAvailable: a mission of an act with nothing left to pass before it.
// Not ported: the rest of cMission::IsAvailable (cScriptEmailManager: some missions also wait for an email to be read,
// and 0x3EE for its two lions and email 0x5BC, so 0x3EE is never offered).
// Not ported: the rest of cActStructure::SwitchContactHalos (the launcher of a mission the port has no script for or
// whose contact's places it does not have, which takes no launcher's place; SetupTradeInfo, what a buy-in asks for)
bool ActStructure::switchContactHalos(Game& game, bool on) {
    for (MissionLauncher& l : launchers_) l.setup(game, false, false);
    state_ = 1;
    launcherCount_ = 0;
    if (!on) return true;
    bool placed = true;
    for (int slot = 0; slot < kMissions && launcherCount_ < kLaunchers; ++slot) {
        const MissionInfo& m = kTable[slot];
        if (!m.contact || preReqs_[slot].count || m.id == 0x3EE || game.saveGame.isMissionPassed(slot)) continue;
        int c;
        const Contact* contact = contactOf(m.contact, c);
        if (!contact || !Mission_Has(nameOf(m.id))) continue;
        const ContactRow& row = contact->rows[contactRow_[c]];   // cContactManager::GetCurrentPosForContact
        const MissionLauncher::Place& at = m.interior ? row.inside : row.start;
        MissionLauncher& launcher = launchers_[launcherCount_];
        int32_t p[3];
        game.focus(p);
        const int64_t dx = (int64_t)p[0] - at.pos[0], dy = (int64_t)p[1] - at.pos[1];
        if (dx * dx + dy * dy <= (int64_t)0x4000 * 0x4000) placed = false;
        else {
            launcher.define(kLauncherBlip + launcherCount_, at, row.door, m.id, m.contact, m.interior);
            launcher.setup(game, true, m.buyIn && game.saveGame.missionStatus(slot) == kNew);
        }
        ++launcherCount_;
    }
    return placed;
}

// From cActStructure::ResetWorldDefaults (state 1 or below): the safehouses are off the mission; the cap is six stars
// with mission 0x3C7 passed (status 3), else five with mission 0x3B5 passed, else what it was, and the player gets it
// (ScriptPlayer::SetMaxWantedLevel); crimes are worth their full points again (ScriptPlayer::SetWantedMultiplier(100))
// and the hotwire's time limit is no longer held back (ScriptPlayer::SuppressHotwireTimelimit(false)). The map's
// dumpsters are locked until mission 0x3B2 is passed (WorldImpl::LockAllPickupDumpsters(1 & ~IsMissionPassed(0x3B2))).
// Not ported: the rest of cActStructure::ResetWorldDefaults (cops arresting at every level, the ambient car and
// foot missions, the context help released once mission 0x3BA has no prerequisites left, the emergency services,
// ambient criminals, trucks and accidents, the trip taxi, the utility garages (locked by missions 0x3BA
// and 0x3DC), DisableSafehouses(false), the gates, the death and arrest override dropped with mission 0x3B1 passed,
// the hotwire lock, the sinking-car minigame's
// auto start, the GPS routes, the stock market, dealers, molotovs, toll booths, the building swap of
// group 13, the petrol station's blip after 0x3B4, the Ammu-Nation app
// before 0x3BF, the GPS lock by missions 0x3B3 and 0x3B1, the PDA tutorial by email 0x537 and mission 0x3BC, the
// Social Club unlocks: each needs its own system in the port, or its own check against
// the listing; this is the wanted cap)
void ActStructure::resetWorldDefaults(Game& game) {
    script::World(game).SetAllMissionGaragesLocked();
    game.safehouses.setOnMission(game, false);
    if (game.saveGame.isMissionPassed(kMission3C7)) maxWantedLevel_ = 6;
    else if (game.saveGame.isMissionPassed(kMission3B5)) maxWantedLevel_ = 5;
    game.wanted.setMaxLevel(maxWantedLevel_);
    game.exitCarDisabled = false;   // SetDisableExitCar(false)
    script::ScriptPlayer{game}.SetIgnoredBy(false, false);
    game.tripSkip.deactivate(game);
    game.wanted.setMultiplier(0x64);
    const script::WorldImpl world = script::World(game);
    world.SetCopDensity(100);
    world.SetAmbientCopPercentageMultiplier(100);
    world.SetPedDensity(100);
    world.SetCarDensity(100);
    for (int type : {0, 3, 5, 7, 8, 0xB, 0xC, 0xF, 0x12, 0x13}) world.SetGangDensity(type, 100, 100);
    game.suppressHotwireTimer = false;
    game.allowSinkingCarAutoStart = true;
    game.pickups.dumpstersLocked = !game.saveGame.isMissionPassed(kMission3B2);
    if (running_ && switchContactHalos(game, true)) state_ = 2;   // (the last of it)
}

int32_t Mission::missionPassed(Game& game, const std::u16string& reason, int message) {
    rewardCash_ = game.actStructure.missionFinished(game, id(), true, message, reason);
    pass();
    return rewardCash_;
}

void Mission::missionFailed(Game& game, const std::u16string& reason, int message) {
    game.actStructure.missionFinished(game, id(), false, message, reason);
    fail();
}
