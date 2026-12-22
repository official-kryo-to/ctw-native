// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "savegame.h"
#include "game.h"
#include "os/datafile.h"
#include "os/os.h"
#include <cstdio>
#include <cstring>
#include <ctime>

namespace {
template <class T> T get(const uint8_t* d, int at) { T v; std::memcpy(&v, d + at, sizeof v); return v; }
template <class T> void put(uint8_t* d, int at, T v) { std::memcpy(d + at, &v, sizeof v); }
// gVersionstr, copied into the header (__strcpy_chk into 0x20 bytes)
constexpr char kVersion[] = " 3.0 (11:11:11 02/10/15)";
static_assert(sizeof(StatsData) <= 0x2A0, "the stats section");
}

std::string SaveGame::fileName(int slot) {
    char name[32];
    std::snprintf(name, sizeof name, "savegame%d", slot);
    return name;
}

uint32_t SaveGame::word(int at, int bit) const { return get<uint32_t>(data_, at + (bit >> 5) * 4); }

void SaveGame::setBit(int at, int bit, bool on) {
    const int w = at + (bit >> 5) * 4;
    const uint32_t m = 1u << (bit & 31);
    put<uint32_t>(data_, w, (get<uint32_t>(data_, w) & ~m) | (on ? m : 0));
}

bool SaveGame::init(const std::string& dataDir) {
    std::vector<uint8_t> t;
    const bool ok = Data_ReadAll(dataDir + "/save_tables.bin", t) && t.size() == 8 + 2 * sizeof tableA_ &&
                    !std::memcmp(t.data(), "CTWSAVE1", 8);
    if (ok) {
        std::memcpy(tableA_, t.data() + 8, sizeof tableA_);
        std::memcpy(tableB_, t.data() + 8 + sizeof tableA_, sizeof tableB_);
    }
    loaded_ = false;
    autoLoad_ = true;
    slot_ = -1;
    defaults();
    return ok;
}

// the memset and the values ClearCurrentSaveData (and Init, and Load without a save) put in
void SaveGame::defaults() {
    std::memset(data_, 0, sizeof data_);
    std::memset(data_ + 0xC1D, 0x80, 8);
    put<uint16_t>(data_, 0xB82, 0x3B1);                    // (script +0x70A: KEN_A01's id)
    data_[0xF4] = 0x7F;                                    // health
    put<uint64_t>(data_, 0x50, 0x00000020C80A0552ULL);     // the settings
    put<uint64_t>(data_, 0x58, 0x0022001A00000005ULL);
    put<uint16_t>(data_, 0x60, 0x1D);
    for (int i = 0; i < 26; ++i) {   // ten bits each, three to a word
        const int at = (i / 3) * 4, shift = (i % 3) * 10;
        const uint32_t m = 0x3FFu << shift;
        put<uint32_t>(data_, 0x178 + at, (get<uint32_t>(data_, 0x178 + at) & ~m) | (tableA_[i] & 0x3FF) << shift);
        put<uint32_t>(data_, 0x19C + at, (get<uint32_t>(data_, 0x19C + at) & ~m) | (tableB_[i] & 0x3FF) << shift);
    }
}

void SaveGame::clearCurrentSaveData(Game& game, bool restoreIt) {
    loaded_ = false;
    defaults();
    std::memset(&game.stats.data(), 0, sizeof(StatsData));   // (the stats are the data's)
    if (restoreIt) restore(game);
}

bool SaveGame::slotHeader(int slot, uint8_t header[0x44]) {
    slot_ = (int8_t)slot;
    void* f = nullptr;
    if (OS_FileOpen(OS_AREA_DOCUMENTS, &f, fileName(slot).c_str(), OS_FILE_READ) != OS_OK) return false;
    const bool ok = OS_FileSize(f) >= 0x44 && OS_FileRead(f, header, 0x44) == OS_OK &&
                    get<uint16_t>(header, 0) == 0x1D && get<uint16_t>(header, 2) == 0xDB0;
    OS_FileClose(f);
    return ok;
}

