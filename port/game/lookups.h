// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Local setup table formats. These declarations contain no extracted game data.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct ZoneSetup {
    char name[8];
    int32_t night, profile, pedMakeup, vehMakeup, pedDensity, carDensity, sex, flag;
};
struct PopulationTables {
    std::vector<ZoneSetup> zones;
    std::vector<std::array<int32_t, 12>> profiles;
    bool load(const std::string& path);
};

struct EventInfo {
    int32_t bank, mode;
    uint16_t sfx;
    uint8_t keep, priority;
    int8_t pan;
    uint8_t radiusBoost, alt, pad;
};
struct GearSound {
    int16_t horn, horn2, drive, idle, start, pad;
    int32_t bank;
    uint8_t volume, gears, step[6];
    int32_t thr[5];
    int16_t pitch, vol;
};
struct SoundTables {
    EventInfo events[156]{};
    GearSound gears[20]{};
    int32_t collisionLow[3]{}, collisionMed[3]{}, collisionHigh[3]{}, revAfterShift[4]{};
    struct PropSfx { uint16_t sample; uint8_t volume, pad; };
    PropSfx propSfx[57]{};
    struct HornStep { uint8_t on, pad; uint16_t frames; };   // on 2 ends the pattern
    HornStep hornPatterns[5][4]{};  // cHorn: gHornPatterns
    uint8_t hornFade[4]{};          // cHorn::LoopBeepFadeVal
    bool horns = false;             // the tables have them (an older CTWSND2 file does not)
    uint16_t grunts[2][10]{};       // cAudioManager::DoFightGrunt: men's (body set 1), women's samples
    bool hasGrunts = false;         // version 4
    bool load(const std::string& path);
};

struct PedCommentTables {
    struct Range { int32_t first, count; } samples[2][26]{};
    struct Timing { uint32_t ownGap, randomGap, repeatGap, reserved, peerGap, reserved2; uint64_t nextAllowed; } timing[26]{};
    int32_t recentSmall[2]{}, recentLarge[4]{};
    bool loaded = false;
    bool load(const std::string& path);
};
static_assert(sizeof(PedCommentTables::Timing)==32,"native comment timing record");

struct GameplayTables {
    int64_t gearRatio[8]{};
    int32_t topRatio[6]{};
    int8_t laneRow[7]{}, laneCol[7]{};
    uint8_t laneFlag5[52]{}, lanePlain[52]{};
    uint16_t doorMax[5]{};
    int32_t spawnOffset[2][2]{};
    bool load(const std::string& path);
};
const GameplayTables& TheGameplayTables();
// cVehicle::cVehicle's shrapnel colours: 54 vehicle ids (bytes) and their RGB555 colours
struct VehicleTables {
    uint8_t shrapnelVehicle[54]{};
    uint16_t shrapnelColour[54]{};
    bool loaded = false;
    bool load(const std::string& path);
};
const VehicleTables& TheVehicleTables();
// cAudioManager::AddGibSound's four samples (qword_468E00)
struct ChainsawTables {
    int32_t gibSamples[4]{};
    bool loaded = false;
    bool load(const std::string& path);
};
const ChainsawTables& TheChainsawTables();
bool LoadChainsawTables(const std::string& dataDir);
// Gui::cDumpsterWeaponStashApp's tables (dumpster_tables.bin): Init's palette per random-stuff type (dword_485224),
// LoadDumpsterContents' trash sprites (dword_48524C), BuildDumpster's ten layouts (qword_485258, qword_485280,
// qword_485348), Init's sprite and palette per pickup type (qword_485430, qword_4854C0) and the tables indexed by
// sprite - 0xF (qword_485550 GetOutlineSpriteId, dword_4855C4 and qword_485638 Init's random-stuff remap).
struct DumpsterTables {
    int32_t stuffPalette[10]{};
    int32_t trashSprite[3]{};
    int32_t pickupX[10]{};
    int32_t itemX[10][5]{};
    int32_t itemY[10][5]{};
    int32_t pickupSprite[36]{};
    int32_t pickupPalette[36]{};
    int32_t outlineSprite[29]{};
    int32_t stuffType[29]{};
    int32_t stuffOutline[29]{};
    bool loaded = false;
    bool load(const std::string& path);
};
const DumpsterTables& TheDumpsterTables();
bool LoadDumpsterTables(const std::string& dataDir);
// cSeats' plans (seat_tables.bin): the ways into a seat from the driver's side of the vehicle, then from the other;
// for each seat six plans, each up to four of cVehicle::CheckSeatValidity's operations
struct SeatTables {
    int32_t plans[2][4][6][4]{};
    bool loaded = false;
    bool load(const std::string& path);
};
const SeatTables& TheSeatTables();
bool LoadSeatTables(const std::string& dataDir);
bool LoadVehicleTables(const std::string& dataDir);
bool LoadGameplayTables(const std::string& dataDir);

