// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The scripts' World, HUD, Camera, Area and Marker (port/game/script), by what they do to the game's state.
#include "game.h"
#include "script/world.h"
#include "sound.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

struct GameTestAccess { static void clock(Game& g) { g.processTimeCycle(); } };

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

static constexpr int32_t U = 0x1000;
using script::EntityRef;

static void frame(Game& g) {   // the listeners after the entities moved, then the next frame's events
    g.script.process(g);
    ++gEventManager().frameCounter;
    gEventManager().process();
}
static void place(Game& g, int32_t x, int32_t y, int32_t z = 0) {
    g.player.pos[0] = x; g.player.pos[1] = y; g.player.pos[2] = z;
}
static const RadarBlip* blipOf(const Game& g, const script::Marker& m) {
    for (const RadarBlip& b : g.blips) if (b.id == m.blip()) return &b;
    return nullptr;
}

static void areas() {
    Game g;
    const int32_t c[3] = {100 * U, 0, 0}, half[3] = {-10 * U, 4 * U, 2 * U};
    script::Area rect, box, circle, ball;
    rect.SetToRectangularArea(g, c, half);
    box.SetToCuboid(g, c, half);
    circle.SetToCircularArea(g, c, 5 * U);
    ball.SetToSphere(g, c, 5 * U);
    const int32_t edge[3] = {110 * U, 4 * U, 50 * U}, out[3] = {110 * U + 1, 0, 0}, high[3] = {100 * U, 0, 6 * U};
    check(rect.Contains(edge) && !rect.Contains(out) && !box.Contains(edge), "a rectangle keeps its edge and ignores height, a cuboid does not");
    check(circle.Contains(high) && !ball.Contains(high) && ball.Contains(high, 2 * U), "a sphere measures height, and the scale widens it");
    check(!script::Area().Contains(high), "an empty area holds nothing");

    // what an area switches off comes back with its last handle
    const int32_t centre[3] = {0, 0, 0}, wide[3] = {200 * U, 200 * U, 0};
    int sx, sy;
    WorldSectors::sectorOf(0, 0, sx, sy);
    {
        script::Area a;
        a.SetToRectangularArea(g, centre, wide);
        a.SetCarGensOff(true);
        a.SetCarGensOff(true);
        a.SetPedNodesOff(true);
        script::Area copy = a;
        a.Delete();
        check(g.sectors.isOff(WorldSectors::kCarSpawnersOff, sx, sy), "a copy keeps the area's car generators off");
    }
    check(!g.sectors.isOff(WorldSectors::kCarSpawnersOff, sx, sy) && !g.sectors.isOff(WorldSectors::kPedNodesOff, sx, sy),
          "the last handle gives the sectors back");

    // ClearEntities takes the street's cars and people inside, not a script's or the player's
    for (int i = 0; i < 4; ++i) {
        g.cars.emplace_back();
        g.cars[i].uid = 20 + i;
        g.cars[i].pos[0] = i == 3 ? 200 * U : 100 * U;
        g.cars[i].pos[1] = g.cars[i].pos[2] = 0;
    }
    g.cars[1].keep = true;
    g.playerCar = 2;
    g.peds.peds.emplace_back();
    g.peds.peds[0].uid = 5;
    std::copy(c, c + 3, g.peds.peds[0].body.pos);
    rect.ClearEntities(true, false);
    check(g.cars.size() == 3 && g.cars[0].uid == 21 && g.cars[g.playerCar].uid == 22 && g.peds.peds.size() == 1,
          "ClearEntities removes only the loose car in the area");
    rect.ClearEntities(false, true);
    check(g.peds.peds.empty() && g.cars.size() == 3, "and the people when asked for them");
}

