// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "lookups.h"
#include "gfx/rendertables.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>

static int failures = 0;
static void check(bool ok, const char* description) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", description); ++failures; }
}
static void append(std::vector<char>& bytes, const void* data, size_t size) {
    const char* first = static_cast<const char*>(data);
    bytes.insert(bytes.end(), first, first + size);
}
static void save(const std::filesystem::path& path, const std::vector<char>& data) {
    std::ofstream file(path, std::ios::binary);
    file.write(data.data(), data.size());
}
int main() {
    // Synthetic fixtures use arbitrary values, never the game's lookup data.
    const auto path = std::filesystem::current_path() / "lookup-test.tmp";
    std::vector<char> bytes;
    append(bytes, "CTWZONE1", 8);
    const uint32_t counts[2] = {1, 1};
    append(bytes, counts, sizeof counts);
    ZoneSetup zone{};
    zone.name[0] = 'Z'; zone.vehMakeup = 2; zone.carDensity = 3;
    append(bytes, &zone, sizeof zone);
    const int32_t profile[12] = {7};
    append(bytes, profile, sizeof profile);
    save(path, bytes);
    PopulationTables population;
    check(population.load(path.string()) && population.zones.size() == 1 &&
          population.profiles[0][0] == 7, "population fixture decodes");
    bytes[16 + 8] = 2;  // night selector would index outside the day/night array
    save(path, bytes);
    check(!population.load(path.string()) && population.zones.empty(), "invalid population selector rejected");
    bytes[16 + 8] = 0;
    bytes.pop_back();
    save(path, bytes);
    check(!population.load(path.string()), "truncated population rejected");

    SoundTables fixture;
    for (EventInfo& event : fixture.events) { event.mode = 2; event.pan = -1; }
    fixture.gears[1].horn = 9;
    bytes.clear();
    append(bytes, "CTWSND2", 8);
    append(bytes, fixture.events, sizeof fixture.events);
    append(bytes, fixture.gears, sizeof fixture.gears);
    append(bytes, fixture.collisionLow, sizeof fixture.collisionLow);
    append(bytes, fixture.collisionMed, sizeof fixture.collisionMed);
    append(bytes, fixture.collisionHigh, sizeof fixture.collisionHigh);
    append(bytes, fixture.revAfterShift, sizeof fixture.revAfterShift);
    fixture.propSfx[4] = {17, 91, 0};
    append(bytes, fixture.propSfx, sizeof fixture.propSfx);
    save(path, bytes);
    SoundTables sound;
    check(sound.load(path.string()) && sound.gears[1].horn == 9 && sound.propSfx[4].sample == 17 && sound.propSfx[4].volume == 91,
          "sound tables decode with the object sample and volume mapping");
    bytes.push_back(0);
    save(path, bytes);
    check(!sound.load(path.string()) && sound.gears[1].horn == 0, "extra sound data rejected and state cleared");
    bytes.pop_back();
    bytes[8 + 4] = 0;
    save(path, bytes);
    check(!sound.load(path.string()), "invalid event mode rejected");
    bytes[8 + 4] = 2;
    bytes[6] = '1';
    save(path, bytes);
    check(!sound.load(path.string()), "unknown sound table header rejected");
    bytes[6] = '2';
    bytes.pop_back(); save(path, bytes);
    check(!sound.load(path.string()) && sound.propSfx[4].sample == 0, "truncated prop mapping rejected and state cleared");
    bytes.push_back(0); bytes[bytes.size() - sizeof fixture.propSfx + 2] = (char)128; save(path, bytes);
    check(!sound.load(path.string()), "invalid prop volume rejected");

    GameplayTables gameFixture;
    for (int32_t& top : gameFixture.topRatio) top = 1;
    gameFixture.gearRatio[2] = 1LL << 32;
    bytes.clear();
    append(bytes, "CTWGAME1", 8);
    append(bytes, gameFixture.gearRatio, sizeof gameFixture.gearRatio);
    append(bytes, gameFixture.topRatio, sizeof gameFixture.topRatio);
    append(bytes, gameFixture.laneRow, sizeof gameFixture.laneRow);
    append(bytes, gameFixture.laneCol, sizeof gameFixture.laneCol);
    append(bytes, gameFixture.laneFlag5, sizeof gameFixture.laneFlag5);
    append(bytes, gameFixture.lanePlain, sizeof gameFixture.lanePlain);
    append(bytes, gameFixture.doorMax, sizeof gameFixture.doorMax);
    append(bytes, gameFixture.spawnOffset, sizeof gameFixture.spawnOffset);
    save(path, bytes);
    GameplayTables game;
    check(game.load(path.string()) && game.gearRatio[2] == (1LL << 32), "64-bit gear table decodes");
    bytes[8 + sizeof gameFixture.gearRatio] = 0;
    save(path, bytes);
    check(!game.load(path.string()), "invalid top ratio rejected");

    // vehicle_tables.bin: 54 vehicle ids, then their 54 shrapnel colours
    bytes.clear();
    append(bytes, "CTWVEH01", 8);
    uint8_t ids[54] = {};
    uint16_t colours[54] = {};
    ids[3] = 40; colours[3] = 0x1234; ids[53] = 102; colours[53] = 0x7FFF;
    append(bytes, ids, sizeof ids);
    append(bytes, colours, sizeof colours);
    save(path, bytes);
    VehicleTables vehicles;
    check(vehicles.load(path.string()) && vehicles.loaded && vehicles.shrapnelVehicle[3] == 40 &&
          vehicles.shrapnelColour[3] == 0x1234 && vehicles.shrapnelVehicle[53] == 102 && vehicles.shrapnelColour[53] == 0x7FFF,
          "vehicle shrapnel table decodes");
    bytes.push_back(0);
    save(path, bytes);
    check(!vehicles.load(path.string()) && !vehicles.loaded, "vehicle table with trailing bytes rejected");

    // dumpster_tables.bin: the layouts block (0x485224, 492 bytes), then the sprite block (0x485430, 636 bytes)
    bytes.clear();
    append(bytes, "CTWDUMP1", 8);
    {
        int32_t layouts[123] = {}, sprites[159] = {};
        layouts[0] = 3; layouts[10] = 17; layouts[13] = 16; layouts[23 + 49] = 18; layouts[73 + 49] = 48;
        sprites[5] = 42; sprites[36 + 20] = 15; sprites[72] = 18; sprites[101 + 4] = 7; sprites[130 + 28] = 44;
        append(bytes, layouts, sizeof layouts);
        append(bytes, sprites, sizeof sprites);
    }
    save(path, bytes);
    DumpsterTables dumpsters;
    check(dumpsters.load(path.string()) && dumpsters.loaded && dumpsters.stuffPalette[0] == 3 &&
          dumpsters.trashSprite[0] == 17 && dumpsters.pickupX[0] == 16 && dumpsters.itemX[9][4] == 18 &&
          dumpsters.itemY[9][4] == 48 && dumpsters.pickupSprite[5] == 42 && dumpsters.pickupPalette[20] == 15 &&
          dumpsters.outlineSprite[0] == 18 && dumpsters.stuffType[4] == 7 && dumpsters.stuffOutline[28] == 44,
          "dumpster layout and sprite tables decode in order");
    bytes.push_back(0);
    save(path, bytes);
    check(!dumpsters.load(path.string()) && !dumpsters.loaded, "dumpster table with trailing bytes rejected");
    bytes.resize(bytes.size() - 5);
    save(path, bytes);
    check(!dumpsters.load(path.string()) && !dumpsters.loaded, "short dumpster table rejected");

    // seat_tables.bin: the plans by side, seat, plan and step
    bytes.clear();
    append(bytes, "CTWSEAT1", 8);
    int32_t plans[2 * 4 * 6 * 4] = {};
    plans[1] = 11; plans[4] = 12; plans[24] = 13; plans[96] = 14; plans[191] = 15;
    append(bytes, plans, sizeof plans);
    save(path, bytes);
    SeatTables seats;
    check(seats.load(path.string()) && seats.loaded && seats.plans[0][0][0][1] == 11 && seats.plans[0][0][1][0] == 12 &&
          seats.plans[0][1][0][0] == 13 && seats.plans[1][0][0][0] == 14 && seats.plans[1][3][5][3] == 15,
          "seat plans decode in order");
    bytes.pop_back();
    save(path, bytes);
    check(!seats.load(path.string()) && !seats.loaded, "short seat table rejected");

    RenderTables renderFixture;
    renderFixture.renderList[0] = 3;
    renderFixture.layerSlot[0][0] = 5;
    renderFixture.textColour[0][0] = 7;
    bytes.clear();
    append(bytes, "CTWREND1", 8);
    append(bytes, renderFixture.renderList, sizeof renderFixture.renderList);
    append(bytes, renderFixture.layerSlot, sizeof renderFixture.layerSlot);
    append(bytes, renderFixture.angle, sizeof renderFixture.angle);
    append(bytes, renderFixture.textColour, sizeof renderFixture.textColour);
    save(path, bytes);
    RenderTables render;
    check(render.load(path.string()) && render.renderList[0] == 3 && render.layerSlot[0][0] == 5 &&
          render.textColour[0][0] == 7, "render table sections decode at the correct offsets");
    bytes[8 + sizeof renderFixture.renderList] = 16;
    save(path, bytes);
    check(!render.load(path.string()), "out-of-range palette slot rejected");
    bytes.clear();
    append(bytes, "CTWRAD3", 8);
    append(bytes, counts, sizeof counts);
    const uint8_t volumeSprites[10] = {1,2,3,4,5,6,7,8,9,10};
    append(bytes, volumeSprites, sizeof volumeSprites);
    const RadioTables::Station station{3, 0, 6, 7};
    append(bytes, &station, sizeof station);
    char stream[40] = "synthetic.mp3";
    append(bytes, stream, sizeof stream);
    int32_t fades[33 + 11] = {};
    fades[22] = 1;
    fades[33] = 4;
    append(bytes, fades, sizeof fades);
    save(path, bytes);
    RadioTables radio;
    check(radio.load(path.string()) && radio.stations[0].icon == 3 && radio.streams[0] == "synthetic.mp3" &&
          radio.fadeUp[22] == 1 && radio.fadeOut[0] == 4, "radio mappings, stream names and fade speeds decode");
    bytes[26 + 4] = 1;
    save(path, bytes);
    check(!radio.load(path.string()) && radio.stations.empty(), "invalid radio stream index rejected");
    bytes[26 + 4] = 0; bytes[42] = '/';
    save(path, bytes);
    check(!radio.load(path.string()), "radio paths cannot escape asset directory");
    bytes[42] = 's'; bytes.pop_back();
    save(path, bytes);
    check(!radio.load(path.string()), "truncated radio mappings rejected");

    bytes.clear();
    append(bytes, "CTWWTHR1", 8);
    uint8_t chance[8][8] = {{10, 20, 30, 40}};
    append(bytes, chance, sizeof chance);
    const uint32_t thunder[5] = {1, 2, 3, 4, 5};
    append(bytes, thunder, sizeof thunder);
    save(path, bytes);
    WeatherTables weather;
    check(weather.load(path.string()) && weather.chance[0][3] == 40 && weather.thunder[4] == 5, "weather fixture decodes");
    bytes[8] = 90;   // 90 + 20 + 30 + 40: more than 100%
    save(path, bytes);
    check(!weather.load(path.string()), "weather chances over 100% rejected");
    bytes[8] = 10; bytes.pop_back();
    save(path, bytes);
    check(!weather.load(path.string()), "truncated weather table rejected");

    RestartTables restart;
    const RestartTables::Point hospital{{-4096,8192,123},-90}, police{{12288,-4096,456},180};
    bytes.clear();
    append(bytes, "CTWRESP2", 8);
    append(bytes, counts, sizeof counts);
    append(bytes, &hospital, sizeof hospital);
    append(bytes, &police, sizeof police);
    save(path, bytes);
    check(restart.load(path.string()) && restart.hospitals.size() == 1 && restart.police.size() == 1 &&
          restart.police[0].pos[1] == -4096 && restart.hospitals[0].heading == -90,
          "restart table keeps police and hospital positions and signed headings separate");
    const auto complete = bytes;
    bytes.pop_back(); save(path, bytes);
    check(!restart.load(path.string()) && restart.police.empty() && restart.hospitals.empty(),
          "truncated restart clears both previous station lists");
    bytes = complete; bytes.push_back(0); save(path, bytes);
    check(!restart.load(path.string()), "restart table rejects trailing data");
    bytes = complete; bytes[12] = 0; save(path, bytes);
    check(!restart.load(path.string()), "new restart format requires police points");
    bytes = complete; bytes[12] = 65; save(path, bytes);
    check(!restart.load(path.string()), "restart point count is bounded before allocation");
    bytes = complete;
    const int32_t invalidHeading = 361;
    std::copy_n((const char*)&invalidHeading,4,bytes.end()-4); save(path,bytes);
    check(!restart.load(path.string()), "invalid police heading rejects the table");
    bytes.clear();
    append(bytes, "CTWRESP1", 8);
    append(bytes, counts, 4);
    append(bytes, &hospital, sizeof hospital);
    save(path, bytes);
    check(restart.load(path.string()) && restart.hospitals.size() == 1 && restart.police.empty(),
          "legacy hospital-only exports still load without inventing police restart points");
    std::filesystem::remove(path);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
