// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "game.h"
#include "minigameinput.h"
#include "pdamap.h"
#include "pdacontacts.h"
#include "pdasettings.h"
#include "script/tradeapp.h"
#include "script/tradestorageapp.h"
#include "script/emailapp.h"
#include "damage.h"
#include "loadingscreen.h"
#include "intro.h"
#include "weaponhud.h"
#include "hud.h"
#include "particles.h"
#include "explosions.h"
#include "fixedmath.h"
#include "sound.h"
#include "skidmarks.h"
#include "lightning.h"
#include "plugins.h"
#include "os/os.h"
#include "audio/audio.h"
#include "padinput.h"
#include "os/pak.h"
#include "os/gamefs.h"
#include "gfx/assets.h"
#include <SDL.h>
#include <glad/gl.h>
#include "text/gxt.h"
#include "gfx/gametext.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

static Game g_game;
Game& TheGame() { return g_game; }

bool Game::init(const std::string& data, const std::string& mods) {
    LoadingScreen loading;
    if (!loading.init(data)) fprintf(stderr, "loading artwork incomplete: SS_Loading / loading background unavailable\n");
    quitRequested = false;
    auto loadingFrame = [&]() {
        if (quitRequested) return false;
        if (loading.present(true)) return true;
        quitRequested = true;
        return false;
    };
    if (!loading.present(false)) { quitRequested = true; return false; }   // show and swap before the expensive game initialization
    RandInit(0); // Android cGame::Init seeds all four gameplay random streams with zero.
    gEventManager().init();   // cEventManager::Init (the queued events and the delayed ones are dropped)
    explosionRadiusCheck_ = false; // Explosion::Reset clears the script-controlled duplicate check.
    dataDir = data;
    modsDir = mods;
    if (!LoadGameplayTables(dataDir)) {
        fprintf(stderr, "gameplay_tables.bin missing or invalid: run scripts/setup_game.py\n");
        return false;
    }
    if (!LoadChainsawTables(dataDir)) {
        fprintf(stderr, "chainsaw_tables.bin missing or invalid: run scripts/setup_game.py\n");
        return false;
    }
    if (!LoadDumpsterTables(dataDir)) {
        fprintf(stderr, "dumpster_tables.bin missing or invalid: run scripts/setup_game.py\n");
        return false;
    }
    initDumpsters();
    if (!LoadVehicleTables(dataDir)) {
        fprintf(stderr, "vehicle_tables.bin missing or invalid: run scripts/setup_game.py\n");
        return false;
    }
    // (data set up before this table was extracted still plays: a ped told to get into a vehicle then finds no way in)
    if (!LoadSeatTables(dataDir)) fprintf(stderr, "seat_tables.bin missing or invalid: run scripts/setup_game.py\n");
    if (!loadingFrame()) return false;
    if (!world.init(dataDir)) return false;
    world.setRadius(1);   // the game keeps a 3 x 3 sector window; one block ring around the player covers it
    if (!loadingFrame()) return false;
    Hud_Init(dataDir);
    if (!GameText::Fonts().load(dataDir)) fprintf(stderr, "game fonts or font_tables.bin missing: no HUD text\n");
    if (!saveGame.init(dataDir)) fprintf(stderr, "save_tables.bin missing or invalid: run scripts/setup_game.py\n");
    // The player carries 50 (PDAImpl::SetPlayerCommodityCapacity as the stock market starts).
    // Not ported: cActStructure::CheckOJRewards' bag for 100 (the odd jobs that earn it are not in the port)
    trade.setPlayerCapacity(50);
    if (!scriptSwaps.tables.load(dataDir)) fprintf(stderr, "interior_tables.bin missing or invalid: run scripts/setup_game.py\n");
    scriptSwaps.init(*this);   // CScriptMain::Setup: cScriptSwapManager::Init
    if (!safehouses.load(dataDir)) fprintf(stderr, "safehouse_tables.bin missing or invalid: other safehouses unavailable\n");
    if (!Gps::LoadTables(dataDir)) fprintf(stderr, "gps_tables.bin missing or invalid: run scripts/setup_game.py\n");
    Gps::GenerateWorldPolyVerts();   // cRadar::StartupFromPDA -> cGPS::Init
    if (!comic.load(dataDir)) fprintf(stderr, "sequence image tables missing: no comic cutscenes\n");
    if (!pauseScreen.init(dataDir)) fprintf(stderr, "SS_Hud missing: pause-screen artwork unavailable\n");
    if (!gameplayHud.init(dataDir)) fprintf(stderr, "radar map / SS_AlwaysLoaded missing: no radar HUD\n");
    else HudText::SetAlwaysLoaded(&gameplayHud.alwaysLoaded().sprites(), gameplayHud.alwaysLoadedTexture(),
                                  gameplayHud.alwaysLoadedWidth(), gameplayHud.alwaysLoadedHeight());
    hudText.help().playHudSfx = [](int sample, int volume) { TheSound().playHud(sample, volume); };
    if (!loadingFrame()) return false;
    if (props.load()) collision.setPropLibrary(&props);   // before any collision cell loads
    else fprintf(stderr, "prop definitions not found: no street furniture\n");
    if (!collision.init(dataDir)) fprintf(stderr, "world.bin not found: no collision\n");
    if (!loadingFrame()) return false;
    world.groundBelow = [this](float x, float y, float z, float& ground) {   // light pools (render style)
        ground = collision.ground(x, y, z).z;
        return true;
    };
    player.placeOnGround(&collision);
    if (!pedSprites.init()) fprintf(stderr, "ped sprites not found\n");
    if (!loadingFrame()) return false;
    camera.reset(player.pos, player.heading());
    for (int i = 0; i < 3; ++i) restartFallback_[i] = player.pos[i];
    if (!restart_.load(dataDir + "/restart_tables.bin"))
        fprintf(stderr, "restart_tables.bin missing: hospital restarts need scripts/setup_game.py\n");
    float p[3];
    player.posf(p);
    // Upload one city block at a time so close/resize events and the loading
    // animation remain live throughout the initial sector window.
    do {
        if (!loadingFrame()) return false;
    } while (!world.stream(p[0], p[1], 1));
    if (!loadingFrame()) return false;
    if (!roads.load(dataDir)) fprintf(stderr, "ai.bin not found: no traffic\n");
    if (!loadingFrame()) return false;
    if (!TheSound().init(dataDir)) fprintf(stderr, "sound_tables.bin / resbnk.bin invalid or no audio device: no sound effects (run scripts/setup_game.py)\n");
    if (!loadingFrame()) return false;
    if (!radio.init(dataDir, loadingFrame, &gameplayHud.alwaysLoaded(), gameplayHud.alwaysLoadedTexture(),
                    gameplayHud.alwaysLoadedWidth(), gameplayHud.alwaysLoadedHeight())) {
        if (quitRequested) return false;
        fprintf(stderr, "radio_tables.bin / SS_Radio missing or invalid: run scripts/setup_game.py\n");
    }
    if (!loadingFrame()) return false;
    if (!traffic.init(dataDir)) fprintf(stderr, "population_tables.bin / infozones.bin / popinfo.bin invalid: no traffic (run scripts/setup_game.py)\n");
    if (!loadingFrame()) return false;
    if (!peds.init(dataDir)) fprintf(stderr, "pedinfo.bin missing or invalid: no pedestrians\n");
    if (!loadingFrame()) return false;
    if (!Weapons_Init(dataDir))
        fprintf(stderr, "weapon_tables.bin missing or invalid: no weapons or blast health damage (run scripts/setup_game.py)\n");
    else if (!WeaponHud_Init(dataDir)) fprintf(stderr, "SS_Weapons / SS_Hud / SS_AlwaysLoaded missing: no weapon HUD\n");
    if (!touchPad.load(dataDir)) fprintf(stderr, "buttonconfig missing: no on-screen touch controls\n");
    if (!loadingFrame()) return false;
    {   // GlobalText (e_main.gxt)
        GxtFile text;
        mainText_.clear();
        if (text.load(dataDir + "/e_main.gxt"))
            for (size_t i = 0; i < text.count(); ++i) mainText_.push_back(text.get(i));
        DeviceText::Add("main", mainText_);
        Mission::textLoaded = &DeviceText::Add;
        hudText.brief.noMission = mainText(0x11E);
    }
    {   // PDA Contacts address/phone strings (e_pda_co.gxt = AppText "PDA_CO"): the per-contact address lines
        GxtFile text;
        pdaCoText_.clear();
        if (text.load(dataDir + "/e_pda_co.gxt"))
            for (size_t i = 0; i < text.count(); ++i) pdaCoText_.push_back(text.get(i));
    }
    {   // PDA text table (e_pda.gxt = AppText "PDAText"): 411 strings keyed from 0x52f, incl. the cPdaHelpManager
        // contextual-help tips (home 0x618, contacts 0x61e, map 0x624.., stats 0x630, email 0x61a..). pdaText() reads it.
        GxtFile text;
        pdaText_.clear();
        if (text.load(dataDir + "/e_pda.gxt"))
            for (size_t i = 0; i < text.count(); ++i) pdaText_.push_back(text.get(i));
        DeviceText::Add("pda", pdaText_);
    }
    uiText_.load(dataDir);   // e_stats.gxt: the PDA Stats labels (optional; pdaGxt falls back to "#id" if absent)
    pda.loadTheme(dataDir);  // SS_PdaSprites: the PDA app-title banner art (optional; themeLoaded() gates its use)
    {
        static const int kThemeOffsets[4] = {0x59, 0x5A, 0x5C, 0x54};
        pda.loadBody(dataDir, Assets_PdaThemeTableResId(), kThemeOffsets[std::clamp(pcSettings.pdaTheme, 0, 3)]);
    }
    pda.loadIcons(dataDir);  // SS_Icons: the HOME launcher app icons (cDesktopEx); optional, iconsLoaded() gates use
    pda.loadHelp(dataDir);   // SS_PdaHelp: the contextual-help "i" button + markers (cPdaHelpManager); optional
    {
        const bool cliFullscreen = Host_IsFullscreen();
        pcSettings.load();
        if (cliFullscreen) pcSettings.fullscreen = true;
        pcSettings.applyToHost(*this);
    }
    if (!deathScreen.init(dataDir))
        fprintf(stderr, "shard_tables.bin missing or invalid: death fades to black (run scripts/setup_game.py)\n");
    if (!wanted.init(dataDir))
        fprintf(stderr, "wanted_tables.bin missing or invalid: no wanted level (run scripts/setup_game.py)\n");
    wanted.setTakedownListener(&gameplayHud.takedownHud());
    gameplayHud.takedownHud().reset();
    if (!markers.load(dataDir)) fprintf(stderr, "marker_tables.bin missing or invalid: markers are white (run scripts/setup_game.py)\n");
    if (!garages.load(dataDir)) fprintf(stderr, "garages.dat missing: no garages\n");
    if (!scriptGarages.load(dataDir,garages) || !safehouses.initializeGarageLocks(*this))
        fprintf(stderr, "script garage definitions unavailable: safehouse garage operations stop at that boundary\n");
    if (!weather.init(dataDir))
        fprintf(stderr, "weather_tables.bin missing or invalid: the weather does not change (run scripts/setup_game.py)\n");
    weather.reset(*this, 0);
    weather.rain = TheParticles().add<RainEmitter>(player.pos);
    blood = TheParticles().add<BloodEmitter>(player.pos);   // cGeneralParticleController::Init
    sparks = TheParticles().add<SparksEmitter>(player.pos);
    shrapnel = TheParticles().add<ShrapnelEmitter>(player.pos, 0x14, false);   // texture 0x1A
    steamClouds = TheParticles().add<SteamEmitter>(player.pos, false);
    skidSmoke = TheParticles().add<SkidSmokeEmitter>(player.pos);
    LoadVehicleInfos(vehicleInfos);   // parked cars come from the map's car generators (cargens.cpp)
    if (!LoadVehiclePalettes(vehiclePalettes)) fprintf(stderr, "vehicle palettes missing: shrapnel is magenta\n");
    carGens.reset();
    pickups.reset();
    dumpsters.reset();   // (cDumpsterManager's constructor; cGame::Shutdown's Reset)
    money = 0;
    // cPlayer::cPlayer: cPopulationManager's schedules (peds 64, vehicles 32), then cLocalAreaKnowledge's (16)
    scheduler.reset();
    scheduler.create(pedSchedule, 64);
    scheduler.create(carSchedule, 32);
    localArea.reset(scheduler);
    sectors.reset();
    updateView();
    updateSectors();
    if (!loadingFrame()) return false;
    Plugins_Init(modsDir);
    if (!loadingFrame()) return false;
    if (!startupScreens || loading.finish()) return true;
    quitRequested = true;
    return false;
}

const Model* Game::carModel(int infoId) {
    if (infoId < 0 || infoId >= (int)vehicleInfos.size()) return nullptr;
    int id = vehicleInfos[infoId].model();
    auto it = models_.find(id);
    if (it != models_.end()) return it->second.get();
    auto m = std::make_unique<Model>();
    std::vector<uint8_t> raw;
    if (!Assets_Pak().read(id, raw) || !m->parse(raw)) m.reset();
    const Model* r = m.get();
    models_[id] = std::move(m);
    return r;
}

int Game::randomPalette(const VehicleInfo& vi) const {   // cVehicleInfo::RandomPalette: bits 0..24 of the allowed mask, else 26
    std::vector<int> allowed;
    for (int b = 0; b < 25; ++b)
        if (vi.paletteMask() >> b & 1) allowed.push_back(b);
    return allowed.empty() ? 26 : allowed[Rand32Critical((uint32_t)allowed.size())];
}

int Game::spawnCar(int infoId, const int32_t at[3], int16_t heading, int palette) {
    if (!nextUid) return -1;   // never recycle a handle after uint32_t exhaustion
    if (infoId < 0 || infoId >= (int)vehicleInfos.size()) return -1;
    if (palette < -1 || palette > 26) return -1;
    const VehicleInfo& vi = vehicleInfos[infoId];
    if (vi.type() > 1) return -1;   // cars and bikes (0 = car, 1 = bike; boats, the jet ski, helicopters and the tank are not ported)
    if (palette < 0) palette = randomPalette(vi);
    Collision::Ground g = collision.ground(at[0] / 4096.f, at[1] / 4096.f, at[2] / 4096.f + 3.f);
    int32_t p[3] = {at[0], at[1], (int32_t)lroundf(g.z * 4096.f) + 0x4CC};   // resting on its springs (0.3 up)
    cars.emplace_back();
    cars.back().init(vi, infoId, p, heading, palette);
    cars.back().uid = nextUid++;
    cars.back().lookAhead = (int32_t)Rand32Critical(0x3000) + 0x6000;
    carGens.noteLoaded(infoId);
    Plugins_EmitEvent(CTW_EVENT_VEHICLE_SPAWNED, cars.back().uid, infoId);
    return (int)cars.size() - 1;
}

int Game::spawnBoat(int infoId, const int32_t at[3], int16_t heading, int palette) {
    if (!nextUid) return -1;
    if (infoId < 0 || infoId >= (int)vehicleInfos.size()) return -1;
    if (palette < -1 || palette > 26) return -1;
    const VehicleInfo& vi = vehicleInfos[infoId];
    if ((vi.type() & 0xFFFE) != 2) return -1;   // boats are vehicle types 2 and 3 (cVehicleInfoManager: "sea wants boats")
    if (palette < 0) {               // cVehicleInfo::RandomPalette: bits 0..24 of the allowed mask, else 26
        std::vector<int> allowed;
        for (int b = 0; b < 25; ++b)
            if (vi.paletteMask() >> b & 1) allowed.push_back(b);
        palette = allowed.empty() ? 26 : allowed[Rand32Critical((uint32_t)allowed.size())];
    }
    // Rest the hull on the water surface (Collision::ground reports surface 2 over water, g.z the water height).
    Collision::Ground g = collision.ground(at[0] / 4096.f, at[1] / 4096.f, at[2] / 4096.f + 3.f);
    int32_t surfaceZ = (int32_t)lroundf(g.z * 4096.f);
    int32_t p[3] = {at[0], at[1], surfaceZ};   // it settles to its waterline by buoyancy
    boats.emplace_back();
    boats.back().init(vi, infoId, p, heading);
    boats.back().palette = palette;
    boats.back().uid = nextUid++;
    Plugins_EmitEvent(CTW_EVENT_VEHICLE_SPAWNED, boats.back().uid, infoId);
    return (int)boats.size() - 1;
}

bool Game::openWater(float x, float y, float radius) {
    if (!collision.ok()) return true;   // no world loaded: the open sea, as Boat::waterSurfaceZ takes it
    if (collision.ground(x, y, 3.f).surface != 2) return false;
    for (int a = 0; a < 8; ++a) {
        const float ang = a * (6.2831853f / 8.f);
        if (collision.ground(x + std::cos(ang) * radius, y + std::sin(ang) * radius, 3.f).surface != 2) return false;
    }
    return true;
}

int Game::spawnBoatNear(int infoId, const int32_t from[3], int16_t heading) {
    if (infoId < 0 || infoId >= (int)vehicleInfos.size() || (vehicleInfos[infoId].type() & 0xFFFE) != 2) return -1;
    const VehicleInfo& vi = vehicleInfos[infoId];
    // the hull's half width and half length (record +0x28 / +0x2A, Boat::hx / hy) and a little room round it
    const float radius = std::max(std::abs(vi.s16(0x28)), std::abs(vi.s16(0x2A))) / 4096.f + 1.5f;
    const float ang = heading * (6.2831853f / 65536.f);   // headings turn clockwise: forward = (sin h, cos h)
    const float x0 = from[0] / 4096.f, y0 = from[1] / 4096.f;
    for (float d = radius + 3.f; d <= 60.f; d += 3.f)
        for (int k = 0; k < 16; ++k) {   // straight ahead, then 22.5 degrees either side in turn, round to behind
            const float a = ang + (k & 1 ? 1 : -1) * ((k + 1) / 2) * (6.2831853f / 16.f);
            const float x = x0 + std::sin(a) * d, y = y0 + std::cos(a) * d;
            if (!openWater(x, y, radius)) continue;
            bool taken = false;   // clear of the boats already there (a second spawn does not land on the first)
            for (const Boat& o : boats) {
                const float ox = o.pos[0] / 4096.f - x, oy = o.pos[1] / 4096.f - y, room = radius + o.boundRadius() / 4096.f;
                if (ox * ox + oy * oy < room * room) { taken = true; break; }
            }
            if (taken) continue;
            const int32_t at[3] = {(int32_t)lroundf(x * 4096.f), (int32_t)lroundf(y * 4096.f), from[2]};
            return spawnBoat(infoId, at, heading);
        }
    return -1;
}

void Game::stepBoat(Boat& b) {
    if (!scriptedBoatYoke.empty()) {   // testing: a scripted yoke for every boat (the player's too)
        b.yoke = Boat::Controls{};
        for (const BoatYokeSpan& s : scriptedBoatYoke)
            if (boatFrame >= s.from && boatFrame < s.to) { b.yoke.throttle = s.throttle; b.yoke.steer = s.steer; }
    }
    b.act(&collision);
    if (b.waterSplashed) {   // Explosion::AddExplosion(boat, pos, 8, 1.0, vel) from cBoat::CalcForces
        b.waterSplashed = false;
        addWaterSplash(b.pos, 8, b.vel, b.mass());
    }
    b.process(&collision);
    if (&b == &boats.back()) ++boatFrame;
}

bool Game::removeCar(int index) {
    if (index < 0 || index >= (int)cars.size() || index == playerCar ||
        (task.op != CarTask::None && !task.boat && index == task.car)) return false;
    for (int occupant : cars[index].seatUser) if (occupant != -1) return false;
    const uint32_t uid = cars[index].uid;
    const int model = cars[index].infoId;
    cars[index].releaseEffects();
    cars.erase(cars.begin() + index);
    traffic.forget(uid);
    carGoTos.erase(uid);
    if (playerCar > index) --playerCar;
    if (!task.boat && task.car > index) --task.car;   // (a boat task indexes boats)
    Plugins_EmitEvent(CTW_EVENT_VEHICLE_REMOVED, uid, model);
    return true;
}

void Game::spawnGenerated(int infoId, const int32_t pos[3], int16_t heading, int palette) {
    if (infoId < 0 || infoId >= (int)vehicleInfos.size()) return;
    int i = spawnCar(infoId, pos, heading, palette);
    if (i >= 0) cars[i].generated = cars[i].carGenerated = true;   // (cCarGenManager::Process: SetIsGeneratedCar)
}

void Game::renderProps(const WorldCamera& cam, bool draw) {   // cDynamicPropManager + cLightManager::AddPropLights
    const int32_t ex = (int32_t)(cam.eye[0] * 4096.f), ey = (int32_t)(cam.eye[1] * 4096.f);
    int cx, cy;
    Collision::cellOfPos(ex, ey, cx, cy);
    const int64_t range = (int64_t)(renderDistance + 40.f) << 12;   // about the streamed city around the camera
    const int cells = (int)(range >> 12) / 50 + 1;                   // collision cells are 50 units
    for (int dy = -cells; dy <= cells; ++dy)
        for (int dx = -cells; dx <= cells; ++dx) {
            const std::vector<Collision::Prop>* list = collision.props(cx + dx, cy + dy);
            if (!list) continue;
            for (const Collision::Prop& p : *list) {
                const int64_t ddx = p.x - ex, ddy = p.y - ey;
                if (ddx * ddx + ddy * ddy > range * range || p.state != 0) continue;   // (knocked: PropDynamics)
                if (!draw) { props.lights(p, world.propLights); continue; }
                const int32_t at[3] = {p.x, p.y, p.z};
                const int garage = garages.doorOf(p);
                if (garage >= 0 && garages.controls(garage,p)) { // the linked door uses Process's pre-step position
                    if (canSee(at, props.radius(p.prop))) garages.draw(*this,garage);
                } else if (canSee(at, props.radius(p.prop))) props.draw(p);
            }
        }
    if (draw) {
        propDynamics.render(*this);
        scriptSwaps.render(*this);
        safehouses.render(*this);
        glDisable(GL_LIGHTING);
        glDisable(GL_BLEND);
        glDisable(GL_ALPHA_TEST);
        glDepthMask(GL_TRUE);
    }
}

bool Game::garageDoor(int garage, Collision::Prop& out) {   // the door cGarageManager gave this garage
    int32_t at[3];
    garages.position(garage, at);
    int cx, cy;
    Collision::cellOfPos(at[0], at[1], cx, cy);
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx)
            if (const std::vector<Collision::Prop>* list = collision.props(cx + dx, cy + dy))
                for (const Collision::Prop& p : *list)
                    if (garages.doorOf(p) == garage) { out = p; return true; }
    return false;
}

void Game::setRenderDistance(float units) {
    renderDistance = std::max(120.f, std::min(units, 720.f));
    world.setRadius((int)std::ceil(renderDistance / 120.f));   // streaming blocks are 120 units
}

void Game::updateCityEmitters() {   // cWorldSector::DataLoaded -> cCityEmitters::SpawnAllEmittersInSector
    int32_t f[3];
    focus(f);
    int cx, cy;
    Collision::cellOfPos(f[0], f[1], cx, cy);
    for (auto it = cityEmitters.begin(); it != cityEmitters.end();) {   // cells left behind
        const int kx = it->first / 100, ky = it->first % 100;
        if (std::abs(kx - cx) <= 2 && std::abs(ky - cy) <= 2) { ++it; continue; }
        for (Emitter* e : it->second) TheParticles().remove(e);
        fountains.erase(it->first);
        it = cityEmitters.erase(it);
    }
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            const int key = (cx + dx) * 100 + (cy + dy);
            if (cx + dx < 0 || cy + dy < 0 || cityEmitters.count(key)) continue;
            std::vector<Emitter*>& list = cityEmitters[key];
            if (const std::vector<Collision::CityEmitter>* es = collision.emitters(cx + dx, cy + dy)) {
                for (const Collision::CityEmitter& e : *es) {
                    if (e.type == 0) {
                        const int32_t at[3] = {e.x, e.y, e.z};
                        list.push_back(TheParticles().add<SteamEmitter>(at, true));
                    } else if (e.type == 1) {   // cFountainStream(nullptr, pos, (0, 0, 2.0), -1, 1, 0, 0x7F39)
                        const int32_t at[3] = {e.x, e.y, e.z};
                        const int16_t up[3] = {0, 0, 0x2000};
                        fountains[key].push_back(std::make_unique<Fountain>(at, up));
                    }
                }
            }
        }
}

void Game::updateWorldObjects() {   // once per game frame, after the vehicles moved
    script.process(*this);   // the entities' listeners (cEntity::UpdateListener)
    traces.update();
    pickups.update(*this);
    fires.process(*this);
    smokes.process(frame);
    if (blood) {   // the general particle controller follows the player, like the rain
        int32_t at[3];
        focus(at);
        blood->setPos(at);
        if (sparks) sparks->setPos(at);
        if (shrapnel) shrapnel->setPos(at);
        if (steamClouds) steamClouds->setPos(at);
        if (skidSmoke) skidSmoke->setPos(at);
    }
    updateCityEmitters();
    for (auto& kv : fountains)
        for (auto& f : kv.second) f->process(*this);
    fireTruckCannon.step();
    propDynamics.update(*this);
    processSmokes();
    for (auto& d : doors) d->process();   // script-door animation; generic prop lifecycle: see doors-port.md
    garages.process(*this);
}

void Game::addBlood(const int32_t pos[3], int count) {
    if (blood)
        for (int i = 0; i < count; ++i) blood->addParticle(pos);
}

void Game::addSpark(const int32_t pos[3], const int16_t dir[3], uint8_t life, bool useAngle, int16_t angle, bool jitter,
                    uint16_t colour, uint16_t colourRand, int16_t scale) {
    if (sparks) sparks->addParticle(pos, dir, life, useAngle, angle, jitter, colour, colourRand, scale);
}

void Game::addVehicleShrapnel(const int32_t pos[3], const int16_t dir[3], uint16_t colour) {
    if (shrapnel) shrapnel->addParticle(pos, dir, colour, 0x14, 0);
}

uint16_t Game::shrapnelColour(const Vehicle& car) const {
    // cVehicleInfoManager::PaletteInMainRam(palette): the table + 32 bytes a palette; its colour 6 at +0xC. (The game
    // always has the table; a palette past its end reads nothing here.)
    const size_t at = (size_t)(uint32_t)car.palette * 32 + 0xC;
    if (vehiclePalettes.empty() || at + 2 > vehiclePalettes.size()) return 0x7C1F;
    return (uint16_t)(vehiclePalettes[at] | vehiclePalettes[at + 1] << 8);
}

void Game::addSkidSmoke(const int32_t pos[3], const int16_t velocity[3], bool dark) {
    if (skidSmoke) skidSmoke->addParticle(pos, velocity, dark);
}

void Game::addSteamCloud(const int32_t pos[3], uint16_t colour, int16_t scale) {
    if (steamClouds) steamClouds->addCloud(pos, colour, scale);
}

void Game::focus(int32_t o[3]) const {
    const int32_t* p = populationOverride_ ? populationCentre_ : playerCar >= 0 ? cars[playerCar].pos : player.pos;
    o[0] = p[0]; o[1] = p[1]; o[2] = p[2];
}

void Game::viewCamera(WorldCamera& cam) const {
    // a cutscene's camera and a minigame's win over a mod's free camera (the third-person view)
    const bool free = freeCam.on && !gameCameraForced();
    if (renderCamValid_ && !free) { cam = renderCam_; return; }   // interpolated while drawing
    if (free) cam = freeCam.cam;
    else if (seqCamera.active) {   // a cutscene's sequence camera
        for (int i = 0; i < 3; ++i) cam.eye[i] = seqCamera.eye[i] / 4096.f;
        cam.setYawPitch(-(int16_t)seqCamera.yaw * 360.f / 65536, (int16_t)seqCamera.pitch * 360.f / 65536);
    } else if (player.dead || arrested_) {
        for (int i = 0; i < 3; ++i) cam.eye[i] = deathEye_[i] / 4096.f;
        cam.setYawPitch(-(int16_t)deathYaw_ * 360.f / 65536, (int16_t)deathPitch_ * 360.f / 65536);
    }
    else if (minigameCam.active()) {   // cBaseCam: its own field of view; near 0x666, far 150
        int32_t eye[3]; minigameCam.position(eye);
        for (int i = 0; i < 3; ++i) cam.eye[i] = eye[i] / 4096.f;
        cam.setYawPitch(-(int16_t)minigameCam.yaw() * 360.f / 65536, (int16_t)minigameCam.pitch() * 360.f / 65536);
        cam.fovY = minigameCam.fov() * 720.f / 65536;
        cam.zNear = 0x666 / 4096.f;
        cam.zFar = 150.f;
    }
    else if (playerCar >= 0) carCam.toWorldCamera(cam);
    else if (playerBoat >= 0) boatCam.toWorldCamera(cam);
    else if (scope.active) scope.toWorldCamera(*this, cam);
    else camera.toWorldCamera(cam);
    if (fovOverride > 0.f && !minigameCam.active()) cam.fovY = fovOverride;
    if (renderDistance > 120.f || free)
        cam.zFar = std::max(cam.zFar, std::hypot(renderDistance * 1.414214f, cam.eye[2]) + 30.f);
}