static void listeners() {
    gEventManager().init();
    Game g;
    ScriptProcess p;
    const int32_t c[3] = {0, 0, 0}, half[3] = {10 * U, 10 * U, 0};
    script::Area area;
    area.SetToRectangularArea(g, c, half);
    int in = 0, left = 0, fully = 0, fullyOut = 0;
    place(g, 0, 0);
    script::WhenEnters(g, EntityRef::player(), area, p.call([&] { ++in; }));
    script::WhenLeaves(g, EntityRef::player(), area, p.call([&] { ++left; }));
    frame(g);
    check(in == 0 && left == 0, "being inside already is not entering");
    place(g, 11 * U, 0);
    script::WhenFullyInside(g, EntityRef::player(), area, p.call([&] { ++fully; }));
    script::WhenFullyOutside(g, EntityRef::player(), area, p.call([&] { ++fullyOut; }));
    frame(g);
    check(left == 1 && in == 0 && fullyOut == 0, "leaving is reported once, and is not yet fully outside");
    place(g, 13 * U, 0);
    frame(g);
    check(fullyOut == 1 && left == 1, "two units past the edge is fully outside");
    place(g, 9 * U, 0);
    frame(g);
    check(in == 1 && fully == 0, "entering is reported before being fully inside");
    place(g, 8 * U, 0);
    frame(g);
    frame(g);
    check(fully == 1 && in == 1, "two units inside is fully inside, once");
    place(g, 20 * U, 0);
    frame(g);
    place(g, 0, 0);
    frame(g);
    check(in == 2 && left == 2, "the callbacks stay for the next crossing");
    p.stop();
    place(g, 20 * U, 0);
    frame(g);
    check(left == 2 && g.script.callbacks() == 0, "Stop ends them");

    // an area callback goes with its area; a vehicle's listener goes with the vehicle
    script::WhenEnters(g, EntityRef::player(), area, p.call([&] { ++in; }));
    area.Delete();
    place(g, 0, 0);
    frame(g);
    check(in == 2 && g.script.callbacks() == 0, "a deleted area is never entered");
    g.cars.emplace_back();
    g.cars[0].uid = 9;
    g.cars[0].pos[0] = 50 * U;
    g.cars[0].pos[1] = 0;
    g.cars[0].pos[2] = 90 * U;
    int close = 0, away = 0;
    script::WhenEntersVicinityOf(g, EntityRef::vehicle(9), c, 10 * U, p.call([&] { ++close; }));
    script::WhenLeavesVicinityOf(g, EntityRef::vehicle(9), EntityRef::player(), 10 * U, p.call([&] { ++away; }));
    frame(g);
    frame(g);
    check(close == 0 && away == 2, "a vicinity callback comes every frame it holds");
    g.cars[0].pos[0] = 10 * U;
    frame(g);
    frame(g);
    check(close == 2 && away == 2, "at the radius exactly is within it, on x and y only");
    g.cars.clear();
    frame(g);
    check(close == 2 && g.script.callbacks() == 0, "the vehicle's listener goes with it");
}

static void markers() {
    Game g;
    const script::HUDImpl hud = script::HUD(g);
    const int32_t at[3] = {5 * U, 6 * U, 0};
    const size_t before = g.blips.size();
    script::Marker m = hud.AddBlip(at, script::kMarker3D);
    const RadarBlip* b = blipOf(g, m);
    check(b && g.blips.size() == before + 1 && b->marker == 1 && b->palette == 7 && b->markerColour == 2 && b->longRange &&
              b->inWorld && b->topScreen && b->onRadar && b->sprite == 106, "AddBlip's marker");
    check(m.Contains(at), "a marker is a place");
    hud.ChangeBlipStyle(m, 9, 1);
    b = blipOf(g, m);
    check(b->palette == 9 && b->markerColour == 4 && !b->inWorld && b->onRadar && b->topScreen, "style 1 is the radar only");
    hud.ChangeBlipStyle(m, 9, 2, 0x800, true);
    b = blipOf(g, m);
    check(b->palette == 10 && b->markerColour == 5 && b->inWorld && !b->onRadar && b->scaleTarget == 0x800, "style 2 is the world only");
    hud.SetBlipSprite(m, 0x74);
    hud.SetBlipSprite(m, 0x81);
    m.SetSpritePalette(15);
    m.SetChevronType(3);
    b = blipOf(g, m);
    check(b->sprite == 0x74 && b->scaleTarget == 0x1000 && b->palette == 10 && b->chevronType == 0, "out-of-range sprites and palettes are left alone");
    script::Marker copy = m;
    m.Delete();
    check(!m.IsValid() && g.blips.size() == before + 1, "a copy keeps the marker");
    copy = script::Marker();
    check(g.blips.size() == before, "the last handle takes it away");

    // on a vehicle it follows it, and is at the origin once that is gone
    g.cars.emplace_back();
    g.cars[0].uid = 3;
    g.cars[0].pos[0] = 7 * U;
    script::Marker car = hud.AddBlip(EntityRef::vehicle(3), script::kRadarOnly, script::kShortRange);
    b = blipOf(g, car);
    check(b->pos[0] == 7 * U && b->palette == 5 && b->markerColour == 0 && !b->longRange, "a vehicle's marker");
    g.cars[0].pos[0] = 30 * U;
    g.script.process(g);
    check(blipOf(g, car)->pos[0] == 30 * U, "it follows the vehicle");
    g.cars.clear();
    g.script.process(g);
    const int32_t origin[3] = {0, 0, 0};
    check(blipOf(g, car)->pos[0] == 0 && !car.Contains(origin), "it is nowhere without it");
}

