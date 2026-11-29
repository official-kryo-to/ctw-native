// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cWantedRating / cWantedManager with a synthetic wanted_tables.bin (made-up values, not the game's).
#define SDL_MAIN_HANDLED
#include "game.h"
#include "wanted.h"
#include "stats.h"
#include <SDL.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

static int failures;
static void check(bool ok, const char* message) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); ++failures; } }

static void writeTables(const std::filesystem::path& file) {
    std::ofstream out(file, std::ios::binary);
    out.write("CTWWANT1", 8);
    const uint16_t thresholds[8] = {0, 40, 150, 500, 1000, 2000, 4000, 8000};
    for (uint16_t t : thresholds) { const uint8_t chances[2] = {0, 0}; out.write((const char*)&t, 2); out.write((const char*)chances, 2); }
    uint16_t crimes[26]{};
    crimes[1] = 30;              // a plain crime
    crimes[5] = 10 | 0xC000;     // straight to three stars
    crimes[6] = 5 | 0x4000;      // class 1: bit 6 is clear in 0x3FFFABF, so two stars
    crimes[11] = 1;              // a tiny crime
    out.write((const char*)crimes, sizeof crimes);
    int32_t carCrimes[13]{};
    out.write((const char*)carCrimes, sizeof carCrimes);
    const int32_t takeDowns[7] = {0, 1, 1, 2, 2, 3, 3}, subtract[7] = {0, 10, 20, 30, 40, 50, 60}, zero[7]{};
    out.write((const char*)takeDowns, sizeof takeDowns);
    out.write((const char*)subtract, sizeof subtract);
    for (int i = 0; i < 10; ++i) out.write((const char*)zero, sizeof zero);
    const int32_t failed = 100;
    out.write((const char*)&failed, 4);
}