bool Game::canSee(const int32_t p[3], float r) const {   // the active camera's view frustum against a sphere
    WorldCamera cam;
    viewCamera(cam);
    float d[3] = {p[0] / 4096.f - cam.eye[0], p[1] / 4096.f - cam.eye[1], p[2] / 4096.f - cam.eye[2]};
    float z = d[0] * cam.fwd[0] + d[1] * cam.fwd[1] + d[2] * cam.fwd[2];
    if (z < cam.zNear - r || z > cam.zFar + r) return false;
    float x = d[0] * cam.right[0] + d[1] * cam.right[1] + d[2] * cam.right[2];
    float y = d[0] * cam.up[0] + d[1] * cam.up[1] + d[2] * cam.up[2];
    float ty = tanf(cam.fovY * 3.14159265f / 360.f), tx = ty * (float)OS_ScreenGetWidth() / std::max(1.f, (float)OS_ScreenGetHeight());
    if ((std::fabs(y) - z * ty) / std::sqrt(1 + ty * ty) > r) return false;
    if ((std::fabs(x) - z * tx) / std::sqrt(1 + tx * tx) > r) return false;
    return true;
}

bool Game::screenToWorld(float x, float y, int W, int H, float out[3]) const {
    if (W <= 0 || H <= 0) return false;
    WorldCamera cam;
    viewCamera(cam);
    const float ty = tanf(cam.fovY * 3.14159265f / 360.f), tx = ty * W / (float)H;
    const float nx = (2.f * x / W - 1.f) * tx, ny = (1.f - 2.f * y / H) * ty;
    float d[3];
    for (int k = 0; k < 3; ++k) d[k] = cam.fwd[k] + cam.right[k] * nx + cam.up[k] * ny;
    const int32_t a[3] = {(int32_t)(cam.eye[0] * 4096), (int32_t)(cam.eye[1] * 4096), (int32_t)(cam.eye[2] * 4096)};
    const int32_t b[3] = {(int32_t)((cam.eye[0] + d[0] * 400.f) * 4096), (int32_t)((cam.eye[1] + d[1] * 400.f) * 4096),
                          (int32_t)((cam.eye[2] + d[2] * 400.f) * 4096)};
    Collision::LineHit hit;
    if (const_cast<Collision&>(collision).staticLine(a, b, 0x40001F00, &hit)) {
        for (int k = 0; k < 3; ++k) out[k] = hit.point[k] / 4096.f;
        return true;
    }
    if (std::fabs(d[2]) < 1e-4f) return false;   // else where it meets the player's height
    const float t = (player.pos[2] / 4096.f - cam.eye[2]) / d[2];
    if (t <= 0) return false;
    for (int k = 0; k < 3; ++k) out[k] = cam.eye[k] + d[k] * t;
    return true;
}

bool Game::worldToScreen(const float p[3], int W, int H, float out[2]) const {
    if (W <= 0 || H <= 0) return false;
    WorldCamera cam;
    viewCamera(cam);
    const float v[3] = {p[0] - cam.eye[0], p[1] - cam.eye[1], p[2] - cam.eye[2]};
    const float z = v[0] * cam.fwd[0] + v[1] * cam.fwd[1] + v[2] * cam.fwd[2];
    if (z < 0.05f) return false;
    const float ty = tanf(cam.fovY * 3.14159265f / 360.f), tx = ty * W / (float)H;
    const float x = (v[0] * cam.right[0] + v[1] * cam.right[1] + v[2] * cam.right[2]) / (z * tx);
    const float y = (v[0] * cam.up[0] + v[1] * cam.up[1] + v[2] * cam.up[2]) / (z * ty);
    out[0] = (x + 1.f) * .5f * W;
    out[1] = (1.f - y) * .5f * H;
    return true;
}

void Game::updateView() {   // the game camera (not a mod's free camera), as cBaseCam::RecalculateMatrix sets it up
    int32_t eye[3];
    uint16_t yaw, pitch;
    if (seqCamera.active) {   // cSequenceLinCamera and the other sequence cameras
        std::copy(seqCamera.eye, seqCamera.eye + 3, eye);
        yaw = seqCamera.yaw;
        pitch = seqCamera.pitch;
    } else gameCamera(eye, yaw, pitch);   // (cSniperCam's pitch is 0xC000)
    int16_t fov = 0x1555;
    if (!seqCamera.active && !player.dead && !arrested_) {
        if (minigameCam.active()) fov = minigameCam.fov();
        else if (playerCar < 0 && scope.active) fov = scope.fov;
    }
    view.set(eye, yaw, pitch, (int)OS_ScreenGetWidth(), (int)OS_ScreenGetHeight(), fov);
    ExplosionTwirls::setViewAxis(view.m[6], view.m[7]);
}

void Game::updateSectors() {
    int32_t f[3];
    focus(f);
    sectors.hold(f[0], f[1]);                     // the player (and the car he drives) hold their sector
    sectors.updateCriticalArea(player.pos, view);  // cPlayer::UpdateCriticalArea (after cCamera::Update)
    auto centers = multiplayerWorld.interestCenters(*this);
    if (!centers.empty()) centers.erase(centers.begin());
    sectors.setAdditionalAreas(centers);
}

int Game::pedPopulation() const {   // cWorldSector::GetPopulation(1): every ped in the sectors, the player included
    const auto* centre = populationPosition();
    int n = WorldSectors::inBox(centre, 327680, player.pos[0], player.pos[1]) ? 1 : 0;
    for (const Pedestrians::Ped& p : peds.peds)
        n += sectors.loadedAt(p.body.pos[0], p.body.pos[1]) &&
             WorldSectors::inBox(centre, 327680, p.body.pos[0], p.body.pos[1]);
    return n;
}

int Game::carPopulation() const {   // cWorldSector::GetPopulation(0): every vehicle in the sectors
    int n = 0;
    for (const Vehicle& c : cars)
        n += sectors.loadedAt(c.pos[0], c.pos[1]) && WorldSectors::inBox(populationPosition(), 327680, c.pos[0], c.pos[1]);
    return n;
}

// cPopulationManager::Update(false, false) from cPlayer::Process. The ped cap is 20 (the wanted multiplier below
// three stars) x the zone's ped density x 100 / 7500, at most 16; the vehicle cap 16 x car density x 100 / 7500
// (as 1145325 / 2^33), at most 14. The counts are everything in the loaded sectors of the 80-unit box around the
// player (cPlayer::GetPopulation). Each schedule's period follows the player's speed and its cap; a frame where the
// vehicle schedule fires may generate a vehicle, otherwise one where the ped schedule fires a ped.
// Not ported: the pool limits (word_105E8C8 / word_105E8E8: the free ped and vehicle slots also cap the counts),
// the wanted level (WantedModifier; when full, a cop roll frees a vehicle: cGlobalPopulationManager::ForceFreeVehicle)
// and the minimal-AI caps (4 and 4).
void Game::updatePopulation() {
    if (multiplayerWorld.client()) return;
    updateWanted();
    const auto centers = multiplayerWorld.interestCenters(*this);
    const size_t selected = centers.empty() ? 0 : populationCursor_++ % centers.size();
    populationFrame_ = centers.size() > 1 ? populationCursor_ / (uint32_t)centers.size() : frame;
    if (!selected) { updatePopulationAtFocus(); return; }
    // One population pass per tick keeps work bounded as players spread across the city. The local player and
    // camera never move: only the generation queries and their temporary path cache use this interest centre.
    const LocalArea saved = localArea;
    std::copy(centers[selected].begin(), centers[selected].end(), populationCentre_);
    populationOverride_ = true;
    localArea.rebuildForFocus(*this, populationCentre_);
    updatePopulationAtFocus();
    populationOverride_ = false;
    localArea = saved;
}

void Game::updatePopulationAtFocus() {
    const uint32_t t = world.timeCycle().time();
    const auto* centre = populationPosition();
    const Traffic::ZoneInfo& z = traffic.zoneOrDefault(centre[0], centre[1], t - 0x14000u < 0xFFFF3000u);
    const int pedCount = pedPopulation();
    int pedCap = std::min(16, (int)(20u * (uint32_t)z.pedDensity * population.ped / 7500u));
    pedCap = std::min(64, (int)(pedCap * peds.densityScale));   // PC mod API (1 = the original)
    int carCap = std::min(14, (int)((uint32_t)((1145325ULL * (16u * (uint32_t)z.carDensity * population.car)) >> 32) >> 1));
    carCap = std::min(56, (int)(carCap * traffic.densityScale));
    peds.maxPeds = pedCap;
    traffic.maxCars = carCap;
    const int carCount = carPopulation();
    if (multiplayerWorld.role() == CTW_MULTIPLAYER_HOST && multiplayerWorld.interestCenters(*this).size() > 1) {
        // At most one entity per selected-player pass. Reusing a native 64-frame schedule for every remote
        // centre would multiply its delay by the player count and leave distant players waiting for a city.
        if ((populationFrame_ & 1u) && carCount < carCap && cars.size() < 1024) traffic.generateRandom(*this, z, true);
        else if (pedCount < pedCap && peds.peds.size() < 1024) peds.generate(*this, z);
        return;
    }
    // the player ped's speed (driving: his car's)
    const int32_t* vel = playerCar >= 0 ? cars[playerCar].vel : player.vel;
    const uint32_t speed = (uint32_t)std::sqrt((double)(uint64_t)((int64_t)vel[0] * vel[0] + (int64_t)vel[1] * vel[1] +
                                                                  (int64_t)vel[2] * vel[2]));
    auto periodFor = [](int32_t k) {
        return k <= 4096 ? 1 : k <= 12288 ? 2 : k <= 24576 ? 4 : k <= 49152 ? 8 : k <= 98304 ? 16 : k <= 196608 ? 32 : 64;
    };
    if (pedCap) {
        const int32_t k = (int32_t)(30u * ((uint64_t)(0x9100000000000LL / (int)(speed + 16200)) >> 20)) / pedCap;
        const int period = periodFor(k);
        if (period != pedSchedule.period) scheduler.setTiming(pedSchedule, period);
    }
    if (carCap) {
        const int32_t k = (int32_t)(30u * ((uint64_t)(0x7200000000000LL / (int)(speed + 24570)) >> 20)) / carCap;
        const int period = periodFor(k);
        if (period != carSchedule.period) scheduler.setTiming(carSchedule, period);
    }
    if (!FrameScheduler::fired(carSchedule, populationFrame_)) {
        if (FrameScheduler::fired(pedSchedule, populationFrame_) && pedCount < pedCap && peds.peds.size() < 1024) peds.generate(*this, z);
        return;
    }
    if (cars.size() < 1024) traffic.generateRandom(*this, z, carCount < carCap);
}

int Game::carPopulationByType(int out[20]) const {
    std::fill(out, out + 20, 0);
    int total = 0;
    for (const Vehicle& c : cars) {
        if (!sectors.loadedAt(c.pos[0], c.pos[1]) || !WorldSectors::inBox(populationPosition(), 327680, c.pos[0], c.pos[1])) continue;
        int type = 1;   // the cVehicle constructor's +0x964
        for (const Pedestrians::Ped& p : peds.peds)
            if (p.vehicle == c.uid && p.seat == 0) { type = p.type; break; }
        if (type >= 0 && type < 20) ++out[type];
        ++total;
    }
    return total;
}

bool Game::forceFreeVehicle(bool cops) {   // cGlobalPopulationManager::ForceFreeVehicle(false, cops)
    // the generated vehicle off screen the longest (the lowest +0x99C), a cop's only when asked for and as one with 0xD2 or
    // more on that timer, never the player's or one with
    // someone getting in or out
    int best = -1, bestTimer = 0x100;
    for (int i = 0; i < (int)cars.size(); ++i) {
        const Vehicle& c = cars[i];
        if (!c.generated || i == playerCar || i == task.car || c.keep) continue;
        bool cop = false, attached = false;
        for (const Pedestrians::Ped& p : peds.peds) {
            if (p.vehicle != c.uid) continue;
            if (p.seat == 0 && p.type == 10) cop = true;
            if (p.exiting) attached = true;
        }
        const int timer = cop ? std::max((int)c.screenTimer, 0xD2) : c.screenTimer;
        if ((cop && !cops) || attached || timer >= bestTimer) continue;
        best = i;
        bestTimer = timer;
        if (!bestTimer) break;
    }
    if (best < 0) return false;
    peds.discardOccupants(cars[best]);
    removeCar(best);
    return true;
}

void Game::collectSectors() {   // cWorld::GarbageCollection (cGame::Render): cWorldSector::Reset deletes the entities
    sectors.collect();
    if (multiplayerWorld.client()) return;
    peds.collect(*this);
    for (int i = (int)cars.size() - 1; i >= 0; --i) {
        // entities that hold their sector (cEntity +0x38): the player's car, one being entered, mods' and missions'
        if (i == playerCar || i == task.car || cars[i].keep) continue;
        if (!sectors.loadedAt(cars[i].pos[0], cars[i].pos[1])) {
            peds.discardOccupants(cars[i]);
            removeCar(i);
        }
    }
}

void Game::removeFarCars() {   // cVehicle::ShouldBeDestroyed: more than ~74 units from the player (and off screen)
    if (multiplayerWorld.client()) return;
    int32_t f[3];
    focus(f);
    for (int i = (int)cars.size() - 1; i >= 0; --i) {
        const Vehicle& c = cars[i];
        if (i == playerCar || i == task.car || c.keep) continue;
        if (multiplayerWorld.role() == CTW_MULTIPLAYER_HOST && multiplayerWorld.nearPlayer(*this, c.pos, 90 * 4096)) continue;
        int64_t dx = f[0] - c.pos[0], dy = f[1] - c.pos[1];
        if (dx * dx + dy * dy <= 0x1563FFFFFFLL) continue;
        if (view.canSee(c.pos, 0x5000) || multiplayerWorld.seenByOthers(*this, c.pos, 0x5000)) continue;   // (only when off screen)
        peds.discardOccupants(cars[i]);
        removeCar(i);
    }
}

// cPlayerOnFoot::HandlePlayerEnterExitVehicle / cPlayerInVehicle: the enter/exit button starts the get-in or get-out task
void Game::enterOrExit() {
    if (player.dead || player.reacting() || arrested_ || arrestGrabbed) return;
    if (task.op != CarTask::None) return;
    if (playerCar >= 0) { if (!exitCarDisabled) startExit(); }
    else if (playerBoat >= 0) startExitBoat();
    else startEnter();
}

static int32_t dist2d(const int32_t a[3], const int32_t b[3]) {
    int64_t dx = a[0] - b[0], dy = a[1] - b[1];
    return (int32_t)std::sqrt((double)(dx * dx + dy * dy));
}

// cOneShotAnimationTask::AddConstantVelocity: spread an offset over the animation's length
// (frames = numFrames x 30 / (rate x 16 >> 12))
void constantVelocity(const PedSprites& ps, int anim, const int32_t delta[3], int16_t out[3]) {
    int n = ps.numFrames(anim);
    uint32_t r = (uint32_t)(ps.rate(anim) << 4) >> 12;
    uint32_t frames = r ? (uint32_t)(n * 30) / r : 0;
    int32_t k = frames ? 0x1000 / (int32_t)frames : 0;
    for (int i = 0; i < 3; ++i) out[i] = (int16_t)(((uint32_t)(k * (int16_t)delta[i])) >> 12);
}

// Shared cars do not shuffle a passenger through the occupied driver's seat. When the free door is across the
// vehicle, approach around a bumper instead of walking straight through its collision box.
static int passengerApproach(const Vehicle& car, const int32_t player[3], int seat, int32_t route[3][3]) {
    int32_t door[3]; car.doorSpawnPoint(seat, door);
    int32_t local[2]{};
    for (int k = 0; k < 3; ++k) {
        local[0] += (int32_t)(((int64_t)(player[k] - car.pos[k]) * car.right[k]) >> 12);
        local[1] += (int32_t)(((int64_t)(player[k] - car.pos[k]) * car.fwd[k]) >> 12);
    }
    const int sourceSide = local[0] < 0 ? -1 : 1, targetSide = seat & 1 ? 1 : -1;
    if (car.isBike() || sourceSide == targetSide) return 0;
    const int32_t x = car.hx + 0x1800, y = car.hy + 0x1800;
    const int around = std::abs(local[1] - y) + std::abs(door[1] - y) <=
                       std::abs(local[1] + y) + std::abs(door[1] + y) ? 1 : -1;
    int count = 0;
    if (std::abs(local[1]) < y) {
        route[count][0] = sourceSide * x; route[count][1] = around * y; route[count++][2] = 0;
        route[count][0] = targetSide * x; route[count][1] = around * y; route[count++][2] = 0;
    } else {
        route[count][0] = targetSide * x; route[count][1] = local[1]; route[count++][2] = 0;
    }
    route[count][0] = targetSide * x; route[count][1] = door[1]; route[count++][2] = 0;
    return count;
}

int Game::vehicleToEnter(int target, int* boat) const {   // within 10 units
    int best = -1;
    int64_t bestD = 0;
    for (int i = 0; i < (int)cars.size(); ++i) {
        if (target >= 0 && i != target) continue;
        if (cars[i].dead()) continue;
        if (cars[i].doorsLocked) continue;   // cVehicle::CheckSeatValidity: cSeats +0x23
        if (cars[i].seatUser[0] >= 0) {   // (another player's vehicle in a multiplayer game cannot be taken)
            const Pedestrians::Ped* driver = peds.find((uint32_t)cars[i].seatUser[0]);
            if (driver && driver->puppet.on && !driver->puppet.world) {
                bool freeSeat = false;
                for (int s = 1; s < cars[i].numSeats() && s < 4; ++s) freeSeat |= cars[i].seatUser[s] == -1;
                if (!freeSeat) continue;
            }
        }
        int64_t dx = cars[i].pos[0] - player.pos[0], dy = cars[i].pos[1] - player.pos[1];
        int64_t d2 = dx * dx + dy * dy;
        if (d2 < (int64_t)0xA000 * 0xA000 && (best < 0 || d2 < bestD)) { best = i; bestD = d2; }
    }
    int bestBoat = -1;
    if (target < 0) {   // FindSuitableVehicles walks every vehicle, boats too (the port keeps them apart): nearest wins
        for (int i = 0; i < (int)boats.size(); ++i) {
            if (boats[i].seatUser[0] == -2) continue;
            const int64_t dx = boats[i].pos[0] - player.pos[0], dy = boats[i].pos[1] - player.pos[1];
            const int64_t d2 = dx * dx + dy * dy;
            if (d2 < (int64_t)0xA000 * 0xA000 && ((best < 0 && bestBoat < 0) || d2 < bestD)) { bestBoat = i; bestD = d2; }
        }
        if (bestBoat >= 0) best = -1;
        if (boat) *boat = bestBoat;
    }
    return best;
}

void Game::startEnter(int target) {   // -> the driver's seat
    if (player.dead || arrested_ || arrestGrabbed) return;
    int boat = -1;
    const int best = vehicleToEnter(target, &boat);
    if (boat >= 0) { startEnterBoat(boat); return; }
    if (best < 0) return;
    task = CarTask{};
    task.op = CarTask::GotoDoor;
    task.car = best;
    task.seat = 0;
    // cVehicle::GetPlan for the driver's seat: GetPedFacingToVehicleSide (the nearer door: driver's unless the
    // passenger's is strictly nearer) picks one of cSeats::mPlansForSeats' sequences and the first plan whose ops
    // pass CheckSeatValidity is taken. Driver's side: {1} the driver's door, {6, 1} in by the passenger's door and
    // across, {100} warp in. Passenger's side: {6, 1}, then {1}, then {100}. ({2, 1} validates as {6, 1} does for the
    // player and is left out.) Bikes and single seaters use the bike plans (ops 9 and 10): straight on.
    Vehicle& c = cars[best];
    if (c.seatUser[0] >= 0) {
        const auto* driver = peds.find((uint32_t)c.seatUser[0]);
        if (driver && driver->puppet.on && !driver->puppet.world) {
            double nearest = 0.;
            int selected = -1;
            for (int s = 1; s < c.numSeats() && s < 4; ++s) {
                if (c.seatUser[s] != -1 || !doorClear(c, s)) continue;
                int32_t route[3][3]{}, previous[3] = {player.pos[0], player.pos[1], player.pos[2]}, at[3], door[3];
                const int count = passengerApproach(c, player.pos, s, route);
                double length = 0.;
                for (int i = 0; i < count; ++i) {
                    c.localToWorld(route[i], at);
                    length += std::hypot((double)at[0] - previous[0], (double)at[1] - previous[1]);
                    std::copy(at, at + 3, previous);
                }
                c.doorSpawnPoint(s, door); c.localToWorld(door, at);
                length += std::hypot((double)at[0] - previous[0], (double)at[1] - previous[1]);
                if (selected < 0 || length < nearest) {
                    selected = s; nearest = length; task.waypointCount = count;
                    for (int i = 0; i < 3; ++i) std::copy(route[i], route[i] + 3, task.waypoints[i]);
                }
            }
            if (selected >= 0) task.seat = task.door = selected;
            else task = CarTask{};
            return;
        }
    }
    int32_t local[3], d0[3], d1[3];
    c.doorSpawnPoint(0, local); c.localToWorld(local, d0);
    c.doorSpawnPoint(1, local); c.localToWorld(local, d1);
    auto dist2 = [&](const int32_t* w) {
        const int64_t dx = w[0] - player.pos[0], dy = w[1] - player.pos[1], dz = w[2] - player.pos[2];
        return dx * dx + dy * dy + dz * dz;
    };
    const bool driverSide = dist2(d1) >= dist2(d0);
    // op 9 gets on from the left at door 0's spawn point, op 10 from the right at door 1's
    // (cNewGetInVehicle::GetSeatDoorOffsetFromOp); walking round to the far side stuck the player against the bike
    if (c.isBike() || c.numSeats() <= 1) { task.door = driverSide ? 0 : 1; return; }
    // op 6 tests the passenger door without allowing an occupied passenger seat. The subsequent op 1 calls
    // CanBeUsedForPlan(driver, true): cGetInVehiclePlayer allows jacking, including across from the passenger
    // side. Requiring an empty driver here sent the player straight into the car's body towards the far door.
    const bool viaPassenger = c.seatUser[0] != -2 && c.seatUser[1] == -1 && doorClear(c, 1);
    const bool driverDoor = doorClear(c, 0);
    if (driverSide ? driverDoor : !viaPassenger && driverDoor) return;
    if (viaPassenger) { task.seat = task.door = 1; task.shuffle = true; return; }
    // {100}: cNewGetInVehicle::HandleWarp (valid while the doors are not locked: cSeats +0x23, never set here)
    if (c.seatUser[0] >= 0) jackCrime(c);
    if (!peds.exitOccupant(*this, c, 0)) { task = CarTask{}; return; }
    finishEnter(c);
    task = CarTask{};
}

void Game::carDoorTarget(int32_t out[3]) {
    if (task.boat) {   // a boat: its door's spawn point
        if (task.car < 0 || task.car >= (int)boats.size()) { std::copy(player.pos, player.pos + 3, out); return; }
        int32_t door[3]; boats[task.car].doorSpawnPoint(task.door, door); boats[task.car].localToWorld(door, out);
        return;
    }
    if (task.car < 0 || task.car >= (int)cars.size()) { std::copy(player.pos, player.pos + 3, out); return; }
    const auto& car = cars[task.car];
    while (task.waypointIndex < task.waypointCount) {
        car.localToWorld(task.waypoints[task.waypointIndex], out);
        if (dist2d(player.pos, out) > 0xC00) return;
        ++task.waypointIndex;
    }
    int32_t door[3]; car.doorSpawnPoint(task.door, door); car.localToWorld(door, out);
}

bool Game::doorClear(const Vehicle& c, int seat) {
    // cVehicle::IsDoorValid's world test: a sphere of ENTER_EXIT_RADIUS (1.25) at the seat's offset, 1.25 + 0.01 up,
    // must not touch the static world's boxes or another vehicle, and the ground at the door's spawn point must be
    // at most a unit below the car and not steeper than 0xB4E. (The original first drops the sphere from 50 units
    // above onto whatever is below it; the port tests it where it is, against boxes only.)
    if (seat >= c.numSeats()) return false;
    int32_t local[3], p[3], contact[3], n[3], depth;
    c.seatOffset(seat, local);
    local[2] = 0x1428;
    c.localToWorld(local, p);
    Collision::Candidates cand;
    collision.candidates(p, 0x1400, false, cand);
    for (const Collision::Box* b : cand.boxes)
        if (Collision::sphereVBox(p, 0x1400, *b, contact, n, depth)) return false;
    for (const Vehicle& o : cars) {
        if (&o == &c) continue;
        Collision::Box b{};
        b.cx = o.pos[0]; b.cy = o.pos[1]; b.cz = o.pos[2] + o.hz;
        b.hx = o.hx; b.hy = o.hy; b.hz = o.hz;
        b.angle = (int16_t)-o.heading();
        if (Collision::sphereVBox(p, 0x1400, b, contact, n, depth)) return false;
    }
    c.doorSpawnPoint(seat, local);
    c.localToWorld(local, p);
    const Collision::Ground gr = collision.ground(p[0] / 4096.f, p[1] / 4096.f, c.pos[2] / 4096.f);
    return c.pos[2] / 4096.f - gr.z <= 1.f && gr.normal[2] * 4096.f > (float)0xB4E;
}

void Game::finishEnter(Vehicle& c) {   // RunPostEnterSeat: in the seat; the door shuts
    // cNewGetInVehicle::HandleRoofLights: the player silences any vehicle but the emergency ones
    bool emergency = false;
    for (int id : {0x12, 0x22, 4, 7, 3, 0x25, 8, 6}) emergency |= c.infoId == id;
    if (!emergency) c.siren = false;
    if (!c.isBike()) c.closeDoor(task.seat);
    else c.bikeMounted = 1;
    c.seatUser[task.seat] = -2;
    c.seatBooked[task.seat] = 0;   // (a ped on his way to it comes too late)
    playerSeat = task.seat;
    c.engineOn = !c.needsHotwiring();   // (a car to hotwire starts when it is hotwired)
    c.keep = true;   // a car the player used is not cleaned up (cVehicle +0x945 bit 3)
    c.scriptKeeps = false;   // (nor when its script lets go)
    player.hidden = true;
    player.attached = false;
    playerCar = (int)(&c - cars.data());
    Plugins_EmitEvent(CTW_EVENT_PLAYER_ENTERED_VEHICLE, c.uid, c.infoId);
    int32_t previousView[3]; camera.position(previousView);
    carCam.inherit(previousView, camera.yaw, camera.pitch(), camera.blockedFrames());
}

void Game::startExit() {   // cExitCar: which way out depends on the speed (mInstructionsWheeledVehicle)
    Vehicle& c = cars[playerCar];
    int32_t sp = (int32_t)std::sqrt((double)c.vel[0] * c.vel[0] + (double)c.vel[1] * c.vel[1]);
    if (sp >= 164637) return;   // too fast to get out
    task = CarTask{};
    task.car = playerCar;
    task.seat = playerSeat;
    task.op = sp < 14634 ? CarTask::ClimbOut : CarTask::Braking;   // (54879..164637 would roll out: not ported, brakes)
    if (task.op == CarTask::ClimbOut) task.heading = -1;           // OP_OPENDOOR this frame, the animation next frame
}