struct RadioTables {
    struct Station { int32_t icon, stream, label, name; };
    std::vector<Station> stations;
    std::vector<std::string> streams;
    uint8_t volumeSprites[10]{};
    // cWavStream::ProcessAmbience's fade speeds (volume steps a frame): up, by stream (asc_4809B4); out, by the
    // stream playing, for streams 0x16..0x20 (dword_480ABC)
    int32_t fadeUp[33]{}, fadeOut[11]{};
    bool load(const std::string& path);
};

// cWantedRating / cWantedManager / cCopProperties (wanted.h)
struct WantedTables {
    struct Level { uint16_t threshold; uint8_t roadBlock, stinger; };   // rating needed, % chances every 128 frames
    Level levels[8]{};              // wanted levels 0..6 and the level-7 ceiling
    uint16_t crimes[26]{};          // eCrimeType: rating points (bits 0-12) and the instant-level class (bits 14-15)
    int32_t copCarCrimes[13]{};     // cVehicle::HandlePlayerCrime: the crime for each damage type
    // cCopProperties, by wanted level 0..6
    int32_t takeDownsPerCopCar[7]{}, ratingToSubtractOnReachingMaxLevel[7]{}, takeDownHealth[7]{};
    int32_t copMaxCarsInCar[7]{}, copMaxCarsOnFoot[7]{}, copMultiplierInCar[7]{}, copMultiplierOnFoot[7]{};
    int32_t ramBlockPercent[7]{}, flipPercent[7]{}, targetSpeedMult[7]{}, probationaryHidePercent[7]{};
    int32_t arrivalOffsetMultiplier[7]{};
    int32_t failedProbationFramesPerMinusTakedown = 0;
    bool load(const std::string& path);
};

// Gui::ShardEffect1..9 (shard_tables.bin): the screen shards of the death and arrest app
struct ShardTables {
    struct Shard {
        int count = 0;               // a triangle fan of up to 16 vertices
        int16_t start[16][4]{};      // x, y on a 1024 x 768 screen and u, v (twice x, y)
        int16_t end[16][4]{};        // where each vertex flies to (x, y)
    };
    std::vector<Shard> sets[9];
    bool loaded = false;
    bool load(const std::string& path);
};

struct WeatherTables {
    uint8_t chance[8][8]{};         // cTimeCycle::msWeatherChanceTable: percentages of the next weather
    uint32_t thunder[5]{};          // UpdateLightning: resident-bank samples
    bool load(const std::string& path);
};

// cWeaponInfo::msWeaponInfos, indexed by eWeaponType (0 fists .. 24 thrown objects; 25..27 unused), and
// cWeaponManager::GetDefaultWeaponAmmo's table.
struct WeaponInfo {
    int32_t aimClass;          // +0x00
    int32_t maxAmmo;           // +0x04: -1 = infinite (melee)
    int32_t clip;              // +0x08: clip size (0: no clip)
    int32_t pickupAmmo;        // +0x0C
    int32_t damage;            // +0x10
    int32_t fireDelay;         // +0x14: cWeapon::SetState(1/2) timer, counted down by 2 a frame
    int32_t reloadTime;        // +0x18: SetState(4) timer
    int32_t range;             // +0x1C: 20.12 units (cPed::PrimaryWeaponRange)
    int16_t spread[4];         // +0x20: CalcAccuracyDir: base, then + walking / running / sprinting (AccuracyModifyer)
    int32_t textId;            // +0x28: e_main.gxt string
    int32_t slot;              // +0x2C: cWeaponManager slot (byte)
    int32_t effect;            // +0x30: sDamageInfo +0x24
    int16_t scale[2];          // +0x34/+0x36: movement factor without/with fire held (Q12); zero stops movement
    int32_t rank;              // +0x38
};
static_assert(sizeof(WeaponInfo) == 60, "cWeaponInfo");

struct WeaponTables {
    WeaponInfo info[28]{};
    uint16_t defaultAmmo[28]{};
    int32_t traceLife[3]{};         // cBulletTraces::AddTrace: frames per trace type
    bool load(const std::string& path);
};

struct RestartTables {
    struct Point { int32_t pos[3], heading; };
    std::vector<Point> hospitals, police;
    bool load(const std::string& path);
};