bool SaveGame::loadSlot(int slot) {
    slot_ = (int8_t)slot;
    void* f = nullptr;
    if (OS_FileOpen(OS_AREA_DOCUMENTS, &f, fileName(slot).c_str(), OS_FILE_READ) != OS_OK) return false;
    OS_FileRead(f, data_, kSize);   // (sysFRead: what it reads is taken as it is)
    OS_FileClose(f);
    return true;
}

bool SaveGame::load(Game& game, int slot) {
    autoLoad_ = false;
    if (slot == -1) {
        uint8_t a[0x44]{}, b[0x44]{};
        const bool hasA = slotHeader(0, a), hasB = slotHeader(1, b);
        if (!hasA && !hasB) {   // "NO SAVE TO AUTOLOAD"
            loaded_ = false;
            defaults();
            std::memset(&game.stats.data(), 0, sizeof(StatsData));
            restore(game);
            return false;
        }
        slot = 0;
        if (!hasA) slot = 1;
        else if (hasB) {   // the newer: the year, month, day, hour, minute, then the second (later wins)
            for (int at = 0x28; at < 0x40; at += 4) {
                const int32_t x = get<int32_t>(a, at), y = get<int32_t>(b, at);
                if (x != y || at == 0x3C) { slot = at == 0x3C ? (x < y ? 1 : 0) : (x <= y ? 1 : 0); break; }
            }
        }
    }
    slot_ = (int8_t)slot;
    if (loadSlot(slot)) {
        loaded_ = true;
        std::memcpy(&game.stats.data(), data_ + kStats, sizeof(StatsData));
        restore(game);
        return true;
    }
    loaded_ = false;
    defaults();
    std::memset(&game.stats.data(), 0, sizeof(StatsData));
    restore(game);
    return false;
}

void SaveGame::tryAutoLoad(Game& game) {
    if (loaded_) return;
    if (autoLoad_) load(game, -1);
    else {   // a new game keeps the autosave's setting and slot (bits 26 and 25 of the settings)
        const uint64_t kept = get<uint64_t>(data_, 0x50) & (3ULL << 25);
        clearCurrentSaveData(game, true);
        put<uint64_t>(data_, 0x50, (get<uint64_t>(data_, 0x50) & ~(3ULL << 25)) | kept);
    }
    autoLoad_ = true;
}

void SaveGame::writeHeader() {
    put<uint16_t>(data_, 0, 0x1D);
    put<uint16_t>(data_, 2, 0xDB0);
    put<uint16_t>(data_, 4, 0x52E);
    put<uint16_t>(data_, 6, 0x5CE);
    std::memset(data_ + 8, 0, 0x20);
    std::memcpy(data_ + 8, kVersion, sizeof kVersion);
    const std::time_t now = std::time(nullptr);
    const std::tm* t = std::localtime(&now);   // getDate
    put<int32_t>(data_, 0x28, t->tm_year + 1900);
    put<int32_t>(data_, 0x2C, t->tm_mon + 1);
    put<int32_t>(data_, 0x30, t->tm_mday);
    put<int32_t>(data_, 0x34, t->tm_hour);
    put<int32_t>(data_, 0x38, t->tm_min);
    put<int32_t>(data_, 0x3C, t->tm_sec);
}