int main() {
    SDL_Init(0);
    const auto dir = std::filesystem::temp_directory_path() / "ctw-wanted-synthetic";
    std::filesystem::create_directories(dir);
    writeTables(dir / "wanted_tables.bin");
    WantedManager w;
    check(w.init(dir.string()), "the synthetic wanted table loads");
    const int32_t here[3] = {0, 0, 0};
    uint32_t frame = 100;   // past the first frames, when no cop has been in view yet

    w.registerCrime(1, frame);
    w.process(frame++, here, false);
    check(w.rating() == 30 && w.level() == 0, "points below the first threshold give no star");
    w.registerCrime(1, frame);
    w.process(frame++, here, false);
    check(w.level() == 1 && w.starsLit() == 1, "the rating crossing a threshold lights a star");

    // one lit star decays while no cop sees the player; losing it starts the no-crime probation
    for (int i = 0; i < 2000 && w.actualLevel() == 1 && !w.onProbation(); ++i) w.process(frame++, here, false);
    check(w.onProbation() && w.level() == 0 && w.actualLevel() == 1 && w.starsFlashing(),
          "a lost star stays dimmed on probation");
    w.registerCrime(11, frame);
    check(!w.onProbation() && w.level() == 1, "a crime on probation brings the star back");
    for (int i = 0; i < 2000 && (w.actualLevel() || w.onProbation()); ++i) w.process(frame++, here, false);
    check(w.actualLevel() == 0 && !w.onProbation() && w.rating() == 0, "a crime-free probation clears the level");

    // instant-level classes
    WantedManager three;
    three.init(dir.string());
    three.registerCrime(5, frame);
    three.process(frame, here, false);
    check(three.level() == 3, "class-3 crimes jump straight to three stars");
    WantedManager two;
    two.init(dir.string());
    two.registerCrime(6, frame);
    two.process(frame, here, false);
    check(two.level() == 2, "class-1 crimes outside 0x3FFFABF jump to two stars");

    // two or more lit stars never decay; taking cops down dims them from the top
    const uint32_t before = three.rating();
    for (int i = 0; i < 500; ++i) three.process(frame + i, here, false);
    check(three.rating() == before && three.level() == 3, "two or more lit stars do not decay");
    three.onTakeDown();
    check(three.starsLit() == 3, "the third star needs two takedowns");
    three.onTakeDown();
    check(three.starsLit() == 2 && three.actualLevel() == 3, "two takedowns dim the top star");

    // the maximum level: just below the next threshold
    WantedManager capped;
    capped.init(dir.string());
    capped.setMaxLevel(2);
    capped.registerCrime(5, frame);
    capped.process(frame, here, false);
    check(capped.actualLevel() == 2 && capped.rating() == 500 - 20, "the maximum level holds the rating below the next star");

    // cPlayer::UpdateChaseTime: the chase timer counts the minutes with a wanted level, the six-star one at six stars
    WantedManager chase;
    chase.init(dir.string());
    chase.updateChaseTime(5);
    check(chase.chaseMinutes() == 0 && chase.sixStarChaseMinutes() == 0, "no chase time without a wanted level");
    chase.setLevel(3, false, false);
    chase.updateChaseTime(5);
    check(chase.level() == 3 && chase.chaseMinutes() == 5 && chase.sixStarChaseMinutes() == 0,
          "a wanted level counts the chase, not the six-star timer");
    chase.setLevel(6, false, false);
    chase.updateChaseTime(7);
    check(chase.level() == 6 && chase.chaseMinutes() == 12 && chase.sixStarChaseMinutes() == 7, "six stars count both");
    chase.updateChaseTime(65520);   // 16 bits: 12 + 65520 = 65532, then + 5 wraps the chase timer to 1
    chase.updateChaseTime(5);
    check(chase.chaseMinutes() == 1 && chase.sixStarChaseMinutes() == 65532, "the chase timers wrap at 16 bits");

    // cPlayer::CalcLongestPoliceChaseStat: a six-star timer is recorded at the next call after a six-star level, the
    // chase timer once the player is clear; each record keeps the larger value
    {
        Stats stats;
        WantedManager r;
        r.init(dir.string());
        r.setLevel(6, false, false);
        r.updateChaseTime(30);
        r.recordLongestChase(stats);   // the last level was 0: nothing to record yet
        check(stats.data().longestChaseWith6Stars == 0 && stats.data().longestPoliceChase == 0 && r.lastLevel() == 6,
              "the first call records nothing and keeps the level");
        r.recordLongestChase(stats);   // the last level was 6: the six-star timer goes to the stats
        check(stats.data().longestChaseWith6Stars == 30 && r.sixStarChaseMinutes() == 0 && r.chaseMinutes() == 30 &&
              stats.data().longestPoliceChase == 0, "a six-star chase is recorded and its timer cleared");
        r.setLevel(0, false, true);
        check(r.level() == 0, "the level falls to zero");
        r.recordLongestChase(stats);   // the last level was 6 (no six-star timer left); clear now: the chase is recorded
        check(stats.data().longestPoliceChase == 30 && r.chaseMinutes() == 0 && stats.data().longestChaseWith6Stars == 30,
              "a finished chase with no level is recorded");
    }

    // ScriptPlayer::SetWantedMultiplier: an unsigned compare with 100
    {
        WantedManager m;
        m.init(dir.string());
        m.setMultiplier(5);
        check(m.multiplier() == 5, "a multiplier below 100 is kept");
        m.setMultiplier(250);
        check(m.multiplier() == 100, "a multiplier above 100 is 100");
        m.setMultiplier(5);
        m.setMultiplier(-1);
        check(m.multiplier() == 100, "a negative multiplier is 100 (the compare is unsigned)");
    }

    // The mission structure's cap: four stars with a new game, KEN_A01's Setup (one star, crimes a twentieth), the
    // defaults given back once the mission is over, five and six stars with missions 0x3B5 and 0x3C7 passed.
    {
        Game g;
        check(g.wanted.init(dir.string()), "the game's wanted table loads");
        g.actStructure.reset(g);
        check(g.wanted.maxLevel() == 4 && g.actStructure.maxWantedLevel() == 4 && g.actStructure.state() == 0,
              "a new mission structure caps the wanted level at four stars");
        uint32_t f = 100;
        g.wanted.registerCrime(5, f);
        g.wanted.process(f++, here, false);
        for (int i = 0; i < 50; ++i) g.wanted.registerCrime(1, f);   // 580 + 50 x 30: past the fifth star's 2000
        g.wanted.process(f++, here, false);
        check(g.wanted.actualLevel() == 4 && g.wanted.rating() == 2000 - 40,
              "crimes worth five stars are held at four, just below the fifth");

        g.actStructure.setOnMission(g, true);   // (Game::startMission)
        check(g.actStructure.onMission() && g.actStructure.state() == 1, "a launched mission leaves the defaults owed");
        // Setup clears its area (x -787.8 .. -86.5, y -299.2 .. 292.8) of the cars and people standing in it
        const int32_t inside[3] = {-400 * 4096, 0, 0}, outside[3] = {0, 0, 0};
        g.cars.resize(3);
        g.cars[0].uid = 900; std::copy(inside, inside + 3, g.cars[0].pos);
        g.cars[1].uid = 901; std::copy(outside, outside + 3, g.cars[1].pos);
        g.cars[2].uid = 902; std::copy(inside, inside + 3, g.cars[2].pos); g.cars[2].keep = true;   // a script's car
        g.peds.peds.resize(4);
        g.peds.peds[0].uid = 800; std::copy(inside, inside + 3, g.peds.peds[0].body.pos);
        g.peds.peds[1].uid = 801; std::copy(outside, outside + 3, g.peds.peds[1].body.pos);
        g.peds.peds[2].uid = 802; std::copy(inside, inside + 3, g.peds.peds[2].body.pos);   // the driver of car 900
        g.peds.peds[2].vehicle = 900; g.peds.peds[2].seat = 0; g.cars[0].seatUser[0] = 802;
        g.peds.peds[3].uid = 803; std::copy(inside, inside + 3, g.peds.peds[3].body.pos); g.peds.peds[3].script.on = true;
        g.mission = Mission_Create("kena01");
        Mission_KenA01Enter(*g.mission, g, KenA01Entry::Setup);
        check(g.cars.size() == 2 && g.cars[0].uid == 901 && g.cars[1].uid == 902,
              "Setup removes the cars inside its area, and leaves those outside and a script's own");
        check(g.peds.peds.size() == 2 && g.peds.peds[0].uid == 801 && g.peds.peds[1].uid == 803,
              "Setup removes the people inside its area, a removed car's driver with it, not a script's ped");
        g.cars.clear();
        g.peds.peds.clear();
        check(g.wanted.maxLevel() == 1 && g.wanted.multiplier() == 5 && g.wanted.actualLevel() == 0 && g.wanted.rating() == 0,
              "KEN_A01's Setup allows one star, counts crimes a twentieth and clears the level");
        g.wanted.registerCrime(1, f);
        check(g.wanted.rating() == 1, "a 30-point crime is worth one point in the mission");
        g.wanted.registerCrime(5, f);
        g.wanted.process(f++, here, false);
        check(g.wanted.actualLevel() == 1 && g.wanted.rating() == 150 - 10,
              "a crime worth three stars at once gives one in the mission");
        g.actStructure.update(g);
        check(g.wanted.maxLevel() == 1 && g.wanted.multiplier() == 5, "the defaults are not given while the mission runs");

        g.player.dead = true;   // the mission fails (PlayerSurfaces with the player drowned)
        Mission_KenA01Enter(*g.mission, g, KenA01Entry::PlayerSurfaces);
        g.player.dead = false;
        check(g.mission->finished() && g.wanted.maxLevel() == 1, "the failed mission still holds its cap");
        g.tick();   // the mission is unloaded
        check(!g.mission && !g.actStructure.onMission() && g.wanted.maxLevel() == 1,
              "the frame that unloads the mission has not given the defaults yet");
        g.tick();   // the structure's update, with no mission active
        check(g.wanted.maxLevel() == 4 && g.wanted.multiplier() == 100,
              "with the mission over the four-star cap and the full crime points are back");

        g.saveGame.setMissionPassed(ActStructure::kMission3B5, SaveGame::kPassed);
        g.tick();
        check(g.wanted.maxLevel() == 5 && g.actStructure.maxWantedLevel() == 5, "mission 0x3B5 passed allows five stars");
        g.saveGame.setMissionPassed(ActStructure::kMission3C7, SaveGame::kPassed);
        g.tick();
        check(g.wanted.maxLevel() == 6 && g.actStructure.maxWantedLevel() == 6, "mission 0x3C7 passed allows six stars");
    }

    std::filesystem::remove_all(dir);
    return failures ? 1 : 0;
}