bool Game::tickTask(bool stickHeld, int16_t stickHeading) {
    if (task.op == CarTask::None) return false;
    if (task.boat) return tickBoatTask(stickHeld, stickHeading);
    if (task.car < 0 || task.car >= (int)cars.size() || cars[task.car].dead() || player.dead) {
        task = CarTask{};
        player.attached = false;
        return false;
    }
    Vehicle& c = cars[task.car];
    const int body = player.bodySet * 0x113;
    auto place = [&]() {   // cAttachedManager: the ped follows the car
        c.localToWorld(task.off, player.pos);
        player.setHeading((int16_t)(c.heading() + task.heading));
        player.vel[0] = player.vel[1] = player.vel[2] = 0;
    };
    switch (task.op) {
    case CarTask::GotoDoor: {   // cGotoTargetOnFootStraightLine to the door (arrives within 2 units)
        // cGetInVehiclePlayer: pushing the stick away from the way the ped faces cancels
        if (stickHeld) {
            int s = (int)(sinf(stickHeading * 9.587378e-05f) * 4096), co = (int)(cosf(stickHeading * 9.587378e-05f) * 4096);
            if ((int64_t)player.fwd[0] * s + (int64_t)player.fwd[1] * co < 0) { task.op = CarTask::None; return false; }
        }
        int32_t sp[3], w[3];
        carDoorTarget(w);
        if (task.waypointIndex < task.waypointCount) return false;
        c.doorSpawnPoint(task.door, sp);
        c.localToWorld(sp, w);
        if (dist2d(player.pos, w) > 0x2000) return false;   // the normal on-foot update walks there (see tick)
        task.off[0] = sp[0]; task.off[1] = sp[1]; task.off[2] = sp[2];
        player.attached = true;
        if (c.isBike()) {   // no door: straight on (AddSlideIntoSeatAnim 0x5A / 0x5B, rising 1.0 above the seat height)
            task.heading = 0;
            int32_t seat[3];
            c.seatOffset(task.seat, seat);
            int32_t d[3] = {seat[0] - task.off[0], seat[1] - task.off[1], seat[2] - task.off[2] + 0x1000};
            int32_t rel[3] = {player.pos[0] - c.pos[0], player.pos[1] - c.pos[1], player.pos[2] - c.pos[2]};
            bool right = (int64_t)c.right[0] * rel[0] + (int64_t)c.right[1] * rel[1] + (int64_t)c.right[2] * rel[2] > 0;
            player.playOneShot(0x5A, 0x5B, right);
            constantVelocity(pedSprites, 0x5A + body, d, task.vel);
            task.op = CarTask::SlideIn;
            place();
            return true;
        }
        // op 3: face the car and open the door (6/7; the right side plays 8/9 flipped)
        task.heading = (task.seat & 1) ? -0x4000 : 0x4000;
        if (c.hasDoor(task.seat) && !c.doorOpen(task.seat)) c.openDoor(task.seat);
        if (task.seat & 1) player.playOneShot(8, 9, true);
        else player.playOneShot(6, 7, false);
        task.op = CarTask::OpenDoor;
        place();
        return true;
    }
    case CarTask::OpenDoor: {
        place();
        if (!player.stepOneShot(&pedSprites)) return true;
        if (c.seatUser[task.seat] >= 0 && !task.jacked) { task.jacked = true; jackCrime(c); }
        if (!peds.exitOccupant(*this,c,task.seat)) return true;
        // op 8: AddSlideIntoSeatAnim - facing forward, slide from the door to the seat while sinking 0.8
        task.heading = 0;
        int32_t seat[3];
        c.seatOffset(task.seat, seat);
        int32_t d[3] = {seat[0] - task.off[0], seat[1] - task.off[1], -0xCCC};
        int32_t rel[3] = {player.pos[0] - c.pos[0], player.pos[1] - c.pos[1], player.pos[2] - c.pos[2]};
        bool right = (int64_t)c.right[0] * rel[0] + (int64_t)c.right[1] * rel[1] + (int64_t)c.right[2] * rel[2] > 0;
        player.playOneShot(0xC, 0xD, right);
        constantVelocity(pedSprites, 0xC + body, d, task.vel);
        task.op = CarTask::SlideIn;
        place();
        return true;
    }
    case CarTask::SlideIn: {
        bool done = player.stepOneShot(&pedSprites);
        if (!done) for (int i = 0; i < 3; ++i) task.off[i] += task.vel[i];
        place();
        if (!done) return true;
        if (task.shuffle) {
            // RunReadPlan checks the victim of the next op before sliding across. Wait for the driver's exit
            // task to release the seat, as on direct entry; never overwrite a still-seated occupant.
            if (c.seatUser[0] >= 0 && !task.jacked) { task.jacked = true; jackCrime(c); }
            if (!peds.exitOccupant(*this, c, 0)) return true;
            // plan {6, 1}, op 1: the passenger's door shuts and AddSlideIntoSeatAnim with the shuffle flag (+0x73)
            // slides across to the driver's seat (0x92 / 0x93, flipped from the right-hand side, sinking 0.8)
            c.closeDoor(task.seat);
            task.shuffle = false;
            task.seat = 0;
            int32_t seat[3];
            c.seatOffset(0, seat);
            int32_t d[3] = {seat[0] - task.off[0], seat[1] - task.off[1], -0xCCC};
            int32_t rel[3] = {player.pos[0] - c.pos[0], player.pos[1] - c.pos[1], player.pos[2] - c.pos[2]};
            const bool right = (int64_t)c.right[0] * rel[0] + (int64_t)c.right[1] * rel[1] + (int64_t)c.right[2] * rel[2] > 0;
            player.playOneShot(0x92, 0x93, right);
            constantVelocity(pedSprites, 0x92 + body, d, task.vel);
            return true;
        }
        finishEnter(c);
        task.op = CarTask::None;
        return true; // this frame's entry task still owns the ped; do not run walking after taking the seat
    }
    case CarTask::Braking: {   // OP 2: stop the car first (SetNextOperation each frame)
        int32_t sp = (int32_t)std::sqrt((double)c.vel[0] * c.vel[0] + (double)c.vel[1] * c.vel[1]);
        if (sp < 14634) { task.op = CarTask::ClimbOut; task.heading = -1; }
        return true;
    }
    case CarTask::ClimbOut: {
        if (task.heading == -1) {   // OP_OPENDOOR, then OP_PLAY_ANIM next frame
            if (!c.isBike()) c.openDoor(task.seat);
            task.heading = -2;
            return true;
        }
        if (task.heading == -2) {   // OP_PLAY_ANIM: from the seat (2.5 lower) to the door's spawn point, 0.5 back
            c.seatOffset(task.seat, task.off);
            task.off[2] += c.isBike() ? 0x1000 : -0x2800;   // (a bike's rider starts 1.0 above the seat)
            task.heading = 0;
            c.doorSpawnPoint(task.seat, task.end);
            task.end[1] -= 0x800;
            int32_t d[3] = {task.end[0] - task.off[0], task.end[1] - task.off[1], task.end[2] - task.off[2]};
            int anim = c.isBike() ? 0x54 : 0xE;   // AddExitBikeAnimation / AddExitCarAnimation
            player.playOneShot(anim, anim + 1, (task.seat & 1) != 0);
            constantVelocity(pedSprites, anim + body, d, task.vel);
            player.hidden = false;
            player.attached = true;
            c.seatUser[task.seat] = -1;
            place();
            return true;
        }
        bool done = player.stepOneShot(&pedSprites);
        if (!done) for (int i = 0; i < 3; ++i) task.off[i] += task.vel[i];
        place();
        if (!done) return true;
        if (!c.isBike()) c.closeDoor(task.seat);   // "ExitCar closeDoor"
        if (playerSeat == 0) c.engineOn = false;
        c.localToWorld(task.end, player.pos);
        player.attached = false;
        player.placeOnGround(&collision);
        Plugins_EmitEvent(CTW_EVENT_PLAYER_EXITED_VEHICLE, c.uid, c.infoId);
        playerCar = -1;
        int32_t previousView[3]; uint16_t viewYaw, viewPitch; uint32_t blocked;
        leaveCarView(previousView, viewYaw, viewPitch, blocked);
        camera.reset(player.pos, player.heading());
        camera.inherit(previousView, viewYaw, viewPitch, blocked);
        task.op = CarTask::None;
        return false;
    }
    default: break;
    }
    return false;
}

// ---- the player's boat (Bateaux D): cNewGetInVehicle, cPlayer::FillInDrivingYoke and cExitCar for a cBoat ---------
static const int32_t kEnterExitRadius = 0x1400;   // ENTER_EXIT_RADIUS (1.25)

// A vehicle's collision box, as doorClear builds it.
template <class V> static Collision::Box entityBox(const V& o) {
    Collision::Box b{};
    b.cx = o.pos[0]; b.cy = o.pos[1]; b.cz = o.pos[2] + o.hz;
    b.hx = o.hx; b.hy = o.hy; b.hz = o.hz;
    b.angle = (int16_t)-o.heading();
    return b;
}

// The vehicles a sphere at p (or moving a -> p) touches, but for `skip` (the predicate excluding the boat).
static bool sphereHitsVehicle(const Game& g, const int32_t* a, const int32_t p[3], int32_t r, const Boat* skip) {
    int32_t contact[3], n[3], depth, t;
    auto hit = [&](const Collision::Box& box) {
        return a ? Collision::sweptSphereVBox(a, p, r, box, contact, t) : Collision::sphereVBox(p, r, box, contact, n, depth);
    };
    for (const Vehicle& o : g.cars) if (hit(entityBox(o))) return true;
    for (const Boat& o : g.boats) if (&o != skip && hit(entityBox(o))) return true;
    return false;
}

bool Game::boatDoorClear(const Boat& b, int seat) {
    // cVehicle::IsDoorValid's world test, as doorClear for a car, with its boat branch: the sphere at the seat's offset
    // (ENTER_EXIT_RADIUS + 0.01 up) is put ENTER_EXIT_RADIUS above the ground (or the water) under it. It must not
    // touch the static world's boxes or another vehicle, and the ground at the door's spawn point must be at most a
    // unit below the boat and not steeper than 0xB4E. (As doorClear: the drop from 50 units above is not ported; the
    // sphere is tested where it is, against boxes only.)
    if (seat >= b.numSeats()) return false;
    int32_t local[3], p[3], contact[3], n[3], depth;
    b.seatOffset(seat, local);
    local[2] = kEnterExitRadius + 0x28;
    b.localToWorld(local, p);
    p[2] = (int32_t)lroundf(collision.ground(p[0] / 4096.f, p[1] / 4096.f, p[2] / 4096.f).z * 4096.f) + kEnterExitRadius;
    Collision::Candidates cand;
    collision.candidates(p, kEnterExitRadius, false, cand);
    for (const Collision::Box* box : cand.boxes)
        if (Collision::sphereVBox(p, kEnterExitRadius, *box, contact, n, depth)) return false;
    if (sphereHitsVehicle(*this, nullptr, p, kEnterExitRadius, &b)) return false;
    b.doorSpawnPoint(seat, local);
    b.localToWorld(local, p);
    const Collision::Ground gr = collision.ground(p[0] / 4096.f, p[1] / 4096.f, b.pos[2] / 4096.f);
    return b.pos[2] / 4096.f - gr.z <= 1.f && gr.normal[2] * 4096.f > (float)0xB4E;
}

void Game::startEnterBoat(int index) {   // cVehicle::GetPlan for a boat's driver's seat (as startEnter for a car)
    Boat& b = boats[index];
    task = CarTask{};
    task.op = CarTask::GotoDoor;
    task.boat = true;
    task.car = index;
    int32_t local[3], d0[3], d1[3];
    b.doorSpawnPoint(0, local); b.localToWorld(local, d0);
    b.doorSpawnPoint(1, local); b.localToWorld(local, d1);
    auto dist2 = [&](const int32_t* w) {
        const int64_t dx = w[0] - player.pos[0], dy = w[1] - player.pos[1], dz = w[2] - player.pos[2];
        return dx * dx + dy * dy + dz * dz;
    };
    const bool driverSide = dist2(d1) >= dist2(d0);   // GetPedFacingToVehicleSide
    // ops 9 / 10 (IsDoorValidForBike: a single seat): straight on from the nearer side, without a position test
    if (b.numSeats() <= 1) { task.door = driverSide ? 0 : 1; return; }
    // {1} the driver's side, {6, 1} in on the passenger's side and across, {100} warp in (the passenger's side tries
    // {6, 1} first), with the boat branch of IsDoorValid
    const bool viaPassenger = b.seatUser[0] != -2 && b.seatUser[1] == -1 && boatDoorClear(b, 1);
    const bool driverDoor = boatDoorClear(b, 0);
    if (driverSide ? driverDoor : !viaPassenger && driverDoor) return;
    if (viaPassenger) { task.seat = task.door = 1; task.shuffle = true; return; }
    finishEnterBoat(b);   // cNewGetInVehicle::HandleWarp
    task = CarTask{};
}

void Game::finishEnterBoat(Boat& b) {   // RunPostEnterSeat: in the seat
    b.seatUser[task.seat] = -2;
    playerSeat = task.seat;
    // Not ported: an open-topped boat's driver drawn at cBoat::GetPedRenderPos (cPed::Render); the port hides him in it
    player.hidden = true;
    player.attached = false;
    playerBoat = (int)(&b - boats.data());
    Plugins_EmitEvent(CTW_EVENT_PLAYER_ENTERED_VEHICLE, b.uid, b.infoId);
    // cCamera::CreateNextCameraType: a vehicle of type 2 or 3 gets cFollowBoatCam, tweened from the outgoing view
    int32_t previousView[3]; camera.position(previousView);
    boatCam.setBehind(b);
    boatCam.inherit(previousView, camera.yaw, camera.pitch(), camera.blockedFrames());
}

Boat::Controls Game::boatControls() {
    // cPlayer::FillInDrivingYoke: +0x38 accelerate +1 / brake -1 (both held: 0), +0x3C steer -1 / +1 (the stick past
    // 0.15), +0x60 the handbrake. A boat (vehicle type 2 / 3) skips the snap-to-axis steer, the only writer of +0xA2;
    // +0x99 and +0xA5 are not the player's. (cBoat::Act reads no burnout button.)
    Boat::Controls c;
    if (gameKeyboard() && !cutscene) {
        const Uint8* ks = SDL_GetKeyboardState(nullptr);
        const HostPad& pad = Host_Pad();
        const bool gas = ks[SDL_SCANCODE_W] || ks[SDL_SCANCODE_UP] || (pad.connected && pad.rt > 0.5f);
        const bool brake = ks[SDL_SCANCODE_S] || ks[SDL_SCANCODE_DOWN] || (pad.connected && pad.lt > 0.5f);
        if (gas != brake) c.throttle = gas ? 0x1000 : -0x1000;
        const bool l = ks[SDL_SCANCODE_A] || ks[SDL_SCANCODE_LEFT] || (pad.connected && pad.lx < -0.15f);
        const bool r = ks[SDL_SCANCODE_D] || ks[SDL_SCANCODE_RIGHT] || (pad.connected && pad.lx > 0.15f);
        if (l) c.steer = -0x1000;
        else if (r) c.steer = 0x1000;
        c.handbrake = ks[SDL_SCANCODE_SPACE] || (pad.connected && pad.a);
    }
    if (scriptedInput) {
        c.throttle = scriptedDrive * 0x1000; c.steer = scriptedSteer * 0x1000;
        c.handbrake = scriptedHandbrakeFrame >= 0 && (int)frame >= scriptedHandbrakeFrame;
    }
    if (arrestStopVehicle || arrestGrabbed || hotwiring.active()) c = Boat::Controls{};
    return c;
}

void Game::startExitBoat() {   // cPlayerInVehicle: the exit button -> cExitCarPlayer (state 1)
    task = CarTask{};
    task.op = CarTask::LeaveBoat;
    task.boat = true;
    task.car = playerBoat;
    task.seat = playerSeat;
    task.exitState = 1;
}

// cExitCar::GetEntryOffsetFromOp: where an exit op puts the ped (the boat's frame), half a unit back
static void boatEntryOffset(const Boat& b, int op, int32_t o[3]) {
    o[0] = o[1] = o[2] = 0;
    if (op >= 1 && op <= 4) b.doorSpawnPoint(op - 1, o);
    else if (op == 10) { b.doorSpawnPoint(0, o); o[0] = -o[0]; }
    else if (op == 1001) o[1] = kEnterExitRadius + b.hy;
    else if (op == 1002) o[1] = -kEnterExitRadius - b.hy;
    else if (op == 1003) o[2] = 0x2000;
    o[1] -= 0x800;
}

// cExitCar::GetExitOffsetFromOp: where the ped starts (the boat's frame); returns the seat it leaves by (4: none)
static int boatExitOffset(const Boat& b, int op, int32_t o[3]) {
    o[0] = o[1] = o[2] = 0;
    if (op >= 1 && op <= 4) { b.seatOffset(op - 1, o); return op - 1; }
    if (op == 10) { b.seatOffset(0, o); o[0] = -o[0]; }
    else if (op == 1001) o[1] = kEnterExitRadius + b.hy;
    else if (op == 1002) o[1] = -kEnterExitRadius - b.hy;
    else o[2] = 0x2000;   // 1003: on top
    return 4;
}

bool Game::boatExitClear(const Boat& b, int op, const int32_t seat[3], const int32_t exit[3], bool boatRule) {
    // cExitCar::CanGetOutOfCarInThisPosition: nothing at the exit point (GetSphereCollision 0x8000000C, not the boat),
    // nothing on the way from the seat (0x80000F08: its boxes include CCollision::mBox, the slab on the ground or
    // water under the seat, as GenerateBoxCandidateList adds it). Not ported: the 0x8000000C query's flag 4 entities
    // and the sweep's cylinders and meshes - the port's sphere queries take boxes and the vehicles.
    if (sphereHitsVehicle(*this, nullptr, exit, kEnterExitRadius, &b)) return false;
    int32_t contact[3], n[3];
    if (collision.ok() && collision.sweptSphereHitsBoxes(seat, exit, kEnterExitRadius, contact, n)) return false;
    if (sphereHitsVehicle(*this, seat, exit, kEnterExitRadius, &b)) return false;
    if (!boatRule) return collision.ground(exit[0] / 4096.f, exit[1] / 4096.f, exit[2] / 4096.f).surface != 2;
    // cExitCar::CheckExitValidityForBoat: out into the water only when the opposite way has no dry exit
    int other;
    switch (op) {
    case 1: other = (unsigned)b.numSeats() < 2 ? 10 : 2; break;
    case 2: case 10: other = 1; break;
    case 3: other = 4; break;
    case 4: other = 3; break;
    case 1001: other = 1002; break;
    case 1002: other = 1001; break;
    default: return true;
    }
    if (collision.ground(exit[0] / 4096.f, exit[1] / 4096.f, exit[2] / 4096.f).surface != 2) return true;
    return !boatExitValid(b, other, false);
}

bool Game::boatExitValid(const Boat& b, int op, bool boatRule) {   // cExitCar::CheckExitValidity for a boat
    int32_t seatL[3], exitL[3], seatW[3], exitW[3];
    if ((op >= 1 && op <= 4) || op == 10) {
        const int seat = op == 10 ? 0 : op - 1;
        if (op != 10 && seat >= b.numSeats()) return false;
        b.seatOffset(seat, seatL);
        boatEntryOffset(b, op, exitL);
        seatL[2] = exitL[2] = kEnterExitRadius;
        b.localToWorld(seatL, seatW);
        b.localToWorld(exitL, exitW);
        // the boat branch: on flat ground (and but for op 10 not water) both go ENTER_EXIT_RADIUS + 0.01 above it
        const Collision::Ground g = collision.ground(exitW[0] / 4096.f, exitW[1] / 4096.f, (exitW[2] + kEnterExitRadius) / 4096.f);
        const int16_t tilt = (int16_t)(uint16_t)((uint16_t)lroundf(g.normal[2] * 4096.f) - 0x1000);
        if ((tilt < 0 ? -tilt : tilt) <= 0x27 && (op == 10 || g.surface != 2))
            seatW[2] = exitW[2] = (int32_t)lroundf(g.z * 4096.f) + kEnterExitRadius + 0x28;
    } else if (op == 1001 || op == 1002) {   // over the bow or the stern
        const int32_t reach = kEnterExitRadius + b.hy;
        for (int k = 0; k < 3; ++k) {
            const int32_t along = (int32_t)(((int64_t)b.fwd[k] * reach) >> 12);
            exitW[k] = b.pos[k] + (op == 1001 ? along : -along) + (int32_t)(((int64_t)kEnterExitRadius * b.up[k]) >> 12);
            seatW[k] = b.pos[k];
        }
    } else return false;
    return boatExitClear(b, op, seatW, exitW, boatRule);
}

int Game::boatExitOp(const Boat& b) {   // cExitCar::GetExitOffset: the first plan whose op passes, else 1003
    static const int kDriver[6] = {1, 2, 3, 4, 1001, 1002};   // cSeats::mExitCarPlan, the driver's seat
    static const int kSingle[4] = {1, 10, 1001, 1002};        // cSeats::mSingleSeatExitCarPlan
    const bool several = (unsigned)b.numSeats() > 1;
    for (int i = 0; i < (several ? 6 : 4); ++i)
        if (boatExitValid(b, several ? kDriver[i] : kSingle[i], true)) return several ? kDriver[i] : kSingle[i];
    return 1003;   // no way out: seat 4, op 1003, on top 2.0 up
}

bool Game::tickBoatTask(bool stickHeld, int16_t stickHeading) {
    if (task.car < 0 || task.car >= (int)boats.size() || player.dead) {
        task = CarTask{};
        player.attached = false;
        return false;
    }
    Boat& b = boats[task.car];
    const int body = player.bodySet * 0x113;
    auto place = [&]() {   // cAttachedManager: the ped follows the boat
        b.localToWorld(task.off, player.pos);
        player.setHeading((int16_t)(b.heading() + task.heading));
        player.vel[0] = player.vel[1] = player.vel[2] = 0;
    };
    auto slideIntoSeat = [&]() {   // cNewGetInVehicle::AddSlideIntoSeatAnim: a boat's 0x9E / 0x9F (the jet ski's 0x5A / 0x5B)
        task.heading = 0;
        int32_t seat[3];
        b.seatOffset(task.seat, seat);
        int32_t d[3] = {seat[0] - task.off[0], seat[1] - task.off[1], seat[2] - task.off[2]};
        if (!b.openTop()) d[2] = -0xCCC;   // into a closed cabin: sinking 0.8
        const int32_t rel[3] = {player.pos[0] - b.pos[0], player.pos[1] - b.pos[1], player.pos[2] - b.pos[2]};
        const bool right = (int64_t)b.right[0] * rel[0] + (int64_t)b.right[1] * rel[1] + (int64_t)b.right[2] * rel[2] > 0;
        const int anim = b.jetSki() ? 0x5A : 0x9E;
        player.playOneShot(anim, anim + 1, right);
        constantVelocity(pedSprites, anim + body, d, task.vel);
    };
    switch (task.op) {
    case CarTask::GotoDoor: {
        if (stickHeld) {   // cGetInVehiclePlayer: pushing the stick away from the way the ped faces cancels
            int s = (int)(sinf(stickHeading * 9.587378e-05f) * 4096), co = (int)(cosf(stickHeading * 9.587378e-05f) * 4096);
            if ((int64_t)player.fwd[0] * s + (int64_t)player.fwd[1] * co < 0) { task = CarTask{}; return false; }
        }
        // cNewGetInVehicle::Process: more than 20 units from the boat, the entry fails
        const int64_t dx = b.pos[0] - player.pos[0], dy = b.pos[1] - player.pos[1], dz = b.pos[2] - player.pos[2];
        if (dx * dx + dy * dy + dz * dz >= 0x190000001LL) { task = CarTask{}; return false; }
        int32_t sp[3], w[3];
        b.doorSpawnPoint(task.door, sp);
        b.localToWorld(sp, w);
        if (dist2d(player.pos, w) > 0x2000) return false;   // the normal on-foot update walks (or swims) there
        std::copy(sp, sp + 3, task.off);
        player.attached = true;
        slideIntoSeat();   // state 3: a boat has no door to open
        task.op = CarTask::SlideIn;
        place();
        return true;
    }
    case CarTask::SlideIn: {
        const bool done = player.stepOneShot(&pedSprites);
        if (!done) for (int i = 0; i < 3; ++i) task.off[i] += task.vel[i];
        place();
        if (!done) return true;
        if (task.shuffle) {   // plan {6, 1}: op 1 slides across to the driver's seat
            task.shuffle = false;
            task.seat = 0;
            slideIntoSeat();
            return true;
        }
        finishEnterBoat(b);
        task = CarTask{};
        return true;
    }
    case CarTask::LeaveBoat:
        switch (task.exitState) {
        case 1: task.exitState = 2; return true;   // no delay for the player
        case 2: {
            if (b.inWater) { task.exitState = 3; return true; }   // in the water: out at once, whatever the speed
            // SetNextOperation(false) by mInstructionsBoatVehicle: below 21951 straight out (7), below 91465 braking (2)
            // Not ported: 91465..164637's roll-out (state 6, cRollOutOfVehicle) and the 60-frame schedule's
            // SetNextOperation(true): the boat keeps braking, as Game::startExit's car does.
            const uint64_t v2 = (uint64_t)((int64_t)b.vel[0] * b.vel[0] + (int64_t)b.vel[1] * b.vel[1]);
            if ((int32_t)(uint32_t)std::sqrt((double)v2) < 21951) task.exitState = 7;
            const int64_t ahead = (int64_t)b.vel[0] * b.fwd[0] + (int64_t)b.vel[1] * b.fwd[1] + (int64_t)b.vel[2] * b.fwd[2];
            b.yoke = Boat::Controls{};   // the brake yoke against the motion (+0xA5 going ahead)
            b.yoke.throttle = ahead >= 0 ? -0x1000 : 0x1000;
            b.yoke.holdReverse = ahead >= 0;
            return true;
        }
        case 3: task.exitState = 7; return true;   // GetExitOffset, OpenDoor (a boat has no door), then 7
        case 7: {   // GetExitOffset; attached at the exit offset (2.5 lower unless open-topped); AddExitCarAnimation
            task.exitOp = boatExitOp(b);
            const int seat = boatExitOffset(b, task.exitOp, task.off);
            if (!b.openTop()) task.off[2] -= 0x2800;
            task.heading = 0;
            int32_t entry[3], end[3];
            boatEntryOffset(b, task.exitOp, entry);
            std::copy(entry, entry + 3, end);
            if (!((task.exitOp >= 1 && task.exitOp <= 4) || task.exitOp == 10)) boatExitOffset(b, task.exitOp, end);
            // the motion to there, times cVehicle::VehicleScale (1.1)
            int32_t d[3];
            for (int i = 0; i < 3; ++i) d[i] = (int16_t)(((int32_t)(int16_t)(end[i] - task.off[i]) * 0x1199) >> 12);
            player.playOneShot(0xE, 0xF, task.exitOp == 10 || (seat & 1));
            constantVelocity(pedSprites, 0xE + body, d, task.vel);
            // the exit point in the world, not under the ground (+0x40). cVehicle::JackSeat, given the entry point
            // raised the same way, frees the seat.
            b.localToWorld(end, task.end);
            const float endGround = collision.ground(task.end[0] / 4096.f, task.end[1] / 4096.f, task.end[2] / 4096.f).z;
            task.end[2] = std::max(task.end[2], (int32_t)lroundf(endGround * 4096.f));
            b.seatUser[task.seat] = -1;
            b.yoke = Boat::Controls{};   // nobody drives it now
            player.hidden = false;
            player.attached = true;
            place();
            task.exitState = 8;
            return true;
        }
        case 8: {   // the animation; done: off the boat (cPed::OnExitedVehicle), dropped onto the water if it floats
            const bool done = player.stepOneShot(&pedSprites);
            if (!done) for (int i = 0; i < 3; ++i) task.off[i] += task.vel[i];
            place();
            if (!done) return true;
            player.attached = false;
            if (b.inWater) player.pos[2] = (int32_t)lroundf(collision.ground(player.pos[0] / 4096.f, player.pos[1] / 4096.f, player.pos[2] / 4096.f).z * 4096.f);
            Plugins_EmitEvent(CTW_EVENT_PLAYER_EXITED_VEHICLE, b.uid, b.infoId);
            playerBoat = -1;
            int32_t previousView[3]; boatCam.position(previousView);
            camera.reset(player.pos, player.heading());
            camera.inherit(previousView, boatCam.yaw(), boatCam.pitch(), boatCam.blockedFrames());
            task.exitState = 4;
            return true;
        }
        default:   // 4 -> 5: an exit that is no longer valid puts the ped at the exit point
            if (task.exitOp != 1003 && !boatExitValid(b, task.exitOp, true)) std::copy(task.end, task.end + 3, player.pos);
            task = CarTask{};
            return false;
        }
    default: break;
    }
    return false;
}