void SaveGame::writeCode(Game& game) {
    data_[0xF4] = 0x7F;   // full health, whatever the player has
    put<int32_t>(data_, 0x4C, game.money);
    data_[0xF5] = (uint8_t)game.player.armour;
    for (int i = 0; i < WeaponManager::kSlots; ++i) {   // a slot's type and ammo, but not 0x12, 0x18 or 0x19
        data_[0xF6 + i] = 0x1D;
        put<int16_t>(data_, 0x62 + 2 * i, 0);
        const Weapon* w = game.playerWeapons.inSlot(i);
        if (!w || !w->ammoCount() || w->type == 0x18 || w->type == 0x19 || w->type == 0x12) continue;
        data_[0xF6 + i] = (uint8_t)w->type;
        put<int16_t>(data_, 0x62 + 2 * i, (int16_t)w->ammoCount());
    }
    // cHotWire::Save: the hotwires per class (+0x101, four bytes) and the vehicle types hotwired (+0x154, 128 bits)
    std::memcpy(data_ + 0x101, game.hotwireAttempts, 4);
    std::memcpy(data_ + 0x154, game.hotwireLearnt, 16);
    // the clock six hours on, into the next day past midnight
    const TimeCycle& tc = game.world.timeCycle();
    int32_t time = (int32_t)tc.time() + (6 << 12);
    int32_t day = tc.day;
    if (time >= (24 << 12)) {
        time -= 24 << 12;
        day = day + 1 > 6 ? 0 : day + 1;
    }
    put<int32_t>(data_, 0x44, time);
    put<int32_t>(data_, 0x48, day);
}

void SaveGame::restore(Game& game) {
    game.giveMoney((uint32_t)get<int32_t>(data_, 0x4C));
    game.player.health = data_[0xF4];   // cPlayer::SetHealth (its +0x1264 is never set here)
    game.player.setArmour(data_[0xF5]);
    for (int i = 0; i < WeaponManager::kSlots; ++i) {
        const int type = (int8_t)data_[0xF6 + i];
        if ((unsigned)type <= 0x1D && (0x23040000u >> type & 1)) continue;   // not 0x12, 0x18, 0x19 or 0x1D
        const int16_t ammo = get<int16_t>(data_, 0x62 + 2 * i);
        if (ammo) game.giveWeapon(type, ammo, false);
    }
    std::memcpy(game.hotwireLearnt, data_ + 0x154, 16);   // cHotWire::Load
    std::memcpy(game.hotwireAttempts, data_ + 0x101, 4);
    game.trade.reset();   // (cGame::Shutdown has emptied it by the time another save is loaded)
    game.trade.loadInventory();
    if (!data_[kCode + 0xC3]) game.emails.newGame();   // (a new game, or a save from before the port had emails)
    game.emails.setAlert(0);
    TimeCycle& tc = game.world.timeCycle();
    tc.setTime((uint32_t)get<int32_t>(data_, 0x44));   // cTimeCycle::SetTime(t, false)
    tc.day = get<int32_t>(data_, 0x48);                // SetDay
    // the settings: cWeaponManager::DontSwitchToWeaponOnPickup(!bit 30, false). (Bit 17 and AutoDriveByOn are the
    // drive-by's, and bit 29 cControlWrapper::Mode's touch control scheme with bits 33-37: the port has neither.)
    const uint64_t settings = get<uint64_t>(data_, 0x50);
    game.playerWeapons.noSwitchPrimary = !(settings >> 30 & 1);
    game.playerWeapons.noSwitchSecondary = false;
}

bool SaveGame::saveCurrent(Game& game, int slot, bool inPda, bool skipCode) {
    const uint64_t settings = get<uint64_t>(data_, 0x50);
    put<uint64_t>(data_, 0x50, settings & ~(1ULL << 28));
    if (slot == -1) {
        if (settings >> 26 & 1) {   // the autosave's own slot
            put<uint64_t>(data_, 0x50, get<uint64_t>(data_, 0x50) | 1ULL << 28);
            slot = (int)(settings >> 25 & 1);
        } else slot = slot_;
    }
    uint8_t header[0x44]{};
    if (!slotHeader(slot, header) || get<int32_t>(header, 0x40) != get<int32_t>(data_, 0x40))
        put<int32_t>(data_, 0x40, 0);
    writeHeader();
    if (!skipCode) writeCode(game);
    if (slot == 4) return true;
    slot_ = (int8_t)slot;
    game.stats.incNumberOfTimesSaved();
    game.stats.calcCriminalRating();
    if (inPda) inPda_ = true;
    std::memcpy(data_ + kStats, &game.stats.data(), sizeof(StatsData));
    void* f = nullptr;
    bool ok = OS_FileOpen(OS_AREA_DOCUMENTS, &f, fileName(slot).c_str(), OS_FILE_WRITE) == OS_OK;
    if (ok) {
        ok = OS_FileWrite(f, data_, kSize) == OS_OK;
        OS_FileClose(f);
    }
    put<uint64_t>(data_, 0x50, get<uint64_t>(data_, 0x50) & ~(1ULL << 28));
    return ok;
}