static void outlivesTheGame() {   // a mission's handles are destroyed after the game's state
    script::Marker m;
    script::Area a;
    {
        Game g;
        const int32_t at[3] = {0, 0, 0};
        m = script::HUD(g).AddBlip(at, script::kMarker3D);
        a.SetToCircularArea(g, at, 50 * U);
        a.SetCarGensOff(true);
    }
    const int32_t at[3] = {0, 0, 0};
    check(!m.Contains(at), "a marker of a game that is gone is nowhere");
}

static void camera() {
    gEventManager().init();
    Game g;
    ScriptProcess p;
    const script::CameraImpl cam = script::GetCamera(g);
    int done = 0;
    cam.FadeToBlack(2, p.call([&] { ++done; }));
    check(cam.IsScreenFading(true, false) && !cam.IsScreenFading(false, true) && !cam.IsScreenFaded(true, true), "the first screen fades");
    for (int i = 0; i < 2; ++i) { frame(g); g.screenFade.tick(); }
    check(cam.IsScreenFaded(true, false) && !cam.IsScreenFaded(false, true) && !cam.IsScreenFaded(false, false) &&
              cam.GetScreenBrightNess() == 0 && done == 0, "it is black before the callback");
    frame(g);
    check(done == 1, "the callback is a frame after the fade");
    cam.FadeToBlack(0, true, false);
    g.secondaryFade.tick();
    check(cam.IsScreenFaded(false, true), "the second screen has its own fade");
    int32_t off[3] = {0, 0, 0};
    const int32_t still[3] = {0, 0, 0};
    cam.Shake(0x2000, 0x1000);
    bool shaken = false;
    for (int i = 0; i < 4; ++i) {
        g.camera.update(still, 0, still, nullptr);
        g.camera.shakeOffset(off);
        shaken |= off[0] || off[1] || off[2];
    }
    check(shaken, "the player's camera shakes");
    cam.Shake(0, 0);
    g.camera.shakeOffset(off);
    check(!off[0] && !off[1] && !off[2], "a shake of nothing ends it");

    // the cutscene: controls and clock off, the car stopped, the bars in; and all of it back
    g.cars.emplace_back();
    g.playerCar = 0;
    g.cars[0].vel[0] = 5 * U;
    TheSound().pedCommentsActive = true;
    script::StartCutscene(g, true);
    check(g.cutscene && g.scriptCutscene && g.widescreen.dir == 1 && g.cars[0].vel[0] == 0 && g.script.timeFrozen &&
              !TheSound().pedCommentsActive, "StartCutscene");
    const uint32_t time = g.world.timeCycle().time();
    GameTestAccess::clock(g);
    check(g.world.timeCycle().time() == time, "the clock stands in a cutscene");
    script::EndCutscene(g, 0, false);
    check(!g.cutscene && !g.scriptCutscene && g.widescreen.dir == -1 && !g.script.timeFrozen && TheSound().pedCommentsActive, "EndCutscene");
    GameTestAccess::clock(g);
    check(g.world.timeCycle().time() != time, "and runs again after it");
    g.playerCar = -1;
}