// the stick angle in game units (clockwise from "up"), as cPad::PadAngle
static int16_t padAngle(float x, float y) { return (int16_t)(atan2f(x, y) * 10430.f); }

// Out of the seat and dead beside the driver's door, a car's or a boat's.
template <class V> void Game::killInVehicle(V& car) {
    uint32_t blocked;
    leaveCarView(deathEye_, deathYaw_, deathPitch_, blocked);
    int32_t door[3]; car.doorSpawnPoint(0, door); car.localToWorld(door, player.pos);
    for (int& occupant : car.seatUser) if (occupant == -2) occupant = -1;
    player.hidden = player.attached = false;
    player.dead = true;
    player.health = 0;
    player.vel[0] = player.vel[1] = player.vel[2] = 0;
    player.placeOnGround(&collision);
    player.playOneShot(0x18, 0x19, false);   // cAnimation: the on-ground death response
    Plugins_EmitEvent(CTW_EVENT_PLAYER_EXITED_VEHICLE, car.uid, car.infoId);
    playerCar = playerBoat = -1; task = CarTask{}; enterPressed = false;
    deathFrames_ = 0; deathCameraSettled_ = false;
    radio.update(*this);
}

void Game::processVehicleReactions() {
    for (Vehicle& car : cars) {
        if (!car.hitBy.pending) continue;
        car.hitBy.pending = false;
        const Vehicle* other = nullptr;
        for (const Vehicle& c : cars) if (c.uid == car.hitBy.uid) { other = &c; break; }
        if (other) vehicleReaction(car, 8, car.hitBy.damage, other->uid, other->pos);
        car.hitBy.damage = 0;
    }
}

void Game::processKnockOffs() {
    for (Vehicle& car : cars) {
        if (!car.knockOff.pending) continue;
        car.knockOff.pending = false;
        const int32_t dir[3] = {car.knockOff.dir[0], car.knockOff.dir[1], car.knockOff.dir[2]};
        knockOffDriver(car, dir);
    }
}

// cVehicle::SignalPossibleTakeDown(force): only a stamped car (+0x9A0) not yet taken down, and unless forced only one
// on screen (+0x77 bit 1: the port's screenTimer) that the player's camera sees whole (cBaseCam::CanSeeAll(position,
// +0x68) & 2), with the player wanted (cPlayer::WantedLevel) unless the car has a pretend level of its own (+0x9A4,
// which only scripts set). (Boats, ClassId 0x29..0x2B, and a tank without +0x64 bit 1 never are: the port has neither.)
bool Game::signalPossibleTakeDown(Vehicle& car, bool force) {
    const bool unseen = !force && (car.screenTimer != 0xFF || !(view.canSeeAll(car.pos, car.boundRadius()) & 2));
    if (car.takenDown || !car.takeDownTimer || unseen) return false;
    if (!car.pursuitLevel && !wanted.level()) return false;
    car.setTakenDown(true);
    onTakeDown(car.uid, car.pursuitLevel != 0);
    return true;
}

// cPlayer::OnTakeDown: cMiniHud::OnTakedown(car) before cWantedManager::OnTakeDown, neither for a car with a pretend level
// (+0x9A4); then every script process's HandleDataEvent.
// Not ported: +0x123C = gGameFrameCounter (nothing the port has reads it), the event of a car with no pretend level (the
// processes that take it are not in the port)
void Game::onTakeDown(uint32_t vehicleUid, bool pretend) {
    if (pretend) { pretendTakeDowns.processList(true); return; }
    gameplayHud.onTakedown(vehicleUid);
    wanted.onTakeDown();
}

void Game::knockOffDriver(Vehicle& car, const int32_t dir[3]) {   // cVehicle::KnockOffDriver
    {
        if (playerCar < 0 || &car != &cars[playerCar]) { peds.knockOffDriver(*this, car, dir); return; }
        // cSeats::HelperWarpOutOf: the player leaves the seat at once, at the vehicle's position
        for (int& occupant : car.seatUser) if (occupant == -2) occupant = -1;
        player.hidden = player.attached = false;
        std::copy(car.pos, car.pos + 3, player.pos);
        player.vel[0] = player.vel[1] = player.vel[2] = 0;
        player.placeOnGround(&collision);
        Plugins_EmitEvent(CTW_EVENT_PLAYER_EXITED_VEHICLE, car.uid, car.infoId);
        playerCar = -1; task = CarTask{}; enterPressed = false;
        int32_t previousView[3]; uint16_t viewYaw, viewPitch; uint32_t blocked;
        leaveCarView(previousView, viewYaw, viewPitch, blocked);
        camera.reset(player.pos, player.heading());
        camera.inherit(previousView, viewYaw, viewPitch, blocked);
        radio.update(*this);
        // cVehicle::KnockOffDriver's damage: type 21, one point, effects 1 and 1, weapon 0x1D (the fall grunt, state 6
        // and a drop of blood follow in cPed::Damage). Not ported: the aggressor that caused the knock-off as the source.
        DamageInfo fall = DamageInfo::from(DamageInfo::NoSource, 0, 1, 21);
        for (int k = 0; k < 3; ++k) fall.dir[k] = dir[k];
        fall.effect = fall.fatalEffect = 1;
        fall.weaponType = 0x1D;
        DamageTarget target;
        target.player = true;
        Damage(*this, target, fall);
        if (player.dead) {
            leaveFootView(deathEye_, deathYaw_, deathPitch_);
            deathFrames_ = 0; deathCameraSettled_ = false;
        }
    }
}

void Game::pullPlayerOutOfCar() {   // Gui::cSinkingCarApp::PullPlayerOutOfCar -> cVehicle::RemovePed(player, false, false)
    if (playerCar >= 0 && playerCar < (int)cars.size()) pullPlayerOut(cars[playerCar]);
    else if (playerBoat >= 0 && playerBoat < (int)boats.size()) pullPlayerOut(boats[playerBoat]);
}

template <class V> void Game::pullPlayerOut(V& car) {
    for (int& occupant : car.seatUser) if (occupant == -2) occupant = -1;
    player.hidden = player.attached = false;
    std::copy(car.pos, car.pos + 3, player.pos);
    player.vel[0] = player.vel[1] = player.vel[2] = 0;
    player.placeOnGround(&collision);
    Plugins_EmitEvent(CTW_EVENT_PLAYER_EXITED_VEHICLE, car.uid, car.infoId);
    int32_t previousView[3]; uint16_t viewYaw, viewPitch; uint32_t blocked;
    leaveCarView(previousView, viewYaw, viewPitch, blocked);
    playerCar = playerBoat = -1; task = CarTask{}; enterPressed = false;
    camera.reset(player.pos, player.heading());
    camera.inherit(previousView, viewYaw, viewPitch, blocked);
    radio.update(*this);
}

// cPlayer::Process (in-vehicle tail):
// 1. Driving a vehicle whose alarm is sounding (+0x96C != 0) with 0 wanted level while a cop sees the player
//    registers crime 0xC every 8 frames ((gGameFrameCounter & 7) == 0).
// 2. When the vehicle is in water (+0x64 bit 1, not a boat) and AllowSinkingCarMinigameAutoStart (+0x1745) is on
//    and the player is not exiting/rolling out or already in a minigame: if sinkingStyle == 4 (info +0x8E & 0xE000
//    == 0x8000), or open-top (cVehicle::IsOpenTop), or another PDA app is open, KnockOffDriver along (-fwd.x, -fwd.y,
//    0); otherwise auto-start Gui::cSinkingCarApp (app 0x55) for the vehicle's sinking style.
void Game::processPlayerInVehicle() {
    if (playerCar < 0 || playerCar >= (int)cars.size() || !player.hidden || player.dead) return;
    Vehicle& me = cars[playerCar];
    if (me.alarmTimer != 0 && wanted.level() == 0 && wanted.copInView(frame) && ((frame & 7u) == 0))
        wanted.registerCrime(0xC, frame);
    // Pay 'n' Spray (GarageHandler::DoneRespray): driving a valid car slowly into an unlocked type-2 garage resprays it
    if (scriptGarages.ready()) {
        const int gIdx = scriptGarages.closest(me.pos, true, false, 2, 0x24);
        if (gIdx < 0) {
            lastResprayGarage_ = -1;
        } else if (gIdx != lastResprayGarage_ && me.speed() < (5 << 12)) {
            if (resprayPlayerCar(scriptGarages.resprayFree(gIdx) ? 0 : 200)) lastResprayGarage_ = gIdx;
        }
    }
    if (!me.inWater || !allowSinkingCarAutoStart || sinkingCar.active() || task.op != CarTask::None) return;
    const int style = me.sinkingStyle();
    const bool otherPdaApp = hotwiring.active() || dumpsterApp.active() || engineSabotage.active() || radio.appOpen();
    if (style == 4 || me.openTop() || otherPdaApp) {
        const int32_t dir[3] = {-me.fwd[0], -me.fwd[1], 0};
        knockOffDriver(me, dir);
        return;
    }
    startSinkingCar(style, [this](bool escaped) {
        hudText.clearHelp();
        if (escaped) pullPlayerOutOfCar();
        restoreCam();
    });
}

// GarageHandler::DoneRespray + cVehicle::Respray: valid car + enough money -> repair, cycle palette 0..24,
// sound event 0x66, +3h clock, clear wanted level, charge $200 and record spentOnPayNSpray.
bool Game::resprayPlayerCar(int cost) {
    if (playerCar < 0 || playerCar >= (int)cars.size()) return false;
    Vehicle& me = cars[playerCar];
    if (me.dead() || !Vehicle::isValidResprayCar(me.infoId) || money < cost) return false;
    me.respray();
    TheSound().respray(me);
    money -= cost;
    stats.addSpentOnPayNSpray((uint32_t)cost);
    TimeCycle& tc = world.timeCycle();
    const uint32_t oldTime = tc.time();
    tc.setTime(oldTime + (3u << 12));
    tc.evaluate();
    if ((int32_t)tc.time() < (int32_t)oldTime) {
        tc.day = tc.day + 1 == 7 ? 0 : tc.day + 1;
        stats.incDaysPassedInGame();
    }
    wanted.scriptSetLevel(0, false, false, true);
    return true;
}

void Game::processVehicleDeaths() {
    for (Vehicle& car : cars) {
        if (!car.justDied) continue;
        car.justDied = false;
        if (multiplayerWorld.client()) continue; // host health/destruction and explosion event own the outcome
        if (!car.diedInWater) car.explosionDebris(carModel(car.infoId));
        peds.releaseOccupants(*this,car,true);
        Plugins_EmitEvent(CTW_EVENT_VEHICLE_DESTROYED, car.uid, car.infoId);
        // cVehicle::Damage: type 14 (drowning in water) skips CreateDebris and AddExplosion. Otherwise vehicles 7, 15
        // and 53 blow up as a type-6 cExplosionBigVehicle, the rest as an ordinary type-4 generic explosion.
        if (!car.diedInWater) {
            bool queued;
            if (car.infoId == 7 || car.infoId == 15 || car.infoId == 53) {
                const int32_t still[3] = {0, 0, 0};
                queued = addBigExplosion(car.pos, 6, 0x1000, still);
            } else {
                Explosion explosion{{car.pos[0],car.pos[1],car.pos[2]},3};
                queued = queueExplosion(explosion);
                if (queued) shakeNearExplosion(car.pos);
            }
            // the culprit is the car's LastDamagedBy: when that is the player, AddExplosion registers the explosion as
            // a crime (RegisterExplosionAsCrime for the generic blast, RegisterCrime(11) for the big one). A car he
            // drives counts as him.
            if (queued && (car.lastDamagedBy == kPlayerOnFoot || (playerCar >= 0 && car.lastDamagedBy == cars[playerCar].uid)))
                wanted.registerCrime(WantedManager::Explosion, frame);
        }
        if (playerCar >= 0 && &car == &cars[playerCar]) killInVehicle(car);
    }
    // Blast callbacks can smash explosive props and append to this queue. Copy the firing entry and defer
    // newborn explosions until the next tick; never retain a vector reference across a callback.
    const size_t count = explosions_.size();
    for (size_t i = 0; i < count; ++i) {
        const int kind = explosions_[i].type;
        if ((kind == 6 || kind == 7 || kind == 8 || kind == 9 || kind == 10 || kind == 11) && !explosions_[i].fired) {
            Explosion special = explosions_[i];   // its blast may queue more explosions
            if (special.type == 11) processHotDogExplosion(special);
            else if (special.type == 10) processWaterExplosion(special);
            else if (special.type == 8 || special.type == 9) processSplashExplosion(special);
            else processBigExplosion(special);
            explosions_[i] = special;
            continue;
        }
        if (explosions_[i].fired) { // generic explosion remains in its final state for eleven Process calls
            ++explosions_[i].delay;
            if (explosions_[i].type == 2 && explosions_[i].delay == 1) {   // cExplosionMolotov state 2: the blast
                const Explosion explosion = explosions_[i];
                affectExplosion(explosion);
                ExplosionDebris::create(explosion.pos, 2);
                TheParticles().add<ExplosionCloud>(explosion.pos,2,2,explosion.scale,0,0,5u);
            }
            continue;
        }
        if (--explosions_[i].delay > 0) continue;
        const Explosion explosion = explosions_[i];
        explosions_[i].fired = true; explosions_[i].delay = 0;
        if (explosion.type == 2) TheSound().scriptSfx(explosion.pos, 611, 127, 400);   // cExplosionMolotov
        else TheSound().explosion(*this, explosion.pos);
        TheParticles().add<ExplosionFlash>(explosion.pos,explosion.type,explosion.scale);
        if (explosion.type == 2) fires.molotov(*this, explosion.pos, true);   // the player threw it
        // cExplosionFlashBang::Process, state 0: DazeEntities(30 units, 900 squared, 250) after the flash
        if (explosion.type == 5) dazeEntities(explosion.pos, 0x1E000, 0x384000, 0xFA);
        // cExplosionMolotov's blast is the next Process (above)
        if (explosion.type == 2 || explosion.type == 5) continue;
        affectExplosion(explosion);
        if (explosion.type == 4) ExplosionDebris::create(explosion.pos, 4);
        TheParticles().add<ExplosionCloud>(explosion.pos,explosion.type,1,explosion.scale,0,0,explosionParticleCount(explosion.pos));
    }
    explosions_.erase(std::remove_if(explosions_.begin(), explosions_.end(),
        [](const Explosion& e) { return e.fired && e.delay >= 11; }), explosions_.end());
}

bool Game::addBigExplosion(const int32_t at[3], int type, int16_t scale, const int32_t velocity[3]) {
    Explosion e{{at[0],at[1],at[2]},0,type,false,scale};
    // cExplosionBigVehicle's constructor (inlined in AddExplosion): the heading of the velocity (-ATan2(-x, y))
    // and whether it moves
    const int angle = std::clamp((int)(atan2f((float)-velocity[0], (float)velocity[1]) * 10430.378f), -32768, 32767);
    e.heading = (int16_t)-angle;
    e.moving = (int64_t)velocity[0] * velocity[0] + (int64_t)velocity[1] * velocity[1] +
               (int64_t)velocity[2] * velocity[2] > 0x28000;
    // AddExplosion's duplicate check only applies to stationary explosions
    if (e.moving) {
        if ((int)explosions_.size() >= GamePool_Count(GamePool::Explosion)) return false;   // the Explosion pool
        multiplayerWorld.captureExplosion(type, at, scale / 4096.f, velocity);
        explosions_.push_back(e); stats.incExplosions(); return true;
    }
    return queueExplosion(e);
}

void Game::processBigExplosion(Explosion& e) {   // cExplosionBigVehicle::Process
    const int32_t before = e.counter;
    e.counter += 2;
    if (e.state == 0) {
        if ((uint32_t)before > 0xFFFFFFFDu) return;
        shakeNearExplosion(e.pos);   // ShakePlayersCameras
        TheParticles().add<ExplosionFlash>(e.pos, 6, 0x1000);
        // AffectEntities(15, 22, 320, half, whole, 0) with the grenade's damage, whatever the scale
        const int damage = Weapons_Info(20).damage;
        affectBlast(ExplosionBlast(e.pos, e.type, 0xF000, 0x16000, (int32_t)(((uint32_t)damage << 11) & 0xFFFFF000u),
                                   (int32_t)((uint32_t)damage << 12)));
        TheParticles().add<ExplosionTwirls>(e.pos, 15);
    } else if (e.state == 1) {
        if (e.counter < (int)Rand16Critical(10) + 10) return;
        TheSound().explosion(*this, e.pos);   // PlayScriptSfx(0x1D2, 127, pos, 1900)
        ExplosionDebris::create(e.pos, 6);
        const unsigned count = explosionParticleCount(e.pos);
        int32_t dir[2] = {0, 0};
        if (e.moving) {
            dir[0] = (int32_t)(sinf((float)e.heading * 9.587378e-05f) * 4096.f);
            dir[1] = (int32_t)(sinf((float)(e.heading + 0x4000) * 9.587378e-05f) * 4096.f);
        }
        TheParticles().add<ExplosionCloud>(e.pos, 6, (unsigned)e.state, e.scale, dir[0], dir[1], count);   // the ring
        TheParticles().add<ExplosionCloud>(e.pos, 6, 0u, e.scale, dir[0], dir[1], count);   // the main cloud
    } else {
        if (e.counter >= 0x15) { e.fired = true; e.delay = 11; }   // Destroy
        return;
    }
    ++e.state;
    e.counter = 0;
}

void Game::addWaterSplash(const int32_t at[3], int type, const int32_t velocity[3], int32_t sourceMass,
                          bool projectileOwner) {
    if (WaterSplashEmitter::aliveCount() > 9) return;   // sNumWaterSplashExplosions
    Explosion e{{at[0],at[1],at[2]},0,type,false,0x1000};
    // the splash's direction: the faller's velocity, a quarter of it (and upwards) once normalised when it is fast
    int32_t d[3] = {0, 0, 0};
    if (sourceMass >= 0) {
        int32_t v[3] = {velocity[0], velocity[1], velocity[2]};
        int32_t z = v[2];
        if ((int64_t)v[0] * v[0] + (int64_t)v[1] * v[1] + (int64_t)v[2] * v[2] > 0x28000) {
            Normalise3(v);
            v[0] >>= 2; v[1] >>= 2;
            z = -(v[2] >> 2);
        }
        d[0] = v[0]; d[1] = v[1]; d[2] = z >> 1;
        e.scale = (int16_t)std::min(sourceMass * 4, 0x3000);
    } else if (projectileOwner) {
        // cExplosionWaterSplashPed's constructor: an owner (cExplosionWaterSplashPed::Owner, the source) of ClassId 0x13..0x21 that is
        // not a vehicle (0x22..0x34) splashes at 0x800; its velocity, zero from the projectiles, leaves the direction 0
        // (a vehicle splashes at 4 x its mass up to 0x3000, any other at 0x2000 for type 8, else 0x1000)
        for (int k = 0; k < 3; ++k) d[k] = 0;
        e.scale = 0x800;
    } else e.scale = type == 8 ? 0x2000 : 0x1000;
    for (int k = 0; k < 3; ++k) e.dir[k] = (int16_t)d[k];
    queueExplosion(e);
}

void Game::processSplashExplosion(Explosion& e) {   // cExplosionWaterSplashPed::Process
    e.counter += 2;
    if (e.state == 0) {   // the splash sound, louder with the scale
        if (e.counter < 3) return;
        const int volume = std::min((int)(((int64_t)e.scale * 100) >> 12) * 100, 0x7F);
        TheSound().scriptSfx(e.pos, 0x313, volume, 0x6A4);
    } else if (e.state == 1) {   // droplets thrown along the fall
        TheParticles().add<WaterSplashEmitter>(e.pos, e.dir, e.scale, 1, true, (uint16_t)0x7F39);
    } else if (e.state == 2) {   // the ring, the plumes and for a big splash a column of droplets
        if (e.counter < 3) return;
        TheParticles().add<WaterSplashEmitter>(e.pos, e.dir, e.scale, 0, false, (uint16_t)0x7F39);
        TheParticles().add<WaterSplashEmitter>(e.pos, e.dir, e.scale, 2, true, (uint16_t)0x7F39);
        if (e.scale >= 0x1000) {
            const int16_t up[3] = {0, 0, (int16_t)(e.dir[2] << 3)};
            TheParticles().add<WaterSplashEmitter>(e.pos, up, (int16_t)(e.scale >> 1), 1, true, (uint16_t)0x7F39);
        }
    } else {
        if (e.counter >= 0x15) { e.fired = true; e.delay = 11; }   // Destroy
        return;
    }
    ++e.state;
    e.counter = 0;
}

void Game::addWaterExplosion(const int32_t at[3]) {
    // AddExplosion's type 10: a plain cBaseExplosion with cExplosionWaterExplosion's vtable (no ground test, which
    // is types 8 and 9's), counted by cStatsManager::IncExplosions in queueExplosion
    queueExplosion(Explosion{{at[0], at[1], at[2]}, 0, 10, false, 0x1000});
}

// cExplosionWaterExplosion::Process. The counter (+0xA0) gains 2 each call; the state is +0xA4.
// 0: to 1. 1: the blast's sight of it (+0x77 bit 1): ShakePlayersCameras(false), PlayScriptSfx(0x1D5, 0x7F, pos,
// 0x2BC), a ring (type 0, scale 0x4000, no emit) and cSmoke::CreateSmoke(Owner, pos, 0x32, 3); to 2 either way.
// 2: after 0x15, AffectEntities(0, 0x7000, 0x140000, 0, 0, 0): a 7-unit push with no damage; in sight
// PlayScriptSfx(0x1D6, ...) and droplets and plumes (types 1 and 2, emitting, scale 0x1800, 0x666 up) at the sea's
// height (z -0x7800); to 3. 3: after 0x15, Destroy (vtable +0x48).
// Not ported: +0x77 bit 1 (the explosion in the camera's view, which the port does not keep for explosions): the
// port takes it as in view, as processSplashExplosion does.
void Game::processWaterExplosion(Explosion& e) {
    e.counter += 2;
    const int16_t none[3] = {0, 0, 0}, up[3] = {0, 0, 0x666};
    switch (e.state) {
    case 0:
        break;
    case 1:
        shakeNearExplosion(e.pos);   // cBaseExplosion::ShakePlayersCameras (its bool is not read)
        TheSound().scriptSfx(e.pos, 0x1D5, 0x7F, 0x2BC);
        TheParticles().add<WaterSplashEmitter>(e.pos, none, (int16_t)0x4000, 0, false, (uint16_t)0x7F39);
        createSmoke(e.pos, 0x32, 3);
        break;
    case 2: {
        if ((uint32_t)e.counter < 0x15) return;
        affectBlast(ExplosionBlast(e.pos, e.type, 0, 0x7000, 0, 0));
        TheSound().scriptSfx(e.pos, 0x1D6, 0x7F, 0x2BC);
        const int32_t sea[3] = {e.pos[0], e.pos[1], (int32_t)0xFFFF8800};
        TheParticles().add<WaterSplashEmitter>(sea, up, (int16_t)0x1800, 1, true, (uint16_t)0x7F39);
        TheParticles().add<WaterSplashEmitter>(sea, up, (int16_t)0x1800, 2, true, (uint16_t)0x7F39);
        break;
    }
    case 3:
        if ((uint32_t)e.counter >= 0x15) { e.fired = true; e.delay = 11; }   // Destroy
        return;
    default:
        return;
    }
    e.counter = 0;
    ++e.state;
}

// cSmoke::cSmoke: +0xA0 the life, +0xA2 the colour, its velocity (+0xA4) zero, at pos with a 10-puff
// cParticleEmitterSmoke. Not ported: the owner's +0x74 for the smoke's vtable +0xE8 (the port's emitters keep no
// world-sector list) and the pool's limit (cGamePoolManager: "Cannot add any more Smoke").
void Game::createSmoke(const int32_t at[3], int16_t life, int8_t colour) {
    Smoke s;
    std::copy(at, at + 3, s.pos);
    s.life = life;
    s.colour = colour;
    s.emitter = TheParticles().add<SmokeEmitter>(at, 10);
    smokes_.push_back(s);
}

// cSmoke::Process: a life of 0 or more loses 2 a frame (unsigned 16-bit); at 2 or below it ends (Destroy, as
// +0x77 bit 0 is clear: life 0) but still puffs this frame. A puff every 8 frames (gGameFrameCounter's low byte
// & 7) with its velocity and colour unless the colour is -1; the emitter is kept at the smoke's place.
void Game::processSmokes() {
    for (Smoke& s : smokes_) {
        if (s.dead) continue;
        if (s.life >= 0) {
            const uint16_t before = (uint16_t)s.life;
            s.life = (int16_t)(before - 2);
            if (before <= 2) { s.life = 0; s.dead = true; }
        }
        if (!s.emitter) continue;
        if ((frame & 7) == 0 && s.colour != -1) {
            const int32_t still[3] = {0, 0, 0};
            s.emitter->addParticle(still, s.colour);
        }
        s.emitter->setPos(s.pos);
        if (s.dead) { TheParticles().remove(s.emitter); s.emitter = nullptr; }
    }
    smokes_.erase(std::remove_if(smokes_.begin(), smokes_.end(), [](const Smoke& s) { return s.dead; }), smokes_.end());
}

void Game::addHotDogExplosion(const int32_t at[3], const int32_t velocity[3]) {
    Explosion e{{at[0],at[1],at[2]},0,11,false,0x1000};
    int32_t dir[3] = {velocity[0], velocity[1], velocity[2]};
    if ((int64_t)dir[0] * dir[0] + (int64_t)dir[1] * dir[1] + (int64_t)dir[2] * dir[2] > 0x63F) Normalise3(dir);
    else { dir[0] = dir[1] = 0; dir[2] = 0x1000; }
    for (int k = 0; k < 3; ++k) e.dir[k] = (int16_t)dir[k];
    queueExplosion(e);
}

void Game::processHotDogExplosion(Explosion& e) {   // cExplosionHotDog::Process
    e.counter += 2;
    if (e.state == 0) {
        const int32_t length2 = e.dir[0] * e.dir[0] + e.dir[1] * e.dir[1] + e.dir[2] * e.dir[2];
        if (length2 >= 1 && e.counter <= 0x7F) {
            // the gas jet: a type-1 muzzle flash two units back along the jet, pointing along it, and a hiss
            int32_t at[3] = {e.pos[0] - (int16_t)(e.dir[0] * 2), e.pos[1] - (int16_t)(e.dir[1] * 2),
                             e.pos[2] - (int16_t)(e.dir[2] * 2)};
            const int angle = std::clamp((int)(atan2f((float)(int16_t)e.dir[0], (float)(int16_t)-e.dir[1]) * 10430.378f),
                                         -32768, 32767);
            muzzleFlashes.add(at, (int16_t)-angle, 1, 0x1000);
            if (e.sfx == -1) e.sfx = TheSound().loopingScriptSfx(e.pos, 0x2A3, 127, 500);
            else TheSound().scriptLoop(e.sfx, e.pos, 127);
            return;
        }
        if (e.sfx != -1) TheSound().stopScriptSfx(e.sfx);
        e.sfx = -1;
        e.counter = 0;
        e.state = 1;
        return;
    }
    if (e.state == 1) {
        // AffectEntities(0, 7, 320, 0, 0, 7): a push with no damage that sets what is close alight
        ExplosionBlast blast(e.pos, 11, 0, 0x7000, 0, 0);
        blast.fireRadius = 0x7000;
        affectBlast(blast);
        TheParticles().add<ExplosionCloud>(e.pos, 11, (unsigned)e.state, (int16_t)0x8CC, 0, 0,
                                           explosionParticleCount(e.pos));
        TheSound().explosion(*this, e.pos);   // PlayScriptSfx(0x1D2, 127, pos, 1900)
        e.counter = 0;
        e.state = 2;
        return;
    }
    if (e.state == 2) { e.counter = 0; e.state = 6; return; }
    if (e.counter >= 0x15) { e.fired = true; e.delay = 11; }   // Destroy
}