// Decode the SaveProgress the Stats app reads straight from the loaded save's script section. Every field mirrors a
// SaveGameImpl getter verified against libGame.so (offsets are script-relative, i.e. kScript + x):
//   GetAmbientMissionMedal(m): 2 bits per mission packed from +0x4C   [0x008bda58]
//   USJCompleted(i):           1 bit  per jump    from +0x48          [0x008bd944]
//   PackageCollected(i):       1 bit  per camera  from +0x38          [0x008bd8bc]
//   SafehouseOwned(i):         1 bit  per house   from +0x34          [0x008bbc00]
//   ItemOwned(i):              byte array at +0x7E0                   [0x008bc6a8]
//   DealerFound(i):            byte array at +0x7E6                   [0x008bc6d0]
//   random encounters:         8 bytes at +0x7A5 (0x80 = not found)   (CalcRandomEncountersFound; defaults() seeds 0x80)
//   OJRaceBestTime(i):         halfword array at +0x6F4 (GetBestRaceTime biases the id by 0x4C, so i is 0-based) [0x008bd798]
//   TattooBestScore():         halfword at +0x70E                     [0x008bd598]
SaveProgress SaveGame::progress() const {
    SaveProgress p{};
    const uint8_t* s = data_ + kScript;
    auto bit = [&](int at, int i) { return (get<uint32_t>(data_, kScript + at + (i >> 5) * 4) >> (i & 31)) & 1; };
    for (int m = 0; m < 0x55; ++m)
        p.ambientMedal[m] = (uint8_t)((get<uint32_t>(data_, kScript + 0x4C + (m >> 4) * 4) >> ((m & 15) * 2)) & 3);
    for (int i = 0; i < 30; ++i) p.uniqueJump[i] = bit(0x48, i) != 0;
    for (int i = 0; i < 100; ++i) p.package[i] = bit(0x38, i) != 0;
    for (int i = 0; i < 21; ++i) p.safehouse[i] = bit(0x34, i) != 0;
    for (int i = 0; i < 0x51; ++i) p.dealer[i] = s[0x7E6 + i] != 0;
    for (int i = 0; i < 6; ++i) p.item[i] = s[0x7E0 + i] != 0;
    for (int i = 0; i < 8; ++i) p.encounter[i] = s[0x7A5 + i];
    for (int i = 0; i < 16; ++i) p.raceBestTime[i] = get<uint16_t>(data_, kScript + 0x6F4 + i * 2);
    p.tattooBestScore = get<uint16_t>(data_, kScript + 0x70E);
    return p;
}

bool SaveGame::deleteSlot(int slot) { return OS_FileDelete(OS_AREA_DOCUMENTS, fileName(slot).c_str()) == OS_OK; }

void SaveGame::setMissionPassed(int mission, int status) {
    const int at = kScript + (mission >> 4) * 4, shift = (mission & 15) * 2;
    put<uint32_t>(data_, at, (get<uint32_t>(data_, at) & ~(3u << shift)) | (uint32_t)(status & 3) << shift);
}

// SaveGameImpl::SafehouseOwned: store the script bit, then check the live completion state.
void SaveGame::setSafehouseOwned(int i, bool owned, StatsData& stats) {
    setSafehouseOwned(i,owned);
    checkFor100PercentComplete(stats);
}