static void world() {
    Game g;
    const script::WorldImpl w = script::World(g);
    g.updatePopulationAtFocus();
    const int peds = g.peds.maxPeds, cars = g.traffic.maxCars;
    check(peds > 1 && cars > 1, "the default zone has people and traffic");
    w.SetPedDensity(0);
    w.SetCarDensity(50);
    g.updatePopulationAtFocus();
    check(g.peds.maxPeds == 0 && g.traffic.maxCars < cars && g.traffic.maxCars > 0, "the densities change how many there may be");

    // the mix: a gang's share goes to the others, the total stays
    int mix[20] = {};
    mix[0] = 40; mix[1] = 40; mix[10] = 20;
    int same[20];
    std::copy(mix, mix + 20, same);
    g.population.scale(same, 1, false);
    check(std::equal(mix, mix + 20, same), "a hundred percent changes nothing");
    w.SetGangDensity(0, 0, 100);
    int foot[20], road[20];
    std::copy(mix, mix + 20, foot);
    std::copy(mix, mix + 20, road);
    g.population.scale(foot, 1, false);
    g.population.scale(road, 0, false);
    int total = 0;
    for (int v : foot) total += v;
    check(foot[0] == 0 && foot[1] > 40 && total == 100 && std::equal(mix, mix + 20, road), "no gang on foot, all of it on the road");
    w.SetAmbientCopPercentageMultiplier(0);
    std::copy(mix, mix + 20, road);
    g.population.scale(road, 0, true);
    check(road[10] == 20, "a wanted player's cops are not the ambient ones");
    g.population.scale(road, 0, false);
    check(road[10] == 0, "an unwanted one's are");
    w.SetCopDensity(30);
    check(g.population.wantedCop() == 30, "the cops sent after him");
    g.actStructure.setOnMission(g, true);
    g.actStructure.setOnMission(g, false);
    for (int i = 0; i < 4; ++i) g.actStructure.update(g);
    g.updatePopulationAtFocus();
    check(g.population.ambientCop == 100 && g.population.wantedCop() == 100 && g.population.type[0][1] == 100 &&
              g.peds.maxPeds == peds && g.traffic.maxCars == cars, "the end of a mission gives the densities back");

    w.ForceWeather(3, false);
    check(g.weather.forced == 3, "ForceWeather");
    w.ReleaseWeather();
    check(g.weather.forced == 8, "ReleaseWeather");
    const int32_t at[3] = {0, 0, 0};
    const EntityRef gun = w.CreatePickup(8, at, 10);
    const Pickups::Pickup* made = g.pickups.find(gun.uid);
    check(gun.kind == EntityRef::kPickup && made && made->scriptOwned, "a script's pickup is its own");
    script::ScriptPlayer{g}.SetWantedMultiplier(500);
    check(g.wanted.multiplier() == 100, "the multiplier is at most a hundred");
    script::ScriptPlayer{g}.SetWantedMultiplier(5);
    check(g.wanted.multiplier() == 5, "SetWantedMultiplier");
}

static void garages() {
    Game g;
    const int32_t points[3][3] = {{0, 0, 0}, {100 * U, 0, 0}, {200 * U, 0, 0}};
    std::vector<uint8_t> doors(48), table(456);
    std::memcpy(table.data(), "CTWGAR01", 8);
    for (int i = 0; i < 3; ++i) std::memcpy(&doors[i * 16], points[i], 12);
    for (int i = 0; i < 27; ++i) {
        const int32_t type = i == 1 ? 3 : i == 0 ? 0 : 2;
        std::memcpy(&table[24 + i * 16], points[i % 3], 12);
        std::memcpy(&table[36 + i * 16], &type, 4);
    }
    check(g.garages.load(doors) && g.scriptGarages.load(table, g.garages), "synthetic garages");
    const script::WorldImpl w = script::World(g);
    const int32_t near1[3] = {100 * U, 4 * U, 0}, nowhere[3] = {100 * U, 40 * U, 0};
    w.SetGarageOpenForCutscene(nowhere, true);
    check(g.garages.state(1) == Garages::kShut, "too far from any garage opens none");
    w.SetGarageOpenForCutscene(near1, true);
    check(g.garages.state(1) == Garages::kOpening && g.garages.state(0) == Garages::kShut, "the garage at the position opens");
    w.SetGarageOpenForCutscene(near1, false);
    check(g.garages.state(1) == Garages::kClosing, "and closes");
    check(!w.SetMissionGarageLocked(nowhere, false) && w.SetMissionGarageLocked(near1, false) &&
              g.scriptGarages.closest(near1, true, false, 3, 0xE10) == 1, "a mission garage unlocked");
    check(w.SetMissionGarageLocked(near1, true) && g.scriptGarages.closest(near1, true, false, 3, 0xE10) == -1, "and locked");
    const script::Marker m = w.CreateMarkerForMissionGarage(near1);
    const RadarBlip* b = blipOf(g, m);
    check(b && b->marker == 5 && b->pos[0] == 100 * U && b->pos[1] == -0x3800 && b->markerSize == 0x5000 && b->chevronType == 0 &&
              b->markerAngle == (int16_t)(-0xB4 * 0xB6), "its chevron stands out from the door");
}

int main() {
    areas();
    listeners();
    markers();
    outlivesTheGame();
    camera();
    world();
    garages();
    if (!failures) std::printf("script_world_test: all passed\n");
    return failures ? 1 : 0;
}