void Game::addWeaponExplosion(const int32_t at[3], int type, int16_t scale) {
    // Explosion::AddExplosion: types 0, 1, 3 and 4 are cExplosionGeneric (types 1, 3 and 4 shake the cameras),
    // 2 cExplosionMolotov, 5 cExplosionFlashBang (shakes). The generic and molotov blasts act on their third
    // Process, the flash bang on its first.
    const int delay = type == 5 ? 1 : 3;
    if (!queueExplosion({{at[0],at[1],at[2]},delay,type,false,scale})) return;
    wanted.registerCrime(WantedManager::Explosion, frame);   // RegisterExplosionAsCrime: the player's weapon
    if (type == 1 || type == 3 || type == 5 || (type == 0 && scale >= 0xCCD)) shakeNearExplosion(at);
}

void Game::addPropExplosion(const int32_t at[3], int16_t scale) {
    // cExplosionGeneric: two ticks in state zero, then the blast on the third Process.
    if (queueExplosion({{at[0],at[1],at[2]},3,0,false,scale}) && scale >= 0xCCD) shakeNearExplosion(at);
}

unsigned Game::explosionParticleCount(const int32_t at[3]) const {
    int32_t eye[3];
    if (player.dead || arrested_) std::copy(deathEye_,deathEye_+3,eye);
    else if (minigameCam.active()) minigameCam.position(eye);
    else if (playerCar >= 0) carCam.position(eye);
    else if (playerBoat >= 0) boatCam.position(eye);
    else camera.position(eye);
    int64_t d2 = 0;
    for (int k = 0; k < 3; ++k) { const int64_t d = (int64_t)eye[k]-at[k]; d2 += d*d; }
    const int32_t distance = (int32_t)std::sqrt((double)d2);
    return (unsigned)std::clamp(((distance-10*4096)/5) >> 12,1,8);
}

void Game::shakeNearExplosion(const int32_t at[3]) {
    int32_t playerPos[3]; focus(playerPos);
    if (!CameraShake::nearExplosion(playerPos,at)) return;
    if (playerCar >= 0) carCam.shake(0x2000,0xB33);
    else if (playerBoat >= 0) boatCam.shake(0x2000,0xB33);
    else camera.shake(0x2000,0xB33);
}

void Game::processTimeCycle() {   // cTimeCycle::Process: the clock, the weather each hour, rain and lightning
    // Not ported: Process RenderLightShadows toggles and PDA clock notifications (native shadow chains are absent).
    TimeCycle& tc = world.timeCycle();
    if (clockRunning && !script.timeFrozen) {
        const uint32_t before = tc.time();
        tc.advanceFrames(1);
        const uint32_t now = tc.time();
        if (now >> 12 != before >> 12) {   // the end of an hour
            weather.hourChanged(*this);
            stats.processEndOfHour(wanted.level());   // cStatsManager::ProcessEndOfHour
            emails.processEndOfHour();
            if (now < before) {   // past midnight: cTimeCycle::ProcessEndOfDay
                tc.day = tc.day + 1 == 7 ? 0 : tc.day + 1;
                stats.incDaysPassedInGame();
            }
        }
        // the minute changed: cStatsManager::UpdateTime by the minutes passed
        const uint32_t m0 = (before & 0xFFF) * 60 >> 12, m1 = (now & 0xFFF) * 60 >> 12;
        if (m1 != m0) {
            const int minutes = (int)(m1 > m0 ? m1 - m0 : m1 - m0 + 60);
            stats.updateTime(minutes);   // cStatsManager::UpdateTime, whose last step is the chase timers:
            wanted.updateChaseTime(minutes);   // cPlayer::UpdateChaseTime (the local player is this Game's player)
        }
    }
    weather.tick(*this);
}

void Game::giveMoney(uint32_t amount) {   // cPlayer::GiveMoney: clamped to 0 .. 99,999,999
    money = std::max(std::min((int32_t)((uint32_t)money + amount), 99999999), 0);
}

void Game::takeMoney(uint32_t amount) {   // cPlayer::TakeMoney
    money = std::max(std::min((int32_t)((uint32_t)money - amount), 99999999), 0);
}

bool Game::damagePlayer(int amount) {
    if (amount <= 0 || player.dead || arrested_) return false;
    if (playerCar >= 0 && playerCar < (int)cars.size()) {   // armour first, then out of the vehicle dead
        player.health = std::max(0, player.health - (int)player.fixDamageForArmour((unsigned)amount));
        if (!player.health) killInVehicle(cars[playerCar]);
        return true;
    }
    if (playerBoat >= 0 && playerBoat < (int)boats.size()) {
        player.health = std::max(0, player.health - (int)player.fixDamageForArmour((unsigned)amount));
        if (!player.health) killInVehicle(boats[playerBoat]);
        return true;
    }
    player.takeDamage(amount);
    addBlood(player.pos, 3);
    return true;
}

bool Game::giveWeapon(int type, int ammo, bool replace) {   // cPlayer::GiveWeapon
    if (!playerWeapons.give(type, ammo, replace)) return false;
    stats.incWeaponsPickedUp();
    return true;
}

uint16_t Game::cameraYaw() const {   // the active camera's yaw (cBaseCam +0xE8)
    return minigameCam.active() ? minigameCam.yaw() : playerCar >= 0 ? carCam.yaw()
         : playerBoat >= 0 ? boatCam.yaw() : camera.yaw;
}

void Game::finishShortFrame() {
    updateView();
    updateSectors();
    updatePopulation();
    peds.spriteFades(*this);   // the frame's sprite fade counters, as the frame's drawing steps them
    updateWorldObjects();
    TheParticles().update(frame, world.timeCycle().time(),playerCar >= 0 ? cars[playerCar].pos : player.pos);
    collectSectors();
    TheSound().update(*this);
    Plugins_Tick();
}

void Game::updateDeath() {
    if (!deathStarted_) {   // a death no path set the camera up for (burning, a script): start from the view
        deathStarted_ = true;
        if (deathFrames_ != 0) {
            leaveFootView(deathEye_, deathYaw_, deathPitch_);
            deathFrames_ = 0; deathCameraSettled_ = false;
        }
    }
    ++deathFrames_;
    if (deathTimer_ < 0) {   // cDeathArrestWatcher::PlayerWasted / PlayerArrested: its timer from 0, state 0
        deathTimer_ = 0;
        deathState_ = 0;
        bustedDisplay_ = arrested_;
        if (arrested_) trade.deathArrestClearInventory(*this);
        if (arrested_) stats.incNumberOfTimesBusted();
        else stats.incNumberOfTimesWasted();
    }
    auto approach = [](int32_t& value, int32_t target, int step) { value += std::clamp(target - value, -step, step); };
    if (!deathCameraSettled_) {
        approach(deathEye_[0], player.pos[0], 0x1000);
        approach(deathEye_[1], player.pos[1], 0x1000);
        approach(deathEye_[2], player.pos[2] + 0x8000, 0x800);
        deathPitch_ += (uint16_t)std::clamp((int)(int16_t)(0xC000 - deathPitch_), -0x38E, 0x38E);
        deathYaw_ += (uint16_t)std::clamp((int)(int16_t)-deathYaw_, -0x38E, 0x38E);
        deathCameraSettled_ = deathPitch_ == 0xC000 && deathYaw_ == 0 &&
            std::abs(deathEye_[0] - player.pos[0]) < 0x800 && std::abs(deathEye_[1] - player.pos[1]) < 0x800 &&
            std::abs(deathEye_[2] - player.pos[2] - 0x8000) < 0x800;
    } else deathEye_[2] = std::min(deathEye_[2] + 0x333, 100 * 4096);
}

// cDeathArrestWatcher::Process (cPlayer::ProcessAlways, every frame its timer is running): the timer counts two a
// frame and starts again at each state. 0: the PDA's death app (0x11), the frame shattering. 1: the death camera and
// HUDImpl::DisplayBustedWasted(0x62 / 0x63, font 5, 125 frames, now, the objectives cleared): "WASTED!" / "BUSTED!".
// 2: until the timer reaches 0x76. 3, then 4: six hours pass and the player is reborn at the nearest hospital for
// $200, or the nearest police station for $100 (the stats count what he could pay). 5: the HUD app (0x10) back.
// 6: once the timer reaches 0x15, cScreenFade::FadeIn(12) on the player's fades (it also clears a fade a script or a
// minigame left on the screen, the sinking car's drowning). 7, then 8: the timer stops (-1).
// (State 5's death help, once IsMissionPassed(0x3B1), is for later in the story.)
void Game::processDeathWatcher() {
    if (deathTimer_ < 0) return;
    const int old = deathTimer_;
    deathTimer_ += 2;
    auto next = [this] { ++deathState_; deathTimer_ = 0; };
    switch (deathState_) {
        case 0:
            if (deathScreen.ok()) deathScreen.open(!bustedDisplay_);
            next();
            break;
        case 1:
            hudText.displayBustedWasted(mainText(bustedDisplay_ ? 0x63 : 0x62), 5, 0x7D, true, true);
            next();
            break;
        case 2:
            if (old >= 0x76) { deathState_ = 3; deathTimer_ = 0; }
            break;
        case 3:
            deathState_ = 4;
            deathTimer_ = 0;
            break;
        case 4: {
            deathStarted_ = false;
        const RestartTables::Point* closest = nullptr;
        int64_t best = 0;
        for (const auto& p : arrested_ ? restart_.police : restart_.hospitals) {
            int64_t dx = (int64_t)p.pos[0] - player.pos[0], dy = (int64_t)p.pos[1] - player.pos[1];
            int64_t distance = dx * dx + dy * dy;
            if (!closest || distance < best) { closest = &p; best = distance; }
        }
        for (int i = 0; i < 3; ++i) player.pos[i] = closest ? closest->pos[i] : restartFallback_[i];
        if (closest) player.setHeading((int16_t)(closest->heading * 65536 / 360));
        player.placeOnGround(&collision);
        // From cBustedWastedCamera::Start: the brief says that there is no mission
        // Not ported: the rest of cBustedWastedCamera::Start (its scene at the hospital or the station)
        hudText.brief.clear();
        hudText.setPrimaryObjective(mainText(0x45), true);
        player.dead = false;
        player.health = 127;
        player.resetReaction();
        if (arrested_) playerWeapons.clearAll();
        const uint32_t fee = arrested_ ? 100 : 200, paid = std::min((uint32_t)money, fee);
        takeMoney(fee);
        if (arrested_) stats.addSpentOnBribingCops(paid);
        else stats.addSpentOnHealthCare(paid);
        // cPlayer::ReBirth's cWantedManager::SetLevel(0, false, true): a new life starts unwanted, under the same cap
        // and crime multiplier as the old one (the manager is only ever built with the player)
        wanted.setLevel(0, false, true);
        arrestingCop = 0;
        arrested_ = arrestGrabbed = arrestStopVehicle = false;
        camera.reset(player.pos, player.heading());
        world.loadAllNow(player.pos[0] / 4096.f, player.pos[1] / 4096.f);
        const uint32_t before = world.timeCycle().time();
        world.timeCycle().setTime(before + (6u << 12));
        if (world.timeCycle().time() < before) stats.incDaysPassedInGame();   // cTimeCycle::AdvanceTime past midnight
            next();
            break;
        }
        case 5:
            deathScreen.close();
            next();
            break;
        case 6:
            if (old + 2 >= 0x15) { screenFade.in(12); next(); }
            break;
        case 7:
            next();
            break;
        default:
            deathTimer_ = -1;
            break;
    }
}

void Game::processNavigationText() {
    const auto& zones = traffic.zones();
    if (zones.playerInNewNavigationZone(player.pos[0],player.pos[1],0) && !cutscene) {
        const auto text = mainText(zones.currentNavigationText(player.pos[0],player.pos[1],0));
        hudText.displayMisc(text,world.timeCycle().extraColours());
    }
    hudText.updateMisc(false,widescreen.amount,widescreen.dir);
}

// HUDText::UpdateText: g_DynamicHud's UpdateAndLayout, with this frame's press (cTouchScreen) for the boxes
void Game::updateHudText() {
    int touch[2], mx, my;
    const bool pressed = Plugins_HostApi().mouse_clicked(0) != 0;
    if (pressed) {
        Host_GetMouse(&mx, &my);
        HudText::ScreenToHud(mx, my, (int)OS_ScreenGetWidth(), (int)OS_ScreenGetHeight(), touch);
    }
    const int appBottom = dumpsterApp.active() ? dumpsterApp.hudBottom() : engineSabotage.active() ? 40 : sinkingCar.hudBottom();
    hudText.update(false, pressed ? touch : nullptr,
                   sinkingCar.active() || dumpsterApp.active() || engineSabotage.active() ? &appBottom : nullptr,
                   PadInput_TouchesHud(Host_Pad(), playerCar >= 0 ? cars[(size_t)playerCar].infoId : -1) || helpBoxKey_);
    helpBoxKey_ = false;
}

// UpdateTouch: each finger as a pointer of its own (2 to 6), or the left mouse button as pointer 1 (2 down this frame, or
// a click the host saw; 3 held; 0 up this frame; 1 up), at its place in the running app's space (TransformTouches); then
// cGame::Process's gFrontendFrameCounter and cTouchScreen::Update, and the PDA's touch step for the app on the window
// layer. (The hotwiring app reads the touch itself: the finger down the longest, or the mouse.)
// Not ported: the skip of the update while cGame +0x10 is 2 (a game state the port has not)
// Not ported: the time demo's touch screen (gTimeDemoTouch) and cGestureManager::Update (no gestures here)
// Not ported: UseKeyboard's skip of the pointers (the mouse is always the touch here)
void Game::updateTouch() {
    const int W = (int)OS_ScreenGetWidth(), H = (int)OS_ScreenGetHeight();
    MinigameInput& in = TheMinigameInput();
    in.sample(!pauseOpen && !devMenu.open(), gameKeyboard());
    in.step();
    const auto point = [&](int handle, int state, int x, int y) {
        if (TransformTouch(pdaOrtho(), W, H, x, y)) touchScreen.pointer((uintptr_t)handle, state, x, y);
    };
    int mx, my;
    Host_GetMouse(&mx, &my);
    const bool fingers = Host_ActiveDevice() == InputDevice::Touch;   // (a finger is a mouse to the host too)
    const bool down = (Host_MouseDown(0) || Plugins_HostApi().mouse_clicked(0) != 0) && !fingers;
    point(1, down ? (touchPointerDown ? 3 : 2) : (touchPointerDown ? 0 : 1), mx, my);
    touchPointerDown = down;
    for (const auto& p : in.pointers) point(2 + p.slot, p.state, p.x, p.y);
    const bool finger = !down && !in.pointers.empty() && in.pointers[0].state != 0;
    if (finger) { mx = in.pointers[0].x; my = in.pointers[0].y; }
    hotwiring.touch(down || finger, mx, my, W, H);
    touchScreen.gamepad = in.gamepad;
    ++touchScreen.frontendFrame;
    touchScreen.update();
    Gui::PdaProcessInput(touchScreen, pdaWindow());
}