// SaveGameImpl::SetMissionPassed: store the masked status before the live completion check.
void SaveGame::setMissionPassed(int mission, int status, StatsData& stats) {
    setMissionPassed(mission,status);
    checkFor100PercentComplete(stats);
}

// cSaveGameMgr::SumUpPercentageComplete: script fields plus the actual live stats section.
int32_t SaveGame::percentageComplete(const StatsData& stats) const {
    uint32_t score = 0;
    for (unsigned mission=0x25;mission<0x63;++mission)
        if ((get<uint32_t>(data_,kScript+(mission>>4)*4) >> ((mission&15)*2) & 3u) == 3u) score += 10;
    for (unsigned item=0;item<100;++item)
        score += get<uint32_t>(data_,0x4B0+(item>>5)*4) >> (item&31) & 1u;
    for (unsigned jump=0;jump<30;++jump)
        if (get<uint32_t>(data_,0x4C0) >> jump & 1u) score += 2;
    for (unsigned mission=0;mission<0x55;++mission)
        if (get<uint32_t>(data_,0x4C4+(mission>>4)*4) >> ((mission&15)*2) & 3u) score += 4;
    for (unsigned achievement=0;achievement<8;++achievement)
        if (data_[0xC26+achievement]) score += 10;
    for (unsigned encounter=0;encounter<8;++encounter) {
        const uint8_t stage = data_[0xC1D+encounter];
        if (stage != 0x80) score += (uint32_t)stage*10;
    }
    for (unsigned item=0;item<80;++item) score += data_[0xC5E + item];
    for (unsigned house=0;house<21;++house)
        if (get<uint32_t>(data_,0x4AC) >> house & 1u) score += 3;
    score += stats.lionsCollected;
    // Preserve the original shifted signed high multiply and both subsequent truncations.
    const int64_t shifted = (int64_t)((uint64_t)score << 44);
    const int64_t high = (int64_t)(((__int128)shifted*0x0165E032538713BFLL) >> 64);
    uint64_t scaled = (uint64_t)(high >> 15) + ((uint64_t)high >> 63);
    scaled >>= 20;
    return (int32_t)((scaled*0x64000u) >> 12);
}

// cSaveGameMgr::CheckFor100PercentComplete: preserve the first recorded completion time.
void SaveGame::checkFor100PercentComplete(StatsData& stats) const {
    if (percentageComplete(stats) == 0x64000 && !stats.unknown08)
        stats.unknown08 = stats.totalPlayingTime;
}

int SaveGame::missionPreReqs(int mission, uint16_t ids[3]) const {
    for (int k = 0; k < 3; ++k) ids[k] = get<uint16_t>(data_, kScript + 0x3F0 + mission * 6 + k * 2);
    return data_[kScript + 0x710 + mission];
}

void SaveGame::setMissionPreReqs(int mission, int count, const uint16_t ids[3]) {
    for (int k = 0; k < 3; ++k) put<uint16_t>(data_, kScript + 0x3F0 + mission * 6 + k * 2, ids[k]);
    data_[kScript + 0x710 + mission] = (uint8_t)count;
}

void SaveGame::setLastMissionPlayed(int id) { put<uint16_t>(data_, kScript + 0x708, (uint16_t)id); }
void SaveGame::setLastMissionPassed(int id) { put<uint16_t>(data_, kScript + 0x70A, (uint16_t)id); }
uint16_t SaveGame::contactsEncountered() const { return get<uint16_t>(data_, kScript + 0x704); }
void SaveGame::addContact(int contact) {
    put<uint16_t>(data_, kScript + 0x704, (uint16_t)(contactsEncountered() | 1u << contact));
}

int SaveGame::randomEncounter(int character) const {
    const uint8_t stage = data_[kScript + 0x7A5 + character];
    return stage == 0x80 ? 0 : stage;
}

bool SaveGame::isMissionPassed(int mission) const {
    return (get<uint32_t>(data_, kScript + (mission >> 4) * 4) >> ((mission & 15) * 2) & 3) == 3;
}