void Game::tick() {
    stepBlips();
    snapshotPoses();
    multiplayerWorld.advanceVehicles(*this, OS_TimeAccurate());
    updateSequence();
    globalFader.tick();
    cutsceneBookend.tick();
    screenFade.tick();
    secondaryFade.tick();
    widescreen.update();   // cCamera::Update
    safehouses.tick(*this);
    scriptSwaps.tick(*this);
    updateHudText();
    controllerInstructions.process(OS_TimeAccurate());
    // RefreshSprite's typing: in a cutscene at cutSceneScale (2 on a screen 1501 or more wide), else 1.5
    HudText::UpdatePrinting(cutscene ? (OS_ScreenGetWidth() >= 0x5DD ? 2.f : 1.5f) : 1.5f);
    updateTouch();
    sinkingCar.process(frame);
    processDumpsterApp();
    processEngineSabotage();
    updateHotwire();
    hotwiring.process(frame, world.timeCycle().time() / 4096.f);
    if (safeCrackOn_) safeCrack.game().process();   // dev-menu visual minigames step their headless logic each frame
    if (drugVanSlash.active()) {
        drugVanSlash.process();
        if (drugVanSlash.game().isFinished()) { drugVanSlash.stop(); restoreCam(); }
    }
    emails.process(world.timeCycle().time());
    gameplayHud.process(*this);   // (this frame's HUD state, as the game left it last frame)
    gps.process(*this);           // cGame::Render: cGPS::Process
    for (auto& c : contrails) c->process(frame);
    // cGame::Process: the frame counter counts, then cEventManager::Process delivers what was queued (the lists of
    // the events raised since the last frame, then the waits that are due) before the mission's own process runs
    gEventManager().frameCounter++;
    gEventManager().process();
    missionGarages.update(*this);   // GarageManager::CheckGarages, on its Wait
    // CScriptMain::Run's cActStructure::Update. Where the main script runs among a frame's script processes is not
    // established from the listing; here it is before the mission's, so a mission that ends this frame has its
    // world defaults given back on the next.
    actStructure.update(*this);
    if (mission) {
        mission->tick(*this);
        if (mission && mission->finished()) {
            mission.reset();
            if (!sequence) unloadSequence();   // (its sequences go)
            actStructure.setOnMission(*this, false);   // (UnloadCurrentMission: the script released, +1 cleared)
        }
    }
    processNavigationText();
    radio.update(*this);
    ++frame;
    muzzleFlashes.beginTick();
    localArea.update(*this);   // cPlayer::Think
    player.speedScale = speedScale;
    Plugins_BeginFrameInput();
    if (arrestingCop && !arrested_) {
        bool valid = false;
        for (const auto& p : peds.peds) valid |= p.uid == arrestingCop && p.type == 10 && !p.body.dead;
        if (!valid || !wanted.level() || player.dead) {
            arrestingCop = 0;
            arrestGrabbed = arrestStopVehicle = false;
        }
    }
    // input -> the player's yoke (cPlayerOnFoot::HandleStrafe: wanted heading = camera yaw + stick angle)
    float mx = 0, my = 0;
    bool sprint = false, walk = false;
    int padWalkAngle = -1;   // the original's own angle, when its layout gave the direction
    if (gameKeyboard()) {
        const Uint8* ks = SDL_GetKeyboardState(nullptr);
        if (ks[SDL_SCANCODE_W] || ks[SDL_SCANCODE_UP]) my += 1;
        if (ks[SDL_SCANCODE_S] || ks[SDL_SCANCODE_DOWN]) my -= 1;
        if (ks[SDL_SCANCODE_D] || ks[SDL_SCANCODE_RIGHT]) mx += 1;
        if (ks[SDL_SCANCODE_A] || ks[SDL_SCANCODE_LEFT]) mx -= 1;
        sprint = ks[pcSettings.keySprint] || ks[SDL_SCANCODE_RSHIFT];
        walk = ks[SDL_SCANCODE_LCTRL] || ks[SDL_SCANCODE_RCTRL];
        PadInput_OnFoot(Host_Pad(), mx, my, walk, sprint, pcSettings.controllerLayout, &padWalkAngle);
    }
    const TouchPad::Output& touch = touchPad.process(*this, touchControlsLive(), (int)OS_ScreenGetWidth(), (int)OS_ScreenGetHeight());
    // cPlayerOnFoot::HandlePlayerEnterExitVehicle: its button shows while there is a vehicle to get in
    if (playerCar < 0) {
        int boat = -1;
        const bool inReach = vehicleToEnter(-1, &boat) >= 0 || boat >= 0;
        touchPad.enableButton(TouchPad::kEnterExit, playerBoat >= 0 || (!player.attached && inReach));   // (in a boat: out of it)
    }
    if (touch.direction >= 0 && playerCar < 0) {
        static const int8_t kX[8] = {0, 1, 1, 1, 0, -1, -1, -1}, kY[8] = {1, 1, 0, -1, -1, -1, 0, 1};
        mx = kX[touch.direction];
        my = kY[touch.direction];
        padWalkAngle = -1;
        sprint |= touch.run;
    }
    flyKickPressed |= touch.special;
    enterPressed |= touch.enterExit;
    touchActions();
    if (scriptedInput) {
        mx = scriptedMove[0]; my = scriptedMove[1];
        sprint = scriptedState == 3;
        walk = scriptedState == 1;
    }
    // (the dumpster's minigame task on thread 0 holds the player: its cIdle, not the pad, gives his orders)
    if (arrested_ || arrestGrabbed || cutscene || dumpsterApp.active()) { mx = my = 0; sprint = walk = false; }
    bool enter = enterPressed || std::find(scriptedEnterFrames.begin(), scriptedEnterFrames.end(), (int)frame) != scriptedEnterFrames.end();
    enterPressed = false;
    if (cutscene || dumpsterApp.active() || engineSabotage.active()) enter = false;   // ScriptPlayer::EnableControls(false)
    if (enter && !player.dead && !arrested_ && !arrestGrabbed && !arrestStopVehicle) {
        if (task.op == CarTask::GotoDoor) task.op = CarTask::None;   // pressing again while walking there cancels
        else enterOrExit();
    }
    const int16_t inputYaw = controlYaw.on ? controlYaw.yaw : (int16_t)camera.yaw;
    padPlay(inputYaw);
    if (padStops_ && padWalkAngle != -1) mx = my = 0;
    bool stickHeld = mx != 0 || my != 0;
    int16_t stickHeading = stickHeld ? (int16_t)(inputYaw + (padWalkAngle != -1 ? padWalkAngle : padAngle(mx, my))) : 0;
    if (scriptWalk.on && playerCar < 0) {   // a mission walks the player to a point (Ped::SetGoTo)
        const float dx = (float)(scriptWalk.target[0] - player.pos[0]), dy = (float)(scriptWalk.target[1] - player.pos[1]);
        if (dx * dx + dy * dy < 0x800 * 0x800) scriptWalk.on = false;
        else { stickHeld = true; stickHeading = padAngle(dx, dy); walk = scriptWalk.walking; sprint = false; }
    }
    if (playerCar >= 0 || playerBoat >= 0) {   // driving: cPlayer::FillInDrivingYoke (accelerate / brake-reverse / steer / handbrake)
        Vehicle::Controls dc;
        if (playerBoat >= 0) {
            if (task.op == CarTask::None) boats[playerBoat].yoke = boatControls();   // (cExitCar holds it while leaving)
        } else if (gameKeyboard() && !cutscene && !engineSabotage.active()) {   // (the minigame's task on thread 0 holds him)
            const Uint8* ks = SDL_GetKeyboardState(nullptr);
            bool gas = ks[SDL_SCANCODE_W] || ks[SDL_SCANCODE_UP];
            bool brake = ks[SDL_SCANCODE_S] || ks[SDL_SCANCODE_DOWN];
            if (gas != brake) dc.throttle = gas ? 0x1000 : -0x1000;
            const HostPad& pad = Host_Pad();
            if (pad.connected && pcSettings.controllerLayout != kPadOriginal &&
                ((pcSettings.controllerLayout == 1 && pad.a && pad.x) || (pad.rt > 0.5f && pad.lt > 0.5f)))
                gas = brake = true;
            // the burnout button (cIPhonePad: gBurnoutButton) is accelerate and brake held together: pressed below
            // 2 units a second, it stays down while both are held; the brake stays applied meanwhile
            const bool slow = cars[playerCar].speed() < 0x2000;
            dc.burnout = gas && brake && (burnoutHeld_ || slow);
            burnoutHeld_ = dc.burnout;
            if (dc.burnout) dc.throttle = -0x1000;
            bool l = ks[SDL_SCANCODE_A] || ks[SDL_SCANCODE_LEFT];
            bool r = ks[SDL_SCANCODE_D] || ks[SDL_SCANCODE_RIGHT];
            if (l != r) dc.steer = l ? -0x1000 : 0x1000;
            dc.handbrake = ks[SDL_SCANCODE_SPACE] != 0;
            TheSound().horn = ks[pcSettings.keyHorn] || ks[SDL_SCANCODE_LALT];
            PadInput_Driving(Host_Pad(), dc, TheSound().horn, pcSettings.controllerLayout);
            if (touch.accelerate != touch.brake) dc.throttle = touch.accelerate ? 0x1000 : -0x1000;
            if (touch.left != touch.right) dc.steer = touch.left ? -0x1000 : 0x1000;
            dc.handbrake |= touch.handbrake;
            dc.burnout |= touch.burnout;
            TheSound().horn |= touch.horn;
            // (the original's with a gamepad leaves the throttle at 0: cPlayer::FillInDrivingYoke with both held)
            if (dc.burnout && (burnoutHeld_ || touch.burnout || pcSettings.controllerLayout != kPadOriginal)) dc.throttle = -0x1000;
        }
        if (scriptedInput && playerCar >= 0) {
            dc.throttle = scriptedDrive * 0x1000; dc.steer = scriptedSteer * 0x1000;
            dc.handbrake = scriptedHandbrakeFrame >= 0 && (int)frame >= scriptedHandbrakeFrame;
            dc.burnout = scriptedBurnoutFrom >= 0 && (int)frame >= scriptedBurnoutFrom && (int)frame < scriptedBurnoutTo;
            if (dc.burnout) dc.throttle = -0x1000;
        }
        // a script's order on the car: the player's, ahead of cPlayerInVehicle (the controls), until it is done
        if (const auto order = playerCar < 0 ? directControls.end() : directControls.find(cars[playerCar].uid);
            order != directControls.end()) {
            dc = Vehicle::Controls{};
            if (order->second.process(cars[playerCar], frame, dc)) directControls.erase(order);
        } else if (const auto go = carGoTos.find(scriptDrive);
                   playerCar >= 0 && go != carGoTos.end() && scriptDrive == cars[playerCar].uid) {
            dc = Vehicle::Controls{};   // (Vehicle::SetGoTo on his own car: once there he has the controls again)
            if (go->second.process(*this, cars[playerCar], cars[playerCar].scriptSpeed, dc)) carGoTos.erase(go);
        }
        else if (playerCar >= 0 && playerSeat != 0 && carGoTos.count(cars[playerCar].uid)) dc = carControls(cars[playerCar]);   // a script's driver has the wheel
        if (task.op == CarTask::Braking && playerCar >= 0) {   // cExitCar OP 2: brake against the motion (handbrake when going forward)
            Vehicle& c = cars[playerCar];
            bool back = (int64_t)c.vel[0] * c.fwd[0] + (int64_t)c.vel[1] * c.fwd[1] + (int64_t)c.vel[2] * c.fwd[2] < 0;
            dc = Vehicle::Controls{};
            dc.throttle = back ? 0x1000 : -0x1000;
            dc.handbrake = !back;
        } else if (task.op == CarTask::ClimbOut) dc = Vehicle::Controls{};
        if (hotwiring.active()) {   // (the hotwire task holds the yoke)
            dc = Vehicle::Controls{};
            TheSound().horn = false;
        }
        if (arrestStopVehicle || arrestGrabbed) {
            dc = Vehicle::Controls{};
            dc.throttle = -4096;
            dc.handbrake = true;
        }
        tickTask(false, 0);
        Weapons_PlayerFrame(*this, false, 0);   // the weapon timers keep running in a vehicle
        weaponCycle = 0;
        if (playerCar < 0 && playerBoat < 0) { // camera updates once after the exit task, as cPlayer::UpdateCamera does
            camera.update(player.pos, player.heading(), player.vel, &collision, cutscene);
            finishShortFrame();
            return;
        }
        if (!multiplayerWorld.client()) traffic.update(*this);
        {   // cWheeledVehicle::Act's car on its side and cVehicle::OnEnteringWater can signal a takedown
            const TakeDownSignal takeDowns(&Game::signalTakeDownHook, this);
            for (int i = 0; i < (int)cars.size(); ++i) if (multiplayerWorld.simulatesVehicle(*this, i)) {
                cars[i].act(i == playerCar ? dc : carControls(cars[i]), i == playerCar && playerSeat == 0, &collision);
                if (cars[i].waterSplashed) {
                    cars[i].waterSplashed = false;
                    addWaterSplash(cars[i].pos, 8, cars[i].vel, cars[i].mass());
                }
                if (cars[i].waterKillPending) {
                    cars[i].waterKillPending = false;
                    if (!multiplayerWorld.client()) {
                        DamageTarget onCar;
                        onCar.car = &cars[i];
                        DamageInfo info = DamageInfo::from(DamageInfo::CarSource, cars[i].uid, 1000, 14);
                        info.weaponType = 0x1D;
                        Damage(*this, onCar, info);
                    }
                }
            }
        }
        peds.update(*this);
        {
            const TakeDownSignal takeDowns(&Game::signalTakeDownHook, this);
            Vehicle::collideCars(cars, playerCar, frame);
            multiplayerWorld.advanceVehicles(*this, OS_TimeAccurate());
            propDynamics.checkImpacts(*this);
        }
        {
            const TakeDownSignal takeDowns(&Game::signalTakeDownHook, this);
            for (int i = 0; i < (int)cars.size(); ++i) {
                Vehicle& c = cars[i];
                if (multiplayerWorld.simulatesVehicle(*this, i)) c.integrate(&collision);
                c.processAlways(frame, world.timeCycle().time(), !multiplayerWorld.simulatesVehicle(*this,i) && task.car != i);
                if (const int horn = c.updateAlarm()) TheSound().alarmHorn(*this, c, horn);
                Vehicles_AddSkidmarks(*this, c); c.processDebris(carModel(c.infoId));
                int32_t sparkPos[3]; int16_t sparkDir[3];
                if (c.processRoof(frame, &collision, !multiplayerWorld.client(), sparkPos, sparkDir)) {
                    addSpark(sparkPos, sparkDir, 0x10, false, 0, true, 0x11F, 0x2E0, 0x1000);
                    TheSound().roofSpark(c);
                }
                c.processDamage(frame, !multiplayerWorld.client());
                if (!multiplayerWorld.client()) c.checkForDriverFallingOut();
            }
            for (Boat& b : boats) stepBoat(b);
        }
        Vehicle::moveAttached(cars);
        if (!multiplayerWorld.client()) traffic.afterPhysics(*this);
        projectiles.process(*this);
        processKnockOffs();
        processVehicleReactions();
        processVehicleDeaths();
        if (!multiplayerWorld.client()) processPlayerInVehicle();
        if (playerCar < 0 && playerBoat < 0) {
            finishShortFrame();
            return;
        }
        if (playerCar >= 0 && playerSeat == 0 && cars[playerCar].infoId == 6) {
            bool fire = false, throwing = false;
            if (!cutscene && !scriptedInput) {
                const uint8_t* ks = SDL_GetKeyboardState(nullptr);
                const uint32_t mouse = SDL_GetMouseState(nullptr, nullptr);
                const bool finger = Host_ActiveDevice() == InputDevice::Touch;   // (which moves the mouse too)
                fire = ks[SDL_SCANCODE_SPACE] || touch.hose ||
                       ((mouse & SDL_BUTTON(SDL_BUTTON_LEFT)) && !finger && !Plugins_MouseOnUi(0));
                PadInput_Weapons(Host_Pad(), fire, throwing, pcSettings.controllerLayout, 6);
            } else if (scriptedInput) {
                fire = scriptedFire;
            }
            fireTruckCannon.fireTruckAct(*this, cars[playerCar], fire);
        }
        if (playerCar >= 0 && playerSeat == 0 && speedScale != 1.f && dc.throttle > 0) {   // mods: the speed changer nudges the driven vehicle's speed
            Vehicle& me = cars[playerCar];
            if (speedScale < 1.f || me.speed() < (int32_t)(30.f * 4096.f * speedScale)) {
                float k = 1.f + (speedScale - 1.f) * 0.04f;
                for (int i = 0; i < 3; ++i) me.vel[i] = (int32_t)(me.vel[i] * k);
            }
        }
        updateWorldObjects();
        TheParticles().update(frame,world.timeCycle().time(),playerCar >= 0 ? cars[playerCar].pos : player.pos);
        TheSkidmarks().process();
        if (playerCar >= 0 && cars[playerCar].isBike() && player.hidden) {   // cPed::AnimatePedInVehicle on a bike
            const Vehicle& c = cars[playerCar];
            bool backwards = (int64_t)c.vel[0] * c.fwd[0] + (int64_t)c.vel[1] * c.fwd[1] + (int64_t)c.vel[2] * c.fwd[2] <= 0;
            if (c.bikeLeaning()) player.ride(0xA6, 0xA7, &pedSprites);                        // stopped, a foot down
            else if (c.bikeReversing() && backwards) player.ride(0xA4, 0xA5, &pedSprites);   // pushing it backwards
            else player.ride(0x5C, 0x5D, &pedSprites);
        }
        Physical& me = playerBoat >= 0 ? static_cast<Physical&>(boats[playerBoat]) : cars[playerCar];
        if (player.hidden) { player.pos[0] = me.pos[0]; player.pos[1] = me.pos[1]; player.pos[2] = me.pos[2]; }
        if (minigameCam.active()) { int32_t at[3]; playerFollowPoint(at); minigameCam.update(at, &collision); }
        else if (playerBoat >= 0) boatCam.update(me, &collision);   // CreateNextCameraType: cFollowBoatCam
        else { carCam.setYokeBehind(padBehind_); carCam.update(cars[playerCar], &collision); }
        updateView();
        updateSectors();
        updatePopulation();
        peds.spriteFades(*this);
        sprintHeld_ = false;
        world.tick();
        Stats_PlayerProcess(*this);
        processTimeCycle();
        if (seqCamera.active) world.stream(seqCamera.eye[0] / 4096.f, seqCamera.eye[1] / 4096.f, 2);   // a cutscene
        else if (!freeCam.on || minigameCam.active()) world.stream(me.pos[0] / 4096.f, me.pos[1] / 4096.f, 2);
        if (!multiplayerWorld.client()) carGens.update(*this);
        removeFarCars();
        collectSectors();
        TheSound().update(*this);
        Plugins_Tick();
        return;
    }
    {   // cPlayerOnFoot::HandlePlayerSniper: the sniper rifle on foot puts the player in the scope
        const Weapon* current = playerWeapons.current();
        const bool sniping = !player.dead && !player.attached && current && current->type == 18;
        if (sniping && !scope.active) scope.enter(*this);
        else if (!sniping) scope.active = false;
        if (scope.active) {   // the stick moves the aim point, not the player
            const GamepadAxes axes(Host_Pad());   // (the original: his angle in eight directions, the stick's own length)
            const bool drag = touch.scope[0] != 0.f || touch.scope[1] != 0.f;
            scope.zoomPressed |= touch.zoom;
            if (drag) scope.update(*this, touch.scope[0], touch.scope[1], HUGE_VALF);
            else if (padWalkAngle != -1)
                scope.move(*this, padWalkAngle, padStops_ ? 0 : (int32_t)std::sqrt((double)((int64_t)axes.x * axes.x + (int64_t)axes.y * axes.y)));
            else scope.update(*this, mx, my);
            stickHeld = false;
        }
    }
    bool busy = player.dead || arrested_ || arrestGrabbed || player.reacting() || scriptAnim || tickTask(stickHeld, stickHeading);
    Player::Input in;
    in.moving = stickHeld;
    in.heading = stickHeading;
    if (task.op == CarTask::GotoDoor) {   // cGotoTargetOnFootStraightLine: head for the door (running at most)
        int32_t w[3];
        carDoorTarget(w);
        in.moving = true;
        in.heading = padAngle((float)(w[0] - player.pos[0]), (float)(w[1] - player.pos[1]));
        walk = false;
    }
    in.sprint = sprint;
    in.sprintReleased = sprintHeld_ && !sprint;
    in.maxLevel = walk ? 1 : 3;   // PC extra: hold Ctrl to walk (the phone game has no walk button)
    if (scope.active) {   // cPlayerAsSniper: face the aim point, do not walk (ConstrainWalkSpeed(0, 0))
        const int32_t dx = scope.pos[0] - player.pos[0], dy = scope.pos[1] - player.pos[1];
        in.moving = std::abs(dx) + std::abs(dy) > 0x19A;
        if (in.moving) in.heading = padAngle((float)dx, (float)dy);
        in.maxLevel = 0;
        in.sprint = false;
    }
    if (task.op == CarTask::GotoDoor) in.maxLevel = 2;   // sVirtYoke::ConstrainWalkSpeed
    sprintHeld_ = sprint;
    player.obstacles.clear();
    for (const Vehicle& c : cars) {   // cPed::ConstrainByCollision: still, upright cars are boxes for the player
        if (c.vel[0] || c.vel[1] || c.vel[2] || c.up[2] < 0xFD8) continue;
        Collision::Box b{};
        int32_t cz = c.pos[2] + c.hz;   // GetWorldCollisionPos: the box centre
        b.cx = c.pos[0]; b.cy = c.pos[1]; b.cz = cz;
        b.hx = c.hx; b.hy = c.hy; b.hz = c.hz;
        b.angle = (int16_t)-c.heading();
        player.obstacles.push_back(b);
    }
    updateCoreAim(inputYaw);
    {   // fire: Space (or rebound keyFire) or the left mouse button / touch;
        // throw: G (or rebound keyThrow) or the right mouse button (hold for more power)
        bool fire = touch.fire, throwing = false;
        if (gameKeyboard()) {
            const Uint8* ks = SDL_GetKeyboardState(nullptr);
            const Uint32 mouse = SDL_GetMouseState(nullptr, nullptr);
            const bool finger = Host_ActiveDevice() == InputDevice::Touch;   // (which moves the mouse too)
            const bool leftHeld = (mouse & SDL_BUTTON(SDL_BUTTON_LEFT)) && !finger && !Plugins_MouseOnUi(0);
            fire = fire || ks[pcSettings.keyFire] || leftHeld;
            throwing = ks[pcSettings.keyThrow] || ((mouse & SDL_BUTTON(SDL_BUTTON_RIGHT)) && !Plugins_MouseOnUi(2));
            PadInput_Weapons(Host_Pad(), fire, throwing, pcSettings.controllerLayout);
        }
        if (scriptedInput) { fire = scriptedFire; throwing = scriptedThrow; }
        if (cutscene || dumpsterApp.active() || engineSabotage.active()) fire = throwing = false;   // (the left button is the touch)
        if (player.inWater && playerCar < 0) fire = throwing = false;   // cPlayer::HandleAiming: not while swimming
        playerFiring = fire && !busy;
        if (touch.thrown && !busy) {   // Gui::cPda::TsCommand: from the screen's up to the camera's
            int32_t dir[2] = {touch.throwDir[0], touch.throwDir[1]};
            turnToCamera(dir);
            Weapons_ThrowSecondary(*this, dir, touch.throwPower);
        }
        Weapons_PlayerFrame(*this, fire && !busy, weaponCycle, throwing && !busy, flyKickPressed && !busy,
                             busy || player.inWater ? nullptr : &padThrow_, padThrowDir_);
        weaponCycle = 0;
        flyKickPressed = false;
    }
    // Prepare movement before dynamic contacts; the shared integration below advances it once.
    if (!busy) player.act(in, &pedSprites);
    else if (player.dead || arrested_ || scriptAnim) player.stepOneShot(&pedSprites);
    else if (player.reacting() && player.actReaction(&pedSprites,Pedestrians::vehicleAbove(*this,player)))
        TheSound().pedThrownBack(player.pos);   // cAnimation::HandleFrameResets
    if (!multiplayerWorld.client()) traffic.update(*this);
    {   // cWheeledVehicle::Act's car on its side and cVehicle::OnEnteringWater can signal a takedown
        const TakeDownSignal takeDowns(&Game::signalTakeDownHook, this);
        for (int i = 0; i < (int)cars.size(); ++i) if (multiplayerWorld.simulatesVehicle(*this, i)) {
            cars[i].act(carControls(cars[i]), false, &collision);
            if (cars[i].waterSplashed) {
                cars[i].waterSplashed = false;
                addWaterSplash(cars[i].pos, 8, cars[i].vel, cars[i].mass());
            }
            if (cars[i].waterKillPending) {
                cars[i].waterKillPending = false;
                if (!multiplayerWorld.client()) {
                    DamageTarget onCar;
                    onCar.car = &cars[i];
                    DamageInfo info = DamageInfo::from(DamageInfo::CarSource, cars[i].uid, 1000, 14);
                    info.weaponType = 0x1D;
                    Damage(*this, onCar, info);
                }
            }
        }
    }
    const bool wasDead = player.dead;
    peds.update(*this);
    if (!wasDead && player.dead) {
        leaveFootView(deathEye_, deathYaw_, deathPitch_);
        deathFrames_ = 0; deathCameraSettled_ = false;
    }
    if (!player.hidden && !player.attached && (!busy || player.reacting())) {
        player.advance(&collision, false);   // the player may swim
        if (player.splashed) addWaterSplash(player.pos, 9, player.vel, -1);   // cPed::Integrate: fell in
    }
    {
        const TakeDownSignal takeDowns(&Game::signalTakeDownHook, this);
        Vehicle::collideCars(cars, -1, frame);
        multiplayerWorld.advanceVehicles(*this, OS_TimeAccurate());
        propDynamics.checkImpacts(*this);
    }
    {
        const TakeDownSignal takeDowns(&Game::signalTakeDownHook, this);
        for (int i = 0; i < (int)cars.size(); ++i) {
            Vehicle& c = cars[i];
            if (multiplayerWorld.simulatesVehicle(*this, i)) c.integrate(&collision);
            c.processAlways(frame, world.timeCycle().time(), !multiplayerWorld.simulatesVehicle(*this,i) && task.car != i);
            if (const int horn = c.updateAlarm()) TheSound().alarmHorn(*this, c, horn);
            Vehicles_AddSkidmarks(*this, c); c.processDebris(carModel(c.infoId));
            int32_t sparkPos[3]; int16_t sparkDir[3];
            if (c.processRoof(frame, &collision, !multiplayerWorld.client(), sparkPos, sparkDir)) {
                addSpark(sparkPos, sparkDir, 0x10, false, 0, true, 0x11F, 0x2E0, 0x1000);
                TheSound().roofSpark(c);
            }
            c.processDamage(frame, !multiplayerWorld.client());
            if (!multiplayerWorld.client()) c.checkForDriverFallingOut();
        }
        for (Boat& b : boats) stepBoat(b);
    }
    Vehicle::moveAttached(cars);
    if (!multiplayerWorld.client()) traffic.afterPhysics(*this);
    projectiles.process(*this);
    processKnockOffs();
    processVehicleReactions();
    processVehicleDeaths();
    updateWorldObjects();
    TheParticles().update(frame,world.timeCycle().time(),playerCar >= 0 ? cars[playerCar].pos : player.pos);
    TheSkidmarks().process();
    if (player.dead || arrested_) updateDeath();   // (the death camera)
    processDeathWatcher();
    deathScreen.tick();
    if (player.dead || arrested_) {
        // the death camera above
    } else if (playerCar >= 0) {
        const Vehicle& c = cars[playerCar];
        std::copy(c.pos, c.pos + 3, player.pos);
        if (minigameCam.active()) { int32_t at[3]; playerFollowPoint(at); minigameCam.update(at, &collision); }
        else { carCam.setYokeBehind(padBehind_); carCam.update(c, &collision); } // entry switched the active camera during tickTask
    } else if (minigameCam.active()) {   // the minigame camera is the active one (cCamera::SwitchToCam)
        int32_t at[3]; playerFollowPoint(at); minigameCam.update(at, &collision);
    } else { camera.setYokeBehind(padBehind_); camera.update(player.pos, player.heading(), player.vel, &collision, cutscene); }
    updateView();
    updateSectors();
    updatePopulation();
    peds.spriteFades(*this);
    world.tick();
    Stats_PlayerProcess(*this);
    processTimeCycle();
    float p[3];
    player.posf(p);
    if (seqCamera.active) world.stream(seqCamera.eye[0] / 4096.f, seqCamera.eye[1] / 4096.f, 2);   // a cutscene
    else if (!freeCam.on || minigameCam.active()) world.stream(p[0], p[1], 2);   // (the free camera streams around itself in render)
    if (!multiplayerWorld.client()) carGens.update(*this);
    removeFarCars();
    collectSectors();
    TheSound().horn = false;
    TheSound().update(*this);
    Plugins_Tick();
}

void Game::renderModels(const WorldCamera& cam, int passes) {
    PropLibrary::passes = passes;
    renderProps(cam, true);
    pickups.renderModels(*this);
    for (const Vehicle& c : cars) c.render(carModel(c.infoId));   // (lit by the world renderer's lights)
    for (const Boat& b : boats) b.render(carModel(b.infoId));     // (boats share the vehicle model cache)
    renderScriptProps();
    projectiles.render(*this);
    PropLibrary::passes = PropLibrary::Opaque | PropLibrary::Translucent;
}

void Game::renderGroundMarks() {   // after the opaque models, before the water and the peds
    for (const RadarBlip& b : blips) {   // the area manager's markers (cAreaManager::Render: those the camera can see)
        const int32_t size = b.markerSize ? b.markerSize : b.marker == 1 ? 0x3000 : 0x2000;
        if (!b.inWorld || (b.marker != 1 && b.marker != 5) || !canSee(b.pos, size / 4096.f)) continue;
        if (b.marker == 1) markers.renderMarker3D(b.pos, b.markerColour, size, frame);
        else markers.renderChevrons(b.pos, b.markerColour, b.markerAngle, b.chevronType, size, frame);
    }
    TheSkidmarks().render();
    // the player's weapon, which the original draws with the peds' own Render, before the water
    if (playerCar < 0 && playerBoat < 0) FlameThrower_RenderJet(*playerWeapons.current());   // cFlameThrower::Render
    if (playerCar < 0 && playerBoat < 0) Tazer_RenderWire(*playerWeapons.current());          // cTazer::Render
}

void Game::renderCharacters() {
    PedLight light = PedLight::fromTimeCycle(world.timeCycle());
    const float characterAlpha = interpolate && interp_.valid ? renderAlpha : 1.f;
    peds.render(&pedSprites, &light, characterAlpha, &cars, view.pos);
    for (const Pedestrians::Ped& p : peds.peds) {   // mods' puppets riding bikes, drawn as the player is below
        if (!p.puppet.on || !p.vehicle) continue;
        for (const Vehicle& c : cars) {
            if (c.uid != p.vehicle || !c.isBike()) continue;
            int32_t up[3], legs[3];
            c.riderRenderPos(up, legs);
            p.body.renderRiding(&pedSprites, &light, up, legs, c.heading());
        }
    }
    if (!player.hidden) {
        auto pose=player.renderPose(&pedSprites,0,13,CTW_CHARACTER_PLAYER,characterAlpha);
        if (player.attached && !task.boat && task.car >= 0 && task.car < (int)cars.size()) {
            // The vehicle's own right, forward and up. The ped's turn towards the door while it opens (task.heading)
            // is in pose.heading: a replacement's door clips are made for a body lined up with the vehicle.
            const Vehicle& car = cars[task.car];
            for (int i=0;i<3;++i) {
                pose.attachment_basis[i]=car.right[i]/4096.f;
                pose.attachment_basis[3+i]=car.fwd[i]/4096.f;
                pose.attachment_basis[6+i]=car.up[i]/4096.f;
                pose.attachment_anchor[i]=pose.position[i];
            }
            if (!car.isBike()) {   // a car's door: where a body stands for the clip (getting out, where it ends up)
                int32_t stand[3], at[3];
                if (task.op == CarTask::ClimbOut) std::copy(task.end, task.end + 3, stand);
                else car.doorSpawnPoint(task.door, stand);
                car.localToWorld(stand, at);
                for (int i=0;i<3;++i) pose.attachment_anchor[i]=at[i]/4096.f;
            }
            pose.flags |= CTW_CHARACTER_ATTACHMENT_FRAME;
            pose.attachment_vehicle = car.uid;
        }
        if (!Plugins_RenderCharacter(pose)) player.render(&pedSprites, &light, view.pos);
    }
    if (playerCar >= 0 && cars[playerCar].isBike() && player.hidden) {   // riding: drawn where the bike says
        int32_t up[3], legs[3];
        cars[playerCar].riderRenderPos(up, legs);
        auto pose=player.renderPose(&pedSprites,0,13,CTW_CHARACTER_PLAYER|CTW_CHARACTER_RIDING,characterAlpha);
        for(int i=0;i<3;++i)pose.position[i]=legs[i]/4096.f;
        pose.heading=-cars[playerCar].heading()*360.f/65536.f;
        cars[playerCar].riderRenderBasis(pose.attachment_basis);
        for (int i=0;i<3;++i) pose.attachment_anchor[i]=up[i]/4096.f;
        pose.flags |= CTW_CHARACTER_ATTACHMENT_FRAME;
        pose.attachment_vehicle = cars[playerCar].uid;
        if (!Plugins_RenderCharacter(pose)) player.renderRiding(&pedSprites, &light, up, legs, cars[playerCar].heading());
    }
}

void Game::renderEffects(const WorldCamera& cam) {
    {   // the head lights as UpdateHeadLights and the alarm left them (Vehicle::headLights)
        for (const Vehicle& c : cars) c.renderLights(cam, frame, &collision);
        if (renderStyle.headlightPools > 0.f) {   // PC render style: the road lit ahead of a car with its lights on
            std::vector<WorldRenderer::GroundGlow> glows;
            const uint32_t alpha = (uint32_t)std::min(255.f, 75.f * renderStyle.headlightPools);
            for (const Vehicle& c : cars) {
                if (c.dead() || !c.headLights()) continue;
                const float f[2] = {c.fwd[0] / 4096.f, c.fwd[1] / 4096.f}, len = std::sqrt(f[0] * f[0] + f[1] * f[1]);
                if (len < 0.5f) continue;
                const float ax[2] = {f[0] / len, f[1] / len}, reach = c.hy / 4096.f + (c.isBike() ? 4.f : 6.5f);
                const float at[2] = {c.pos[0] / 4096.f + ax[0] * reach, c.pos[1] / 4096.f + ax[1] * reach};
                const float z = collision.ground(at[0], at[1], c.pos[2] / 4096.f + 1.5f).z;
                glows.push_back({{at[0], at[1], z + 0.06f}, {ax[0], ax[1]}, c.isBike() ? 5.f : 7.f, c.isBike() ? 2.2f : 3.4f,
                                 alpha << 24 | 0xFFF2DCu});
            }
            world.drawGlows(glows);
        }
    }
    {   // fountains, tinted by the time cycle's ambient colour (cTimeCycle::Colour(0xD))
        const uint32_t ambient = world.timeCycle().ok() ? world.timeCycle().colour(13) : 0x808080u;
        for (auto& kv : fountains)
            for (auto& f : kv.second) f->render(cam, ambient);
        propDynamics.renderFountains(*this);
        fireTruckCannon.render(cam, ambient);
        for (const auto& c : contrails) c->render(cam);
    }
    TheParticles().render(cam);
    traces.render();
    muzzleFlashes.render();
    fires.render(cam);
    pickups.render(*this, cam);
    peds.limbs.render();   // cSegregatedLimb::ManagedRender, in the alpha pass
    Weapons_RenderThrowArc(*this);
    targeting.render(*this);
    {   // cGame::Render's cGPS::Process, after the peds and the player: the GPS markers on the road, each its five
        // strips (cGlInterface::DrawTristrip) under its LoadModelMatrix, without culling (Cull(0)). (The GL state cGame::Render has
        // here is not read: the port blends by the vertices' alpha, the arrowhead's 0xD8 and the edges fading out.)
        const auto& shapes = Gps::WorldPolyVerts();
        glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT);
        glDisable(GL_TEXTURE_2D);
        glDisable(GL_LIGHTING);
        glDisable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glMatrixMode(GL_MODELVIEW);
        for (const GpsRoute::WorldMarker& m : gps.worldMarkers()) {
            glPushMatrix();
            glMultMatrixf(m.matrix);
            for (const auto& strip : shapes) {
                glBegin(GL_TRIANGLE_STRIP);
                for (const Gps::PolyVert& v : strip) {
                    glColor4ub(v.rgba[0], v.rgba[1], v.rgba[2], v.rgba[3]);
                    glVertex2s(v.x, v.y);
                }
                glEnd();
            }
            glPopMatrix();
        }
        glColor4f(1, 1, 1, 1);
        glPopAttrib();
    }
}

void Game::render(int W, int H) {
    {   // the debug overlay's frame rate, smoothed
        static double previous = 0;
        const double now = OS_TimeAccurate();
        if (previous > 0 && now > previous) fps += ((float)(1.0 / (now - previous)) - fps) * 0.05f;
        previous = now;
    }
    applyInterpolation();
    Plugins_BeginFrame(W, H);   // input, then mods that place their camera before the world is drawn
    WorldCamera cam;
    viewCamera(cam);
    if (freeCam.on && !gameCameraForced()) world.stream(cam.eye[0], cam.eye[1], 2);   // also while paused
    world.propLights.clear();
    world.lightPools = renderStyle.lightPools;
    world.freeView = freeCam.on && !gameCameraForced();   // (a mod's camera: lights sized for any distance)
    renderProps(cam, false);   // their lights, drawn by the world renderer with its own
    world.drawOpaque = [&] { renderModels(cam, PropLibrary::Opaque); renderGroundMarks(); };
    world.drawCharacters = [&] { renderCharacters(); };
    world.drawTranslucent = [&] { renderModels(cam, PropLibrary::Translucent); };
    world.drawEffects = [&] { renderEffects(cam); };
    world.render(cam, W, H);
    glEnable(GL_DEPTH_TEST);
    float p[3];
    player.posf(p);
    if (showCollision) { collision.debugDraw(p[0], p[1], 40.f); roads.debugDraw(p[0], p[1], 80.f); }
    if (scope.active && playerCar < 0) scope.renderScope(W, H);   // cSniperCam::Set's scope model
    glDisable(GL_DEPTH_TEST);
    applyGrade(W, H);
    deathScreen.render(W, H);   // the death app: the captured frame's shards over black
    renderCutscene(W, H);       // the comic overlay and its subtitles
    if (hotwiring.active()) hotwiring.render(W, H);   // the dashboard over the world
    if (sinkingCar.active()) sinkingCar.render(W, H);   // the minigame's panel over the world
    if (dumpsterApp.active()) dumpsterApp.render(W, H);   // the dumpster search over the world (cPda::Render)
    if (engineSabotage.active()) engineSabotage.render(W, H);
    if (safeCrackOn_) {   // dev-menu visual safe-cracking: the dial over the world, the mouse is the touch
        safeCrack.render(W, H);
        int mx, my;
        Host_GetMouse(&mx, &my);
        if (!pauseOpen) {
            const bool down = Host_MouseDown(0) != 0;
            if (down && !mgPrevDown_) safeCrack.onMouseDown(mx, my);
            else if (down) safeCrack.onMouseMove(mx, my);
            else if (mgPrevDown_) safeCrack.onMouseUp(mx, my);
            mgPrevDown_ = down;
        }
    }
    if (drugVanSlash.active()) {   // dev-menu visual drug-van-slash: swipe the mouse to cut
        drugVanSlash.render(W, H);
        int mx, my;
        Host_GetMouse(&mx, &my);
        if (!pauseOpen) {
            const bool down = Host_MouseDown(0) != 0;
            if (down && !mgPrevDown_) drugVanSlash.onMouseDown(mx, my, W, H);
            else if (down) drugVanSlash.onMouseMove(mx, my, W, H);
            else if (mgPrevDown_) drugVanSlash.onMouseUp(mx, my, W, H);
            mgPrevDown_ = down;
        }
    }
    renderMissionHud(W, H);     // the screen fade and the cutscene bars

    // cDeathArrestWatcher hides the mini HUD; so does a cutscene (eHudCutsceneDisplay)
    // (and cPdaApp::Init for the engine's app, over which no radar is drawn either: that is cHudApp's and cMapApp's)
    const bool hudShown = !pauseOpen && !deathScreen.active() && !cutscene && !engineSabotage.active();
    renderHudAndText(W, H, hudShown);
    if (showDebug) drawDebug(W, H);
    if (hudShown && !pdaOpen_ && !mapScreen.isOpen()) renderCoreAimAndTouch(W, H);
    if (hudShown) WeaponHud_Render(*this, W, H);   // the game's HUD, under the mods' windows
    Plugins_DrawHud(W, H);
    radio.renderApp(W, H, *this);
    renderPause(W, H);
    Hud_End();
    if (Host_ActiveDevice() == InputDevice::KeyboardMouse) {
        int mx, my;
        Host_GetMouse(&mx, &my);
        Menu_PointerUsed((float)mx, (float)my, Host_MouseDown(0) != 0);
    }
    if (mapScreen.isOpen()) mapScreen.render(*this, W, H);   // the full-screen cMapApp map, over the HUD
    if (pdaOpen_) {   // the PDA shell (Gui::cPda) hosting CTW apps in the PDA's 1024x768 space
        {
            int mx, my;
            Host_GetMouse(&mx, &my);
            const bool down = Host_MouseDown(0) || Plugins_HostApi().mouse_clicked(0) != 0;
            int px = mx, py = my;
            TransformTouch(4, W, H, px, py);   // mode 4: 1024x768 stretched
            pda::Touch t;
            t.down = down;
            t.pressed = down && !pdaTouchPrev_;
            t.x = (float)px;
            t.y = (float)py;
            pdaTouchPrev_ = down;
            if (menuPad.pointerShown(*this)) t = menuPad.pointerTouch();   // the stick's pointer is the finger
            pda.handleTouch(t);
            // leaving the trade app, by its exit button or the title bar's, goes back to the HUD
            auto* trader = dynamic_cast<TradePdaApp*>(pda.app());
            if (trade.isTrading() && (pda.homeOpen() || (trader && trader->leaving()))) closePda();
            if (safehouses.atStash() && (pda.homeOpen() || (trader && trader->leaving()))) closePda();
            if (Plugins_HostApi().mouse_clicked(2) != 0 && pda.targetApp() == pda::kAppMap) {
                if (auto* m = dynamic_cast<MapPdaApp*>(pda.app())) m->clearWaypoint();
            }
        }
    }
    if (pdaOpen_) {
        const float tod = Plugins_HostApi().get_time_of_day();
        const int hour = (int)tod, minute = (int)((tod - (float)hour) * 60.f);
        pda.process(minute, hour);
        const int pluginBtn = pda.takeActivatedPluginIndex();
        if (pluginBtn >= 0) {
            const auto& btns = Plugins_PauseButtons();
            closePda();
            if (pluginBtn < (int)btns.size() && btns[(size_t)pluginBtn].fn)
                btns[(size_t)pluginBtn].fn(btns[(size_t)pluginBtn].user);
        } else {
            int titleId = 0x8a;
            const int helpApp = pda.homeOpen() ? (int)pda::kAppNone : pda.targetApp();
            if (!pda.homeOpen()) {
                titleId = helpApp == (int)pda::kAppStats    ? 0x43
                        : helpApp == (int)pda::kAppMap      ? 0x49
                        : helpApp == (int)pda::kAppContacts ? 0x3e
                        : helpApp == (int)pda::kAppEmail    ? 0x47
                        : helpApp == (int)pda::kAppTrade    ? 0x44
                        : helpApp == (int)pda::kAppTradeStorage ? 0x44
                        : helpApp == (int)pda::kAppLoadSave ? 0x42
                        : helpApp == (int)pda::kAppSettings ? 0x4A
                        : helpApp == (int)pda::kAppBrief    ? 0x40
                        : helpApp == (int)pda::kAppRadio    ? 0x3F
                                                            : 0x8a;
            }
            std::u16string pdaTitle = (titleId == 0x8a) ? std::u16string(u"PDA HOME") : pdaGxt((uint16_t)titleId);
            bool blankTitle = pdaTitle.empty() || pdaTitle[0] == u'#';
            if (!blankTitle) {
                blankTitle = true;
                for (char16_t c : pdaTitle) {
                    if (c > u' ') { blankTitle = false; break; }
                }
            }
            if (blankTitle) {
                pdaTitle = (titleId == 0x8a) ? std::u16string(u"PDA HOME") : std::u16string(u"App");
            }
            pda.setTitle(pdaTitle);
            // cPdaHelpManager::AddHelpTip: when the hosted app changes, re-register its contextual-help tips
            if (helpApp != pdaHelpApp_) {
                pdaHelpApp_ = helpApp;
                pda.clearHelpTips();
                switch (helpApp) {
                case (int)pda::kAppNone:                                  // HOME (cDesktopEx, screen 1)
                    pda.addHelpTip(1, 216, 136, 0x618, 2); break;
                case (int)pda::kAppContacts:                              // cContactsApp (screen 3)
                    pda.addHelpTip(3, 216, 136, 0x61e, 2); break;
                case (int)pda::kAppStats:                                 // cPauseStatsApp (screen 8)
                    pda.addHelpTip(8, 216, 136, 0x630, 0); break;
                case (int)pda::kAppBrief:                                 // cPauseBriefApp (screen 7)
                    pda.addHelpTip(7, 0xD8, 0x88, 0x378, 2); break;
                case (int)pda::kAppMap:                                   // cMapApp (screen 5): 5 tips
                    pda.addHelpTip(5, 216, 136, 0x624, 0);
                    pda.addHelpTip(5, 132, 252, 0x627, 0);
                    pda.addHelpTip(5, 196, 252, 0x629, 0);
                    pda.addHelpTip(5, 260, 252, 0x62a, 0);
                    pda.addHelpTip(5, 320, 252, 0x62b, 0); break;
                case (int)pda::kAppEmail:                                 // cEmailApp (screen 2): 3 tips
                    pda.addHelpTip(2, 216, 136, 0x61a, 0);
                    pda.addHelpTip(2, 196, 252, 0x61b, 0);
                    pda.addHelpTip(2, 260, 252, 0x662, 0); break;
                default: break;
                }
            }
            Hud_BeginOrtho(1024, 768, W, H);
            Hud_Rect(0.f, 0.f, 1024.f, 768.f, 0x0A1420F0u);   // dark PDA backdrop over the frozen world
            pda.render(1024, 768);
            menuPad.render(*this);
            Hud_End();
        }
    }
    if (!pauseOpen) devMenu.render(*this, W, H);   // F3, over everything but the pause screen
    restoreInterpolation();
}

void Game::newGameOrLoad() {
    saveGame.tryAutoLoad(*this);
    // CScriptMain::Setup: SetupOverlay's InitaliseMissionStructure (the structure's Reset: the four-star cap) comes
    // after TryAutoLoad and before LoadSaveInfo
    actStructure.initialise(*this, true);
    if (saveGame.hasSaveGameLoaded()) actStructure.loadSaveInfo(*this);
    if (saveGame.hasSaveGameLoaded() && saveGame.isMissionPassed(SaveGame::kKenA01)) {
        saveGame.loadComplete();             // SaveGameImpl::LoadComplete
        safehouses.forcePlayerStart(*this);  // (cSafehouseManager::LoadSaveInfo: the current safehouse)
        return;
    }
    if (!saveGame.codeSection()[0xC3]) emails.newGame();   // cEmailManager::OnNewGame
    emails.setAlert(0);
    saveGame.loadComplete();
    startMission("kena01");   // WorldImpl::LaunchMission: the first mission and its intro
}

void Game::run() {
    const double step = 1.0 / 30.0;   // OS_ApplicationTick: the game logic runs at 30 fps
    double acc = 0, last = OS_TimeAccurate();
    bool running = true;
    while (running) {
        running = Host_PumpEvents();
        TheMinigameInput().sample(!uiPaused && !pauseOpen && !devMenu.open(), gameKeyboard());
        while (int k = Host_PopKey()) {
            if (menuPad.swallows(*this, k) || key(k)) continue;
            if (playKey(k) == pcSettings.keyEnterCar || k == SDL_SCANCODE_RETURN) enterPressed = true;
        }
        touchPad.gather(touchControlsLive(), (int)OS_ScreenGetWidth(), (int)OS_ScreenGetHeight());
        menuPad.wheel(*this);   // the map zooms and the PDA's lists scroll with the wheel
        if (quitRequested) running = false;
        double now = OS_TimeAccurate();
        menuPad.update(*this, now - last);
        acc += uiPaused ? 0.0 : (now - last) * std::max(0.f, std::min(gameSpeed, 20.f));
        last = now;
        acc = std::min(acc, 0.25 * std::max(1.f, gameSpeed));   // don't spiral after a stall
        while (acc >= step) { tick(); acc -= step; }
        renderAlpha = gameSpeed > 0.f ? (float)std::min(1.0, acc / step) : 1.f;
        render((int)OS_ScreenGetWidth(), (int)OS_ScreenGetHeight());
        OS_ScreenSwapBuffers();
    }
}

bool Game::touchControlsShown() const {
    return pcSettings.touchEnabled && (pcSettings.touchControlsOverlay || Host_ActiveDevice() == InputDevice::Touch);
}

bool Game::touchControlsLive() const {
    return touchControlsShown() && !cursorNeeded() && !cutscene && !player.dead && !arrested_ && !deathScreen.active() &&
           !radio.appOpen() && !safeCrackOn_ && !drugVanSlash.active() && !WeaponHud_WheelOpen() && gameKeyboard();
}

void Game::turnToCamera(int32_t dir[2]) const {
    auto fastsin = [](int a) { return (int)(sinf((float)a * 9.587378e-05f) * 4096.f); };
    const int angle = camera.yaw + (dir[0] || dir[1] ? padAngle(dir[0], dir[1]) : 0);
    dir[0] = fastsin(angle);
    dir[1] = fastsin(angle + 0x4000);
}

bool Game::touchThrow(int32_t dir[2], int32_t& power) const {
    int32_t d[2];
    if (!touchPad.arc(*this, d, power)) return false;
    turnToCamera(d);
    std::copy(d, d + 2, dir);
    return true;
}

void Game::touchActions() {
    const TouchPad::Output& touch = touchPad.output();
    const bool art = pda.iconsLoaded() || pda.themeLoaded() || pda.bodyLoaded();
    if (touch.home) {   // Gui::cTaskBar: the PDA's desktop
        TheSound().playHud(0x146, 0x7F);
        if (art) openPda();
        else setPause(true);
    } else if (touch.map) {
        TheSound().playHud(0x145, 0x7F);
        if (art) openPda(pda::kAppMap);
        else openMap();
    } else if (touch.pausePanel) {
        // cIPhonePad::CheckForToggleWeaponSelect opens the panel with the weapons, the radio and the siren
        // (Gui::cHudWeaponSelect): here the port's wheel on foot, the siren, or the radio's app
        if (playerCar < 0) WeaponHud_SetWheel(*this, true);
        else if (cars[playerCar].hasSiren()) {
            cars[playerCar].siren = !cars[playerCar].siren;
            TheSound().playHud(0x146, 0x7F);
        } else radio.openApp(true, *this);
    }
}

bool Game::cursorNeeded() const {
    return uiPaused || pauseOpen || devMenu.open() || hotwiring.active() || sinkingCar.active() || dumpsterApp.active()
           || engineSabotage.active() || pdaOpen_ || mapScreen.isOpen();   // the PDA shell + the full-screen map are mouse/touch driven
}

bool Game::gameKeyboard() const { return Plugins_GameInput() && !devMenu.open(); }

void Game::openMap() {
    if (!mapScreen.built()) {
        mapScreen.build(gameplayHud.radarMap());   // reuse the radar overview tiles (cMapApp's DS art is not ported)
        // Draw the mission/location blips on the map at their world positions (cMapApp overlays the radar blips).
        mapScreen.setBlipsHook([](const MapScreen& ms, const Game& g, int, int) {
            for (const RadarBlip& b : g.blips) {
                float sx, sy;
                if (!ms.worldToScreen(b.pos, sx, sy)) continue;
                if (b.sprite >= 0) {   // the real blip icon (safehouse house 0x74, ...), tinted by its PALETTE
                    const uint16_t c = g.markers.paletteColour(b.palette);   // RGB555: ownership/mission colour
                    const uint32_t tint = ((uint32_t)((c & 0x1F) << 3) << 24) | ((uint32_t)(((c >> 5) & 0x1F) << 3) << 16) |
                                          ((uint32_t)(((c >> 10) & 0x1F) << 3) << 8) | 0xF8u;
                    g.gameplayHud.drawBlipSprite(b.sprite, sx, sy, 1.5f, tint);
                } else
                    Hud_Rect(sx - 3.f, sy - 3.f, 6.f, 6.f, b.colour);
            }
        });
    }
    mapScreen.open(*this);
}

bool Game::mapKey(int k) {   // the full-screen map is open: pan/zoom, or close
    switch (k) {
    case SDL_SCANCODE_M: case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_BACKSPACE: mapScreen.close(); return true;
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: gps.setPlayerDestination(*this, mapScreen.centre()); return true;
    case SDL_SCANCODE_C: case SDL_SCANCODE_F: gps.clearPlayerDestination(); return true;
    case SDL_SCANCODE_W: case SDL_SCANCODE_UP:     mapScreen.pan(0.f,  60.f); return true;
    case SDL_SCANCODE_S: case SDL_SCANCODE_DOWN:   mapScreen.pan(0.f, -60.f); return true;
    case SDL_SCANCODE_A: case SDL_SCANCODE_LEFT:   mapScreen.pan( 60.f, 0.f); return true;
    case SDL_SCANCODE_D: case SDL_SCANCODE_RIGHT:  mapScreen.pan(-60.f, 0.f); return true;
    case SDL_SCANCODE_PAGEUP:   case SDL_SCANCODE_EQUALS: mapScreen.zoomBy(1.25f); return true;
    case SDL_SCANCODE_PAGEDOWN: case SDL_SCANCODE_MINUS:  mapScreen.zoomBy(0.8f);  return true;
    default: return true;   // swallow all other input while the map is open
    }
}

namespace {
constexpr int kAppStats = 0x30;      // a port id for the Stats app (distinct from the binary's HUD/map ids)
constexpr int kAppContacts = 0x4b;   // ePdaApp placeholder for Contacts (Lane 2)

// Hosts PdaStatsApp inside the Lane-1 PDA shell: forwards the shell's app lifecycle to the Stats component.
class StatsPdaApp : public pda::PdaApp {
public:
    StatsPdaApp(int id, Game& g) : pda::PdaApp(id), game_(g) {}
    void onProcess() override { game_.pdaStats.process(1.f / 30.f); }
    void onRender(int, int) const override {
        Hud_Rect(48.f, 70.f, 928.f, 600.f, 0x0A1018D8u);
        game_.pdaStats.render(ContentArea{68.f, 84.f, 888.f, 526.f});
        // the widget bar's four buttons (cPauseStatsApp), in words
        static const char* const kNames[4] = {"General", "Crime", "Money", "Scores"};
        for (int i = 0; i < 4; ++i) {
            const float x = kBarX + i * kBarW;
            const bool on = game_.pdaStats.category() == MenuPad::statsCategory(i);
            Hud_Rect(x, kBarY, kBarW - 8.f, 40.f, on ? 0xC01820E0u : 0x1A2028E0u);
            if (game_.menuPad.bar().open() && game_.menuPad.bar().index() == i) Hud_Rect(x, kBarY + 36.f, kBarW - 8.f, 4.f, 0xF2C230FFu);
            Hud_Text(x + (kBarW - 8.f - Hud_TextWidth(kNames[i], 1.f)) * 0.5f, kBarY + 9.f, 1.f, 0xDCE2E8FFu, kNames[i]);
        }
        Menu_TipBar(game_.menuPad.bar().open()
                        ? Menu_Tip("", "{LB}/{RB}: Choose  -  {A}: Open  -  {X}: Close the Bar", "")
                        : Menu_Tip("Left/Right: Category  -  Up/Down or Wheel: Scroll  -  Esc: Back",
                                   "Left/Right: Category  -  Up/Down: Scroll  -  {X}: Bar  -  {B}: Back",
                                   "Swipe: Scroll, Category  -  Tap: Open"));
    }
    void onInput(const pda::Touch& t) override {   // PC extra: a finger or the mouse
        int rows, across;
        const bool press = finger_.process(t, PdaStatsApp::kRowHeight, rows, &across);
        for (; rows > 0; --rows) game_.pdaStats.input(PdaStatsApp::Input::ScrollDown);
        for (; rows < 0; ++rows) game_.pdaStats.input(PdaStatsApp::Input::ScrollUp);
        if (across) game_.pdaStats.input(across > 0 ? PdaStatsApp::Input::NextCategory : PdaStatsApp::Input::PrevCategory);
        if (!press) return;
        if (finger_.y >= kBarY && finger_.y < kBarY + 40.f) {
            const int i = (int)((finger_.x - kBarX) / kBarW);
            if (finger_.x >= kBarX && i < 4) game_.pdaStats.setCategory(MenuPad::statsCategory(i));
        } else   // (the pages the bar does not name)
            game_.pdaStats.input(finger_.x < 512.f ? PdaStatsApp::Input::PrevCategory : PdaStatsApp::Input::NextCategory);
    }
private:
    static constexpr float kBarX = 60.f, kBarY = 624.f, kBarW = 228.f;
    pda::MenuFinger finger_;
    Game& game_;
};

class RadioLauncherPdaApp : public pda::PdaApp {
public:
    explicit RadioLauncherPdaApp(Game& g, int id) : pda::PdaApp(id), game_(g) {}
    bool onAppear() override {
        if (!game_.player.dead && game_.playerCar >= 0 && game_.playerCar < (int)game_.cars.size() &&
            !game_.cars[game_.playerCar].isBike() && !game_.cars[game_.playerCar].dead()) {
            game_.closePda();
            game_.radio.openApp(true, game_);
            return false;
        }
        return true;
    }
    void onRender(int, int) const override {
        Hud_Rect(64.f, 180.f, 896.f, 180.f, 0x101620E0u);
        Hud_Rect(64.f, 180.f, 896.f, 4.f, 0xC01820FFu);
        const char* msg = "Enter a car with a radio to use Music Player.";
        Hud_Text(512.f - Hud_TextWidth(msg, 1.25f) * 0.5f, 255.f, 1.25f, 0xDCE2E8FFu, msg);
    }
private:
    Game& game_;
};
}  // namespace

std::u16string Game::pdaGxt(uint16_t id) const {
    std::u16string s = mainText(id);   // e_main.gxt resolves GlobalText ids (< 0x52E)
    if (!s.empty()) return s;
    s = uiText_.statsText(id);          // e_stats.gxt resolves the PDA Stats labels (StatsText, id >= 0x52E)
    if (!s.empty()) return s;
    // ids still unmapped (e.g. contact-name callbacks): a neutral "#id" key, no baked text.
    char buf[8];
    const int n = std::snprintf(buf, sizeof buf, "%u", (unsigned)id);
    std::u16string key(1, u'#');
    for (int i = 0; i < n; ++i) key.push_back((char16_t)buf[i]);
    return key;
}

void Game::openPda(int initialApp) {
    static SaveProgress save;
    save = saveGame.progress();   // the live SaveProgress from the loaded save (medals, race times, cams, safehouses)
    pdaStats.init(&stats, &save, [this](uint16_t id) { return pdaGxt(id); });
    pdaStats.setCategory(StatsCategory::General);
    pdaStats.setMedalSheet(&gameplayHud.alwaysLoaded(), gameplayHud.alwaysLoadedTexture(),
                           gameplayHud.alwaysLoadedWidth(), gameplayHud.alwaysLoadedHeight());   // medal art (SS_AlwaysLoaded)
    static bool inited = false;
    if (!inited) { pda.init(); inited = true; }
    {
        std::vector<pda::Pda::PluginEntry> plugins;
        const auto& btns = Plugins_PauseButtons();
        for (int i = 0; i < (int)btns.size(); ++i) {
            if (!btns[(size_t)i].visible) continue;
            plugins.push_back({btns[(size_t)i].label, 15, i});
        }
        pda.setPluginEntries(std::move(plugins));
    }
    pda.setCloseCallback([this] { closePda(); });
    // the PDA frame graphic draws from the HUD's always-loaded sheet (SS_AlwaysLoaded id 0x79), by id at run time
    pda.setFrameSprites(&gameplayHud.alwaysLoaded(), gameplayHud.alwaysLoadedTexture(),
                        gameplayHud.alwaysLoadedWidth(), gameplayHud.alwaysLoadedHeight());
    pda.setScreenMetrics((int)OS_ScreenGetWidth(), (int)OS_ScreenGetHeight());   // cPda::RenderPhoneSurround bars
    pda.setHelpTextProvider([this](uint16_t g) { return DeviceText::Shown(g < 0x52f ? mainText(g) : pdaText(g)); });   // cPdaHelpManager tips: e_pda.gxt[g-0x52f]
    pdaHelpApp_ = -2;   // force the per-frame tip registration to re-run for whatever app opens first
    pda.appFactory = [this](int id, pda::ResetOption) -> std::unique_ptr<pda::PdaApp> {
        if (id == pda::kAppMap) {
            auto m = std::make_unique<MapPdaApp>(gameplayHud.radarMap(), *this, (int)pda::kAppMap);
            // The same blips as the full-screen map ("la map la meme partout"): the safehouse / mission / location
            // markers drawn over the tiles at their world positions, exactly as openMap()'s hook does.
            m->screen().setBlipsHook([](const MapScreen& ms, const Game& g, int, int) {
                for (const RadarBlip& b : g.blips) {
                    float sx, sy;
                    if (!ms.worldToScreen(b.pos, sx, sy)) continue;
                    if (b.sprite >= 0) {   // the real blip icon (safehouse house 0x74, ...), tinted by its PALETTE
                        const uint16_t c = g.markers.paletteColour(b.palette);   // RGB555: ownership/mission colour
                        const uint32_t tint = ((uint32_t)((c & 0x1F) << 3) << 24) | ((uint32_t)(((c >> 5) & 0x1F) << 3) << 16) |
                                              ((uint32_t)(((c >> 10) & 0x1F) << 3) << 8) | 0xF8u;
                        g.gameplayHud.drawBlipSprite(b.sprite, sx, sy, 1.5f, tint);
                    } else
                        Hud_Rect(sx - 3.f, sy - 3.f, 6.f, 6.f, b.colour);
                }
            });
            return m;
        }
        if (id == pda::kAppEmail) return std::make_unique<EmailPdaApp>(pda::kAppEmail, *this);
        if (id == pda::kAppTrade) return std::make_unique<TradePdaApp>(pda::kAppTrade, *this);
        if (id == pda::kAppTradeStorage) return std::make_unique<TradeStoragePdaApp>(pda::kAppTradeStorage, *this);
        if (id == pda::kAppSettings) return std::make_unique<SettingsPdaApp>(*this, pda::kAppSettings);
        if (id == pda::kAppLoadSave) return std::make_unique<LoadSavePdaApp>(*this, pda::kAppLoadSave);
        if (id == pda::kAppBrief)    return std::make_unique<BriefPdaApp>(*this, pda::kAppBrief);
        if (id == pda::kAppRadio)    return std::make_unique<RadioLauncherPdaApp>(*this, pda::kAppRadio);
        if (id == kAppContacts) {
            auto c = std::make_unique<pdacontacts::ContactsPdaApp>(kAppContacts);
            static const uint16_t kContactNameId[pdacontacts::kNumContacts] =
                {930, 931, 932, 933, 934, 935, 937, 939, 940, 1005};
            static const uint16_t kAddrKey[8] = {0x52f, 0x532, 0x534, 0x53a, 0x53f, 0x549, 0x546, 0x54d};
            c->init(saveGame.contactsEncountered(), [this](uint16_t t) { return pdaGxt(t); },
                    [](int cid) -> uint16_t {
                        return (cid >= 0 && cid < pdacontacts::kNumContacts) ? kContactNameId[cid] : 0;
                    },
                    [](int cid) -> uint16_t { return (cid >= 1 && cid <= 8) ? kAddrKey[cid - 1] : 0x55au; });
            c->setAddressProvider([this](uint16_t id) { return pdaCoText(id); });   // e_pda_co.gxt address strings
            c->loadSheet(dataDir);   // SS_Contacts: the contact avatar art (your own extracted sheet)
            return c;
        }
        return std::make_unique<StatsPdaApp>(id, *this);
    };
    pda.enable(true, true);
    pda.openHome();   // resets prior app/selection cleanly
    if (initialApp != pda::kAppNone) pda.loadApp(initialApp);
    pdaOpen_ = true;
    uiPaused = true;
    Plugins_RefreshMouseCapture();
    Audio_SetSfxPaused(true);
}

bool Game::openSafehouseApp() {
    if (!pda.iconsLoaded() && !pda.themeLoaded() && !pda.bodyLoaded()) return false;   // (no PDA art: no app)
    if (safehouses.atStash()) {
        // cSafehouseApp::Init: the tutorials 0 and 1 (what a script asks for before he comes in) go on in here
        const int tutorial = trade.activePdaTutorial();
        if (tutorial == 0) trade.setActivePdaTutorial(7);
        else if (tutorial == 1) trade.setActivePdaTutorial(8);
        openPda(pda::kAppTradeStorage);
        return true;
    }
    openPda(pda::kAppLoadSave);
    return true;
}

void Game::closePda() {
    if (!pdaOpen_) return;
    pdaOpen_ = false;
    uiPaused = false;
    Plugins_RefreshMouseCapture();
    Audio_SetSfxPaused(false);
    if (trade.isTrading()) trade.endTrading(*this);   // cHudApp::Init
    if (safehouses.atStash()) { trade.player().save(); trade.stash().save(); }   // cTradeManager::SaveInventory
}

void Game::cyclePdaApp() {   // Tab: Stats -> Map -> Contacts -> Settings -> Stats
    const int order[4] = {kAppStats, (int)pda::kAppMap, kAppContacts, (int)pda::kAppSettings};
    int idx = 0;
    for (int i = 0; i < 4; ++i) if (order[i] == pda.targetApp()) idx = i;
    pda.loadApp(order[(idx + 1) % 4]);
}

bool Game::pdaKey(int k) {   // the PDA is open: switch app, drive the current app, or close
    // PC extra: the help behind the title bar's "i", with F1 or the pad's right stick
    if (k == SDL_SCANCODE_F1 || (k == SDL_SCANCODE_Z && Host_ActiveDevice() == InputDevice::Gamepad)) {
        if (pda.helpArmed()) { pda.toggleHelp(); return true; }
    }
    if (pda.helpShown()) {
        const int by = k == SDL_SCANCODE_LEFT || k == SDL_SCANCODE_A ? -1 : k == SDL_SCANCODE_RIGHT || k == SDL_SCANCODE_D ? 1 : 0;
        if (by) pda.selectHelpTip(pda.helpCurrentTip() + by);
        else if (k == SDL_SCANCODE_ESCAPE || k == SDL_SCANCODE_BACKSPACE || k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_KP_ENTER ||
                 k == SDL_SCANCODE_SPACE) pda.toggleHelp();
        return true;
    }
    if (safehouses.atStash()) {
        auto* stash = dynamic_cast<TradePdaApp*>(pda.app());
        if (stash) stash->key(k);
        if (stash && stash->leaving()) closePda();
        return true;
    }
    if (safehouses.saving() && (k == SDL_SCANCODE_ESCAPE || k == SDL_SCANCODE_BACKSPACE)) { closePda(); return true; }
    if (trade.isTrading()) {   // the trade app has the keyboard, and no other app comes after it
        auto* trader = dynamic_cast<TradePdaApp*>(pda.app());
        if (trader) trader->key(k);
        if (trader ? trader->leaving() : k == SDL_SCANCODE_ESCAPE || k == SDL_SCANCODE_BACKSPACE) closePda();
        return true;
    }
    if (pda.targetApp() == pda::kAppSettings) {
        if (auto* s = dynamic_cast<SettingsPdaApp*>(pda.app())) {
            if (s->capturingKey()) return s->key(k);
            if (k == SDL_SCANCODE_TAB || k == SDL_SCANCODE_E) { s->setTab((s->tab() + 1) % 4); return true; }
            if (k == SDL_SCANCODE_Q) { s->setTab((s->tab() + 3) % 4); return true; }
            if (k == SDL_SCANCODE_ESCAPE || k == SDL_SCANCODE_BACKSPACE) { pda.returnToHome(); return true; }
            if (k == pcSettings.keyPda) { closePda(); return true; }
            if (s->key(k)) return true;
        }
    }
    if (pda.homeOpen()) {   // the app gallery (home) has the keyboard
        if (k == pcSettings.keyPda || k == SDL_SCANCODE_ESCAPE || k == SDL_SCANCODE_BACKSPACE) { closePda(); return true; }
        pda.galleryInput(k);
        const int pluginBtn = pda.takeActivatedPluginIndex();
        if (pluginBtn >= 0) {
            const auto& btns = Plugins_PauseButtons();
            closePda();
            if (pluginBtn < (int)btns.size() && btns[(size_t)pluginBtn].fn)
                btns[(size_t)pluginBtn].fn(btns[(size_t)pluginBtn].user);
        }
        return true;
    }
    if (k == pcSettings.keyPda) { closePda(); return true; }
    if (auto* mail = dynamic_cast<EmailPdaApp*>(pda.app()); mail && mail->key(k)) return true;
    if (auto* people = dynamic_cast<pdacontacts::ContactsPdaApp*>(pda.app()); people && people->key(k)) return true;
    if (k == SDL_SCANCODE_ESCAPE || k == SDL_SCANCODE_BACKSPACE) { pda.returnToHome(); return true; }
    if (k == SDL_SCANCODE_TAB) { cyclePdaApp(); return true; }
    if (pda.targetApp() == pda::kAppLoadSave) {
        if (auto* ls = dynamic_cast<LoadSavePdaApp*>(pda.app())) ls->key(k);
        return true;
    }
    if (pda.targetApp() == pda::kAppBrief) {
        if (auto* br = dynamic_cast<BriefPdaApp*>(pda.app())) br->key(k);
        return true;
    }
    if (pda.targetApp() == kAppStats) {
        switch (k) {
        case SDL_SCANCODE_LEFT:  case SDL_SCANCODE_A: pdaStats.input(PdaStatsApp::Input::PrevCategory); break;
        case SDL_SCANCODE_RIGHT: case SDL_SCANCODE_D: pdaStats.input(PdaStatsApp::Input::NextCategory); break;
        case SDL_SCANCODE_UP:    case SDL_SCANCODE_W: pdaStats.input(PdaStatsApp::Input::ScrollUp);   break;
        case SDL_SCANCODE_DOWN:  case SDL_SCANCODE_S: pdaStats.input(PdaStatsApp::Input::ScrollDown); break;
        default: break;
        }
        return true;
    }
    if (pda.targetApp() == (int)pda::kAppMap) {
        if (auto* m = dynamic_cast<MapPdaApp*>(pda.app())) {
            switch (k) {
            case SDL_SCANCODE_W: case SDL_SCANCODE_UP:    m->screen().pan(0.f,  60.f); break;
            case SDL_SCANCODE_S: case SDL_SCANCODE_DOWN:  m->screen().pan(0.f, -60.f); break;
            case SDL_SCANCODE_A: case SDL_SCANCODE_LEFT:  m->screen().pan( 60.f, 0.f); break;
            case SDL_SCANCODE_D: case SDL_SCANCODE_RIGHT: m->screen().pan(-60.f, 0.f); break;
            case SDL_SCANCODE_PAGEUP:   case SDL_SCANCODE_EQUALS: m->screen().zoomBy(1.25f); break;
            case SDL_SCANCODE_PAGEDOWN: case SDL_SCANCODE_MINUS:  m->screen().zoomBy(0.8f);  break;
            case SDL_SCANCODE_C: case SDL_SCANCODE_DELETE: case SDL_SCANCODE_F: m->clearWaypoint(); break;   // (F: the pad's Y)
            case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE: m->setWaypoint(); break;
            case SDL_SCANCODE_X: m->toggleCentre(); break;
            default: break;
            }
            if (k == pcSettings.keyMap) closePda();
        }
        return true;
    }
    return true;
}

// PC extra: a minigame has the keyboard. Escape or Backspace (a controller's right button comes as that) leaves where the
// original has an exit button, which its own key 0 clicks (cPdaApp::Process); a controller's Start still pauses, as
// Escape does where there is no leaving. The rest is the minigame's (minigameinput.h).
bool Game::minigameKey(int k) {
    if (!hotwiring.active() && !sinkingCar.active() && !dumpsterApp.active() && !engineSabotage.active()) return false;
    const bool escape = k == SDL_SCANCODE_ESCAPE && Host_ActiveDevice() != InputDevice::Gamepad;
    if (escape || k == SDL_SCANCODE_BACKSPACE || (hotwiring.active() && k == pcSettings.keyEnterCar)) {
        if (hotwiring.active()) { hotwiring.quit(); return true; }
        if (dumpsterApp.active()) { dumpsterApp.leave(); return true; }
    }
    if (k == SDL_SCANCODE_ESCAPE) return false;
    TheMinigameInput().key(k);
    return true;
}

bool Game::key(int k) {
    if (Host_ActiveDevice() == InputDevice::KeyboardMouse) Menu_KeyUsed();
    if (pauseOpen) return pauseKey(k);
    if (k == SDL_SCANCODE_F3 && !devMenu.open() && Plugins_GameInput()) { devMenu.toggle(); return true; }
    if (devMenu.open()) return devMenu.key(*this, k);   // the menu has the keyboard
    if (mapScreen.isOpen()) return mapKey(k);           // the full-screen map has the keyboard while open
    if (pdaOpen_) return pdaKey(k);                     // the PDA has the keyboard while open
    if (WeaponHud_WheelOpen() && (padOwnsKey(k) || WeaponHud_Key(*this, playKey(k)))) return true;   // (an open wheel closes on Escape)
    // the mods first: a focused text field (chat, a search box) takes the key, and while a mod has the keyboard
    // nothing reaches the game (no cutscene skip, no weapon wheel, no Enter getting into a car)
    if (Plugins_Key(k)) return true;   // (an open mod menu closes on Esc here)
    // (a camera or tool that has only the player's controls leaves Escape to the pause screen)
    if (!Plugins_GameInput() && (Plugins_KeyboardTaken() || k != SDL_SCANCODE_ESCAPE)) return true;
    if (!cutscene && !sequence && minigameKey(k)) return true;
    const bool havePdaArt = pda.iconsLoaded() || pda.themeLoaded() || pda.bodyLoaded();
    k = playKey(k);
    if (k == pcSettings.keyMap) {
        if (havePdaArt) openPda(pda::kAppMap);
        else openMap();
        return true;
    }
    if (k == pcSettings.keyPda && !radio.appOpen()) {
        if (havePdaArt) openPda();
        else setPause(true);
        return true;
    }
    if (cutsceneKey(k)) return true;
    if (k == SDL_SCANCODE_T && hudText.boxTakesTouch()) return helpBoxKey_ = true;   // PC extra: a touch of the help box
    if (sinkingCar.active() && k != SDL_SCANCODE_ESCAPE) return true;
    if (safeCrackOn_) { if (k == SDL_SCANCODE_ESCAPE) { safeCrackOn_ = false; restoreCam(); } return true; }
    if (drugVanSlash.active()) { if (k == SDL_SCANCODE_ESCAPE) { drugVanSlash.stop(); restoreCam(); } return true; }
    if (k == SDL_SCANCODE_ESCAPE && !radio.appOpen()) {
        if (havePdaArt) openPda();
        else setPause(true);
        return true;
    }
    if (!radio.appOpen() && padOwnsKey(k)) return true;
    if (radio.key(k, *this)) return true;
    if (WeaponHud_Key(*this, k)) return true;
    // PC: the phone game cycles weapons by tapping the HUD weapon icon (sVirtYoke +0x67 / +0x68)
    if (scope.active && k == SDL_SCANCODE_Z) { scope.zoomPressed = true; return true; }   // the scope's zoom button
    if (playerCar < 0 && (k == SDL_SCANCODE_Q || k == SDL_SCANCODE_E)) { weaponCycle = k == SDL_SCANCODE_E ? 1 : -1; return true; }
    if (playerCar < 0 && k == SDL_SCANCODE_C) { flyKickPressed = true; return true; }   // special melee: fly-kick (needs a sensor-cone target in range)
    // in a siren vehicle the HUD's weapon icon is the siren button (cHudWeaponSelect::ToggleWeaponSelect: +0x98A and
    // PlayHudSfx(0x146, 0x7F))
    if (playerCar >= 0 && (k == SDL_SCANCODE_Q || k == SDL_SCANCODE_E) && cars[playerCar].hasSiren()) {
        cars[playerCar].siren = !cars[playerCar].siren;
        TheSound().playHud(0x146, 0x7F);
        return true;
    }
    return false;
}

// cPlayer::ApplyDefaultOrders: in the driver's seat of a car that needs hotwiring, the cPlayerInVehicleHotwire task
// runs the app; cPlayerInVehicleHotwire::OnFinished: hotwired, cHotWire::OnHotwired (the type learnt, a success for
// the class), ClearIsGeneratedCar and the engine on; given up, the immobiliser fires and the player gets out.
// (The task's further conditions, vehicle +0x948 bit 5 and player +0x1184 bit 7, are not ported.)
void Game::updateHotwire() {
    if (hotwiring.active() || playerCar < 0 || playerSeat != 0 || task.op != CarTask::None || player.dead) return;
    Vehicle& c = cars[playerCar];
    if (!c.needsHotwiring()) return;
    const int cls = c.hotwireClass;
    const uint32_t uid = c.uid;
    hotwiring.playSfx = [](int sample, int volume) { TheSound().playHud(sample, volume); };
    hotwiring.timedOut = [this, uid] {   // the hotwiring app's Process: TryToTriggerAlarm(true), then vtable +0x428(false): the engine off
        for (Vehicle& v : cars) if (v.uid == uid) { v.tryToTriggerAlarm(true); v.engineOn = false; }
    };
    hotwiring.engineStarted = [this, uid] {   // Process_MediumMode, the wires in place: vtable +0x428(true), the engine on
        for (Vehicle& v : cars) if (v.uid == uid) v.engineOn = true;
    };
    const bool showTimer = !suppressHotwireTimer && hotwireAttempts[cls] != 0;
    hotwiring.hud = &hudText;   // the help text (HUDImpl::DisplayHelp: g_HelpText in g_DynamicHud)
    const bool started = hotwiring.start(dataDir, cls, showTimer, [this, uid, cls](bool success, bool quit) { hotwireOver(uid, cls, success, quit); });
    if (!started) { c.carGenerated = false; c.engineOn = true; return; }   // (a class not ported yet)
    startMinigameCam(cls == 2 ? -0xA000 : 0xA000);   // Init_MediumMode -10 (qword_47F010), Easy and Hard +10
}

void Game::hotwireOver(uint32_t uid, int cls, bool success, bool quit) {
    Vehicle* car = nullptr;
    for (Vehicle& v : cars) if (v.uid == uid) car = &v;
    if (quit && car) car->tryToTriggerAlarm(true);   // the hotwire task's Process: EventuallyStartCarAlarm, then he gets out
    if (success && car) {
        hotwireLearnt[car->infoId >> 5 & 3] |= 1u << (car->infoId & 31);
        if (hotwireAttempts[cls] <= 0xE) ++hotwireAttempts[cls];
        car->carGenerated = false;
        car->engineOn = true;
    } else if (car) car->immobiliserFired = true;
    // cHotWiringApp::Shutdown: hotwired (FinishCode +0x751), a new cFollowCarCam2 tweened from the minigame
    // camera (SwitchToCam, one frame); otherwise the minigame camera stays until the player is out
    if (success) restoreCam();
    if (!success && playerCar >= 0 && cars[playerCar].uid == uid && !exitCarDisabled) startExit();   // cExitCarPlayer
    if (onHotwire) {
        auto callback = onHotwire;
        callback(success);
    }
}

// ---- the dumpster search (dumpsterapp.h) on the PDA ----

void Game::initDumpsters() {
    dumpsters.setDumpsterStart = [this](bool randomStuff, int16_t heading) { startDumpster(randomStuff, heading); };
    Gui::PlayHudSfx = [](int sample, int volume) { TheSound().playHud(sample, volume); };   // cAudioManager::PlayHudSfx
    Gui::PlaySfx = [](int sample, int volume) { TheSound().playResident(sample, volume); };   // cAudioManager::PlaySfx
}

// ScriptPlayer's SetDumpsterStart: cGenericPlayerMiniGameTask(app 0x41, status 1, the manager's callback, randomStuff, 1,
// 0, 0, 0, 0) with its +0x56 set and the heading at +0x58, the player's order on thread 0. The task's iAppTask::Process
// loads its app (cPda::LoadApp(0x41)): the app's constructor and Init with SS_Dumpster.bin and dumpster_tables.bin. The
// app starts here, the frame the help box is touched; the original's starts at the task's first Process.
// Not ported: cPda::Enable(false) (the port's PDA has no switch). The task's callback (+0x30, the manager's +8) is no
// script's here: CallTaskCompleteCallback calls nothing.
// Not ported: the task's cIdle(heading) subtask (cIdle::Process, which keeps the player standing to that heading; the
//   launch has already turned him to the dumpster's) and the taser's cAnimation (+0x54, clear here): the player's
//   controls are held instead while the app runs (tick).
void Game::startDumpster(bool randomStuff, int16_t /*heading: the cIdle's*/) {
    if (dumpsterSprites.empty()) {   // (Init's cSpriteDataSet; read once, the file does not change)
        GameFs fs;
        std::vector<uint8_t> bin;
        SpriteSet set;
        if (fs.open(dataDir) && fs.read("SS_Dumpster.bin", bin) && set.parse(bin)) dumpsterSprites = set.sprites();
        else fprintf(stderr, "SS_Dumpster.bin missing or invalid: the dumpster's bags and pickup have no size\n");
    }
    dumpsterApp.hasTask = true;
    dumpsterApp.unload = false;
    dumpsterApp.taskComplete = nullptr;
    dumpsterApp.start(*this, dumpsterSprites, TheDumpsterTables(), randomStuff);
}

// cPda's running app: ProcessIntro / Process. The task's Process (iAppTask's, state 2) sees the app finished: its
// OnFinished and OnEndApp (cPda::LoadApp(0x10), the app ours) end it; with no minigame task the app goes too (its
// Process's LoadApp(0x10)), and cPda::LoadApp unloads it: DeInit, Shutdown.
void Game::processDumpsterApp() {
    if (!dumpsterApp.active()) return;
    dumpsterApp.process(*this);
    if (dumpsterApp.isFinished()) dumpsterApp.hasTask = false;
    if (!dumpsterApp.hasTask || dumpsterApp.unload) dumpsterApp.stop(*this);
}

// ---- sabotaging an engine (enginesabotage.h) on the PDA ----

// ScriptPlayer::SetEngineSabotageStart: cGenericPlayerMiniGameTask(app 0x56, status 2, the callback, once, 0, 0, 0, 0), his
// order on thread 0. The task is for a player in a vehicle; for one on foot it goes at once, its callback called as it
// does (cGenericPlayerMiniGameTask::OnDelete). The app starts here, a frame before the task's first Process would.
void Game::startEngineSabotage(const CallBack& complete) {
    if (playerCar < 0) { if (complete.valid()) CallBack(complete).fn(); return; }
    static const char* const kSet[EngineSabotageApp::kSets] = {
        "SS_EngineSabotage.bin", "SS_EngineSabotageOutlines.bin", "SS_EngineSabotageTools.bin"};
    std::vector<SpriteDef> sets[EngineSabotageApp::kSets];
    GameFs fs;
    const bool open = fs.open(dataDir);
    for (int i = 0; i < EngineSabotageApp::kSets; ++i) {
        std::vector<uint8_t> bin;
        SpriteSet set;
        if (open && fs.read(kSet[i], bin) && set.parse(bin)) sets[i] = set.sprites();
        else fprintf(stderr, "%s missing or invalid: that part of the engine is not drawn\n", kSet[i]);
    }
    engineSabotage.start(*this, sets, complete);
}

// The task no longer valid (he is in no vehicle) calls its callback as it goes; the app goes with it here.
void Game::processEngineSabotage() {
    if (!engineSabotage.active()) return;
    HostPad pad = Host_Pad();
    if (Host_ActiveDevice() == InputDevice::KeyboardMouse && gameKeyboard()) {
        // PC extra: Space or Enter is the controller's A, and WASD or the arrows its left stick
        const Uint8* ks = SDL_GetKeyboardState(nullptr);
        const auto held = [ks](int a, int b) { return ks[a] || ks[b] ? 1.f : 0.f; };
        pad = HostPad{};
        pad.connected = true;
        pad.a = (TheMinigameInput().held & MinigameInput::kAct) != 0;
        pad.lx = held(SDL_SCANCODE_D, SDL_SCANCODE_RIGHT) - held(SDL_SCANCODE_A, SDL_SCANCODE_LEFT);
        pad.ly = held(SDL_SCANCODE_W, SDL_SCANCODE_UP) - held(SDL_SCANCODE_S, SDL_SCANCODE_DOWN);
    }
    engineSabotage.process(*this, pad);
    if (playerCar < 0) {
        engineSabotage.callTaskComplete();
        engineSabotage.unload = true;
    }
    if (engineSabotage.unload) closeMiniGamesAndLoadHud();
}

// From PDAImpl::CloseMiniGamesAndLoadHud, for this app: the task is aborted, which loads the HUD's in its place, and calls
// its callback if that is still to come. Called from the app's own step it takes effect at the end of that.
// Not ported: PDAImpl::CloseMiniGamesAndLoadHud for the other apps (the scripts of the port start none of them)
void Game::closeMiniGamesAndLoadHud() {
    if (!engineSabotage.active()) return;
    if (engineSabotage.processing()) { engineSabotage.unload = true; return; }
    engineSabotage.stop(*this);
    engineSabotage.callTaskComplete();
}

Gui::ContainerWnd* Game::pdaWindow() {
    if (Gui::ContainerWnd* app = sinkingCar.window()) return app;
    if (Gui::ContainerWnd* app = dumpsterApp.window()) return app;
    if (Gui::ContainerWnd* app = engineSabotage.window()) return app;
    return hotwiring.window();
}

int Game::pdaOrtho() const {
    if (engineSabotage.active()) return 0x20;
    return sinkingCar.active() || dumpsterApp.active() ? 4 : hotwiring.active() ? hotwiring.orthoMode() : -1;
}

void Game::playerFollowPoint(int32_t out[3]) const {   // cPed::ActThroughVehicle: a ped sits at its seat
    if (playerCar >= 0 && player.hidden) {
        int32_t seat[3]; cars[playerCar].seatOffset(playerSeat, seat); cars[playerCar].localToWorld(seat, out);
    } else std::copy(player.pos, player.pos + 3, out);
}

// cMinigameCam(gPlayers[0], the active camera's +0xB8 position, its +0x94 row (the right vector), scale, false),
// then cCamera::SwitchToCam(.., 1, true, false): TweenFrom keeps the outgoing camera's angles and blocked count
void Game::startSafeCrack() {   // dev-menu Minigames+: start the visual safe-cracking over the world
    if (!safeCrack.loaded()) safeCrack.load(dataDir);
    safeCrack.game().playSfx = [](int sample, int volume) { TheSound().playHud(sample, volume); };
    safeCrack.game().onFinished = [this] { safeCrackOn_ = false; restoreCam(); };
    safeCrack.game().start(3, 6, 1);   // a fixed combination for testing
    safeCrackOn_ = true;
    mgPrevDown_ = false;
    startMinigameCam(0xA000);
}

void Game::startDrugVanSlash() {   // dev-menu Minigames+: start the visual drug-van-slash over the world
    if (!drugVanSlash.backgroundsLoaded()) drugVanSlash.load(dataDir);
    drugVanSlash.playSfx = [](int sample, int volume) { TheSound().playHud(sample, volume); };
    drugVanSlash.start(drugvanslash::VanKind::Drugs, 0, 1);
    mgPrevDown_ = false;
    startMinigameCam(0xA000);
}

void Game::startMinigameCam(int32_t scale) {
    int32_t eye[3], at[3];
    uint16_t yaw, pitch;
    uint32_t blocked;
    if (minigameCam.active()) { minigameCam.position(eye); yaw = minigameCam.yaw(); pitch = minigameCam.pitch(); blocked = minigameCam.blockedFrames(); }
    else if (playerCar >= 0) { carCam.position(eye); yaw = carCam.yaw(); pitch = carCam.pitch(); blocked = carCam.blockedFrames(); }
    else { camera.position(eye); yaw = camera.yaw; pitch = camera.pitch(); blocked = camera.blockedFrames(); }
    CameraView rows;
    rows.set(eye, yaw, pitch, 1, 1);   // RecalculateMatrix: MakeRotationZ(yaw) x MakeRotationX(-0x4000 - pitch)
    const int32_t right[3] = {rows.m[0], rows.m[1], rows.m[2]};
    playerFollowPoint(at);
    minigameCam.start(collision, eye, yaw, pitch, right, scale, at, false, blocked);
}

void Game::restoreCam() {
    if (!minigameCam.active()) return;
    int32_t eye[3]; minigameCam.position(eye);
    if (playerCar >= 0) carCam.inherit(eye, minigameCam.yaw(), minigameCam.pitch(), minigameCam.blockedFrames());
    else {
        camera.reset(player.pos, player.heading());
        camera.inherit(eye, minigameCam.yaw(), minigameCam.pitch(), minigameCam.blockedFrames());
    }
    minigameCam.stop();
}

void Game::leaveFootView(int32_t eye[3], uint16_t& yaw, uint16_t& pitch) {
    if (minigameCam.active()) {
        minigameCam.position(eye); yaw = minigameCam.yaw(); pitch = minigameCam.pitch();
        minigameCam.stop();
        return;
    }
    camera.position(eye); yaw = (uint16_t)camera.yaw; pitch = camera.pitch();
}

void Game::leaveCarView(int32_t eye[3], uint16_t& yaw, uint16_t& pitch, uint32_t& blockedFrames) {
    if (minigameCam.active()) {
        minigameCam.position(eye); yaw = minigameCam.yaw(); pitch = minigameCam.pitch();
        blockedFrames = minigameCam.blockedFrames();
        minigameCam.stop();
        return;
    }
    if (playerBoat >= 0) {
        boatCam.position(eye); yaw = boatCam.yaw(); pitch = boatCam.pitch(); blockedFrames = boatCam.blockedFrames();
        return;
    }
    carCam.position(eye); yaw = carCam.yaw(); pitch = carCam.pitch(); blockedFrames = carCam.blockedFrames();
}

// ---- HUD pause screen ---------------------------------------------------------------------------------------
void Game::setPause(bool open) {
    if (open == pauseOpen) return;
    pauseOpen = open;
    uiPaused = open;
    Plugins_RefreshMouseCapture();
    Audio_SetSfxPaused(open);
    if (open) pauseScreen.opened(OS_TimeAccurate());
}

bool Game::pauseKey(int k) {
    // PC bindings for the original pause/resume action; other input stays out of gameplay.
    if (k == SDL_SCANCODE_UP || k == SDL_SCANCODE_DOWN) {   // PC: the mods' pause buttons
        pauseScreen.select(k == SDL_SCANCODE_DOWN ? 1 : -1);
        return true;
    }
    const bool enter = k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_KP_ENTER;
    if (enter && pauseScreen.pressSelected(*this)) return true;
    if (k == SDL_SCANCODE_ESCAPE || k == SDL_SCANCODE_BACKSPACE || enter) {
        TheSound().playHud(326, 127);
        setPause(false);
    }
    return true;
}

void Game::renderPause(int W, int H) {
    pauseScreen.render(*this, W, H);
}

void Game::shutdown() {
    TheLightning().reset();
    closePda();
    radio.shutdown();
    deathScreen.shutdown();
    pauseScreen.shutdown();
    WeaponHud_Shutdown();
    gameplayHud.shutdown();
    Plugins_Shutdown();
}

void Game::updateCoreAim(int16_t inputYaw) {
    coreAimKick_ = std::max(0.f, coreAimKick_ - coreAimKick_ * 0.25f);
    const bool allowOnFoot = playerCar < 0 && !player.dead && !player.attached && !uiPaused && !pauseOpen &&
                             !pdaOpen_ && !mapScreen.isOpen() && !cutscene && !scope.active && !devMenu.open() &&
                             Plugins_GameInput();
    if (pcSettings.mouseAim && allowOnFoot && Host_ActiveDevice() != InputDevice::Touch) {
        int mx = 0, my = 0;
        Host_GetMouse(&mx, &my);
        coreAimX_ = (float)mx;
        coreAimY_ = (float)my;
        float worldPt[3]{};
        if (screenToWorld(coreAimX_, coreAimY_, (int)OS_ScreenGetWidth(), (int)OS_ScreenGetHeight(), worldPt)) {
            coreAimOnPed_ = false;
            if (pcSettings.mouseAimAssist) {
                float best = 1.5f * 1.5f;
                for (const Pedestrians::Ped& p : peds.peds) {
                    if (p.body.dead || p.body.reacting()) continue;
                    const float px = p.body.pos[0] / 4096.f, py = p.body.pos[1] / 4096.f;
                    const float dx = px - worldPt[0], dy = py - worldPt[1];
                    const float d2 = dx * dx + dy * dy;
                    if (d2 < best) {
                        best = d2;
                        worldPt[0] = px;
                        worldPt[1] = py;
                        worldPt[2] = p.body.pos[2] / 4096.f + 1.f;
                        coreAimOnPed_ = true;
                    }
                }
            } else {
                worldPt[2] = player.pos[2] / 4096.f + 1.f;
            }
            for (int k = 0; k < 3; ++k) aimOverride.target[k] = (int32_t)std::lround(worldPt[k] * 4096.f);
            aimOverride.on = true;
            coreMouseAimActive_ = true;
            corePadAimActive_ = false;
            if (pcSettings.mouseWheelWeapons) {
                while (int w = Host_PopWheel()) weaponCycle += (w > 0 ? 1 : -1);
            }
            if (const Weapon* cw = playerWeapons.current()) {
                const int ammo = cw->ammoCount();
                if (cw->type == coreAimPrevType_ && ammo != -1 && coreAimPrevAmmo_ >= 0 && ammo < coreAimPrevAmmo_)
                    coreAimKick_ = 1.f;
                coreAimPrevType_ = cw->type;
                coreAimPrevAmmo_ = ammo;
            }
            return;
        }
    }
    if (coreMouseAimActive_) {
        aimOverride.on = false;
        coreMouseAimActive_ = false;
        coreAimOnPed_ = false;
    }
    // Controller twin-stick right-stick aim on foot when mouse aim is not active
    const HostPad& pad = Host_Pad();
    // (on already from the pad's own last tick, or it would go off and on every other tick)
    if (pcSettings.controllerLayout != kPadOriginal &&
        allowOnFoot && (corePadAimActive_ || !aimOverride.on) && pad.connected && (pad.rx != 0.f || pad.ry != 0.f)) {
        const int16_t yaw = (int16_t)(inputYaw + padAngle(pad.rx, pad.ry));
        const float rad = (float)yaw * (3.14159265f / 32768.f);
        aimOverride.target[0] = player.pos[0] + (int32_t)std::lround(std::sin(rad) * 8.f * 4096.f);
        aimOverride.target[1] = player.pos[1] + (int32_t)std::lround(std::cos(rad) * 8.f * 4096.f);
        aimOverride.target[2] = player.pos[2] + 0x1000;
        aimOverride.on = true;
        corePadAimActive_ = true;
    } else if (corePadAimActive_) {
        aimOverride.on = false;
        corePadAimActive_ = false;
    }
}

void Game::renderCoreAimAndTouch(int W, int H) {
    if (coreMouseAimActive_ && pcSettings.mouseCrosshair && W > 0 && H > 0) {
        const float x = coreAimX_, y = coreAimY_, t = 2.f;
        const float gap = 4.f + 7.f * coreAimKick_, r = gap + 8.f;
        const uint32_t shade = 0x000000A8u;
        const uint32_t col = coreAimOnPed_ ? 0xF04838F0u : 0xF2C230F0u;
        Hud_Rect(x - r - 1.f, y - t * 0.5f - 1.f, r - gap + 2.f, t + 2.f, shade);
        Hud_Rect(x + gap - 1.f, y - t * 0.5f - 1.f, r - gap + 2.f, t + 2.f, shade);
        Hud_Rect(x - t * 0.5f - 1.f, y - r - 1.f, t + 2.f, r - gap + 2.f, shade);
        Hud_Rect(x - t * 0.5f - 1.f, y + gap - 1.f, t + 2.f, r - gap + 2.f, shade);
        Hud_Rect(x - r, y - t * 0.5f, r - gap, t, col);
        Hud_Rect(x + gap, y - t * 0.5f, r - gap, t, col);
        Hud_Rect(x - t * 0.5f, y - r, t, r - gap, col);
        Hud_Rect(x - t * 0.5f, y + gap, t, r - gap, col);
        Hud_Rect(x - 1.f, y - 1.f, 2.f, 2.f, col);
    }

    if (touchControlsLive()) touchPad.render(*this, W, H);
}
