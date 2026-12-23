// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// GTA: Chinatown Wars - PC port, the game itself (work in progress).
//   ctw_game [--data DIR] [--mods DIR] [--shot out.bmp --frames N]
// --data defaults to the "data" folder next to the exe (or "data" in the current folder while developing), --mods
// to the "mods" folder next to the exe.
#include "game.h"
#include "intro.h"
#include "hud.h"
#include "plugins.h"
#include "os/os.h"
#include "audio/audio.h"
#include "os/license.h"
#include "gfx/assets.h"
#include "loadingscreen.h"
#include "video/movie.h"
#include <SDL.h>   // SDL_main
#include <glad/gl.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>
#include <stb_image_write.h>

static bool saveBmp(const char* path) {
    int W = (int)OS_ScreenGetWidth(), H = (int)OS_ScreenGetHeight();
    int stride = (W * 3 + 3) & ~3;
    std::vector<unsigned char> px((size_t)stride * H);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, W, H, GL_BGR, GL_UNSIGNED_BYTE, px.data());
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    unsigned char bf[54] = {'B', 'M'};
    unsigned fileSize = 54 + (unsigned)px.size(), off = 54, dib = 40;
    short planes = 1, bpp = 24;
    memcpy(bf + 2, &fileSize, 4); memcpy(bf + 10, &off, 4); memcpy(bf + 14, &dib, 4);
    memcpy(bf + 18, &W, 4); memcpy(bf + 22, &H, 4); memcpy(bf + 26, &planes, 2); memcpy(bf + 28, &bpp, 2);
    fwrite(bf, 1, 54, f);
    fwrite(px.data(), 1, px.size(), f);
    fclose(f);
    return true;
}

// --capture: the frame at half size as a JPEG (2 x 2 averages, top row first), for checking whole runs frame by frame
static bool saveCaptureJpg(const std::string& path) {
    const int W = (int)OS_ScreenGetWidth(), H = (int)OS_ScreenGetHeight(), w = W / 2, h = H / 2;
    if (w <= 0 || h <= 0) return false;
    std::vector<unsigned char> px((size_t)W * H * 3), out((size_t)w * h * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, W, H, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) {
                const int sy = H - 2 - 2 * y;
                const unsigned sum = px[((size_t)sy * W + 2 * x) * 3 + c] + px[((size_t)sy * W + 2 * x + 1) * 3 + c] +
                                     px[((size_t)(sy + 1) * W + 2 * x) * 3 + c] + px[((size_t)(sy + 1) * W + 2 * x + 1) * 3 + c];
                out[((size_t)y * w + x) * 3 + c] = (unsigned char)((sum + 2) / 4);
            }
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    const int ok = stbi_write_jpg_to_func([](void* file, void* data, int size) { fwrite(data, 1, (size_t)size, (FILE*)file); },
                                          f, w, h, 3, out.data(), 85);
    fclose(f);
    return ok != 0;
}

int main(int argc, char** argv) {
    if (argc == 2 && !strcmp(argv[1], "--license")) { Ctw_PrintLicense(); return 0; }
    std::string data, mods;
    const char* shot = nullptr;
    int frames = 60;
    int shotEvery = 0;
    const char* capture = nullptr;
    int captureFrom = 0;   // --shot-every N: also save <shot>_<frame>.bmp every N frames (watching motion)
    const char* keys = nullptr;
    const char* ui = nullptr;   // shot mode: "frame:key=N;frame:click=x,y;frame:mouse=x,y;frame:wheel=x,y,n;frame:goto=x,y;frame:tp=x,y" (UI tests)
    bool trace = false;
    const char* movieShot = nullptr;        // --movie-shot BMP: the intro movie --frames frames in (testing)
    const char* loadingShot = nullptr;      // --loading-shot BMP: the loading screen after --frames frames (testing)
    const char* exportTextures = nullptr;   // --export-textures DIR: every game texture as <id>.png (for modders)
    struct XC { float x, y, h; int id = 0; };
    std::vector<XC> extraCars;
    float hour = -1;
    int forceWeather = -1;
    int forceWanted = -1;
    int dieAt = -1;   // --die N: the player dies on frame N (testing the death sequence)
    int startMoney = -1;   // --money N: start with this much money (testing the HUD's cash)
    // --play-movie: shot mode plays the intro movie as a new game does (first, or where a mission plays it)
    bool playMovie = false;
    bool newGame = false;   // --newgame: the newer save, else a new game (Game::newGameOrLoad)
    int teleportFrame = -1;   // --teleport F:X:Y
    int swapGroup = -1, swapState = 0;   // --swap G:S: a building swap group's state (WorldImpl::SetSwapState)
    float teleportX = 0, teleportY = 0;
    const char* missionName = nullptr;   // --mission NAME: start this mission (kena01) at the start
    std::string sceneName;               // --scene NAME: at this scene of it (Mission::testScene)
    const char* sequenceName = nullptr;   // --seq NAME: play this cutscene sequence (CSS_*.seq) at the start
    const char* giveWeapons = nullptr;
    int fireFrom = -1, throwFrom = -1, throwTo = -1;
    float freeCam[5] = {0, 0, 0, 0, 0}, renderDistance = -1.f;
    bool freeCamSet = false;
    bool startFullscreen = false;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--collision")) { TheGame().showDebug = TheGame().showCollision = true; continue; }
        if (!strcmp(argv[i], "--trace")) { trace = true; continue; }
        if (!strcmp(argv[i], "--play-movie")) { playMovie = true; continue; }
        if (!strcmp(argv[i], "--newgame")) { newGame = true; continue; }   // shot mode: start as Game::run does
        if (!strcmp(argv[i], "--fullscreen")) { startFullscreen = true; continue; }
        const char* option = argv[i];
        int values = 1;
        if (!strcmp(option, "--walk") || !strcmp(option, "--drive") || !strcmp(option, "--pos")) values = 2;
        else if (!strcmp(option, "--car")) values = 3;
        else if (!strcmp(option, "--veh")) values = 4;
        else if (!strcmp(option, "--freecam")) values = 5;
        else if (strcmp(option, "--data") && strcmp(option, "--mods") && strcmp(option, "--shot") &&
                 strcmp(option, "--frames") && strcmp(option, "--keys") && strcmp(option, "--export-textures") && strcmp(option, "--loading-shot") && strcmp(option, "--movie-shot") && strcmp(option, "--ui") && strcmp(option, "--state") &&
                 strcmp(option, "--enter") && strcmp(option, "--handbrake") && strcmp(option, "--burnout") && strcmp(option, "--hour") &&
                 strcmp(option, "--weather") && strcmp(option, "--weapon") && strcmp(option, "--fire") && strcmp(option, "--throw") && strcmp(option, "--wanted") && strcmp(option, "--die") && strcmp(option, "--money") && strcmp(option, "--seq") && strcmp(option, "--mission") && strcmp(option, "--scene") && strcmp(option, "--teleport") && strcmp(option, "--swap") &&
                 strcmp(option, "--shot-every") && strcmp(option, "--capture") && strcmp(option, "--capture-from") && strcmp(option, "--boat-yoke") &&
                 strcmp(option, "--render-distance")) {
            fprintf(stderr, "Unknown option: %s\n", option);
            return 4;
        }
        if (i + values >= argc) {
            fprintf(stderr, "%s requires %d value(s)\n", option, values);
            return 4;
        }
        if (!strcmp(argv[i], "--data")) data = argv[i + 1];
        if (!strcmp(argv[i], "--mods")) mods = argv[i + 1];
        if (!strcmp(argv[i], "--shot")) shot = argv[i + 1];
        if (!strcmp(argv[i], "--frames")) frames = atoi(argv[i + 1]);
        if (!strcmp(argv[i], "--shot-every")) shotEvery = atoi(argv[i + 1]);
        if (!strcmp(argv[i], "--capture")) capture = argv[i + 1];   // shot mode: every frame into DIR/NNNNNN.jpg
        if (!strcmp(argv[i], "--capture-from")) captureFrom = atoi(argv[i + 1]);   // ... from this frame on
        if (!strcmp(argv[i], "--ui")) ui = argv[i + 1];
        if (!strcmp(argv[i], "--export-textures")) exportTextures = argv[i + 1];
        if (!strcmp(argv[i], "--loading-shot")) loadingShot = argv[i + 1];
        if (!strcmp(argv[i], "--movie-shot")) movieShot = argv[i + 1];
        if (!strcmp(argv[i], "--keys")) keys = argv[i + 1];   // shot mode: comma-separated SDL scancodes to press
        if (!strcmp(argv[i], "--walk") && i + 2 < argc) {       // shot mode: hold this input (x y, -1..1) all frames
            TheGame().scriptedInput = true;
            TheGame().scriptedMove[0] = (float)atof(argv[i + 1]);
            TheGame().scriptedMove[1] = (float)atof(argv[i + 2]);
        }
        if (!strcmp(argv[i], "--state")) TheGame().scriptedState = atoi(argv[i + 1]);   // 1 walk, 2 run, 3 sprint
        if (!strcmp(argv[i], "--enter"))   // press enter/exit on these frames (comma-separated)
            for (const char* q = argv[i + 1]; *q;) {
                TheGame().scriptedEnterFrames.push_back(atoi(q));
                while (*q && *q != ',') ++q;
                if (*q) ++q;
            }
        if (!strcmp(argv[i], "--drive") && i + 2 < argc) {   // hold throttle (1 / -1) and steer (-1 / 1) while driving
            TheGame().scriptedInput = true;
            TheGame().scriptedDrive = atoi(argv[i + 1]);
            TheGame().scriptedSteer = atoi(argv[i + 2]);
        }   // shot mode: print the player state every frame
        if (!strcmp(argv[i], "--handbrake")) TheGame().scriptedHandbrakeFrame = atoi(argv[i + 1]);   // hold it from frame N
        if (!strcmp(argv[i], "--burnout") &&   // hold the burnout button over frames A:B
            sscanf(argv[i + 1], "%d:%d", &TheGame().scriptedBurnoutFrom, &TheGame().scriptedBurnoutTo) == 2)
            TheGame().scriptedInput = true;
        if (!strcmp(argv[i], "--car") && i + 3 < argc)   // testing: an extra parked car (x y heading-degrees)
            extraCars.push_back({(float)atof(argv[i + 1]), (float)atof(argv[i + 2]), (float)atof(argv[i + 3])});
        if (!strcmp(argv[i], "--veh") && i + 4 < argc)   // testing: an extra vehicle of this info id (id x y heading-degrees)
            extraCars.push_back({(float)atof(argv[i + 2]), (float)atof(argv[i + 3]), (float)atof(argv[i + 4]), atoi(argv[i + 1])});
        if (!strcmp(argv[i], "--boat-yoke")) {   // testing: every boat's throttle and steer over frames A:B (A:B:T:S)
            Game::BoatYokeSpan s;
            if (sscanf(argv[i + 1], "%d:%d:%d:%d", &s.from, &s.to, &s.throttle, &s.steer) == 4)
                TheGame().scriptedBoatYoke.push_back(s);
        }
        if (!strcmp(argv[i], "--hour")) hour = (float)atof(argv[i + 1]);   // testing: start at this time of day
        if (!strcmp(argv[i], "--weather")) forceWeather = atoi(argv[i + 1]);   // testing: ForceWeather(0..7)
        if (!strcmp(argv[i], "--wanted")) forceWanted = atoi(argv[i + 1]);     // testing: SetLevel(0..6)
        if (!strcmp(argv[i], "--die")) dieAt = atoi(argv[i + 1]);
        if (!strcmp(argv[i], "--money")) startMoney = atoi(argv[i + 1]);
        if (!strcmp(argv[i], "--seq")) sequenceName = argv[i + 1];
        if (!strcmp(argv[i], "--mission")) missionName = argv[i + 1];
        if (!strcmp(argv[i], "--scene")) sceneName = argv[i + 1];   // testing, with --mission: kena10 ling, kena11 boss, kena02 dojo or restaurant, jaoa01 garage
        if (!strcmp(argv[i], "--swap")) sscanf(argv[i + 1], "%d:%d", &swapGroup, &swapState);
        if (!strcmp(argv[i], "--teleport"))   // shot mode: put the player (or his car) at X Y on frame F
            sscanf(argv[i + 1], "%d:%f:%f", &teleportFrame, &teleportX, &teleportY);
        if (!strcmp(argv[i], "--weapon")) giveWeapons = argv[i + 1];   // testing: give these weapon types (comma-separated)
        if (!strcmp(argv[i], "--throw")) {   // testing: hold the throw button over frames A:B
            if (sscanf(argv[i + 1], "%d:%d", &throwFrom, &throwTo) != 2) throwTo = throwFrom + 1;
            TheGame().scriptedInput = true;
        }
        if (!strcmp(argv[i], "--fire")) {   // testing: hold the fire button from this frame on
            fireFrom = atoi(argv[i + 1]);
            TheGame().scriptedInput = true;
        }
        if (!strcmp(argv[i], "--freecam") && i + 5 < argc) {    // testing: a fixed camera (x y z yaw pitch), as a mod sets one
            for (int k = 0; k < 5; ++k) freeCam[k] = (float)atof(argv[i + 1 + k]);
            freeCamSet = true;
        }
        if (!strcmp(argv[i], "--render-distance")) renderDistance = (float)atof(argv[i + 1]);   // testing: units of city drawn
        if (!strcmp(argv[i], "--pos") && i + 2 < argc) {        // start position (testing)
            TheGame().player.pos[0] = (int32_t)(atof(argv[i + 1]) * 4096.0);
            TheGame().player.pos[1] = (int32_t)(atof(argv[i + 2]) * 4096.0);
        }
        i += values;
    }
    // defaults: "data", "mods" and "saves" next to the exe (or "data" in the current folder while developing)
    char* baseC = SDL_GetBasePath();
    std::string base = baseC ? baseC : "";
    SDL_free(baseC);
    if (data.empty())
        data = std::filesystem::exists(base + "data/game.pak") || !std::filesystem::exists("data") ? base + "data" : "data";
    if (mods.empty()) mods = base + "mods";
    OS_SetDocumentsRoot((base + "saves").c_str());
    if (!Host_Init("GTA: Chinatown Wars (PC port)", 1280, 720)) return 1;
    if (startFullscreen && !shot) Host_SetFullscreen(true);
    OS_SetResourceRoot(data.c_str());
    if (movieShot) {   // plays the intro's sound and picture in real time up to the requested point
        Audio_Init();
        Movie movie;
        bool ok = movie.open(data + "/ctw_iphone_intro.mp4");
        const double start = OS_TimeAccurate();
        while (ok && movie.clock() < frames / 30.0 && movie.update(OS_TimeAccurate() - start)) OS_ThreadSleep(2000);
        printf("movie %dx%d, at %.2f s, %u pictures\n", movie.width(), movie.height(), movie.clock(), movie.pictures());
        if (ok && movie.frameReady()) {
            glViewport(0, 0, (int)OS_ScreenGetWidth(), (int)OS_ScreenGetHeight());
            glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
            glRasterPos2f(-1, 1); glPixelZoom((float)OS_ScreenGetWidth() / movie.width(), -(float)OS_ScreenGetHeight() / movie.height());
            glDrawPixels(movie.width(), movie.height(), GL_RGBA, GL_UNSIGNED_BYTE, movie.rgba().data());
            ok = saveBmp(movieShot);
        } else ok = false;
        movie.close();
        Host_Shutdown();
        return ok ? 0 : 3;
    }
    if (loadingShot) {
        LoadingScreen loading;
        if (!loading.init(data)) fprintf(stderr, "loading screen artwork missing\n");
        const double at = frames / 30.0;   // from start-up: the legal splash first, then the loading app
        if (at < LoadingScreen::kLegalSeconds) loading.renderLegal((int)OS_ScreenGetWidth(), (int)OS_ScreenGetHeight());
        else loading.render((int)OS_ScreenGetWidth(), (int)OS_ScreenGetHeight(), at - LoadingScreen::kLegalSeconds);
        const bool ok = saveBmp(loadingShot);
        loading.shutdown();
        Host_Shutdown();
        return ok ? 0 : 3;
    }
    if (exportTextures) {   // modding help: dump the textures, then quit
        std::error_code ec;
        std::filesystem::create_directories(exportTextures, ec);
        if (!Assets_Open(data)) { fprintf(stderr, "Could not open the game files in %s\n", data.c_str()); Host_Shutdown(); return 2; }
        int count = 0;
        for (int id = 0; id < Assets_TextureIdLimit(); ++id)
            if (Assets_ExportTexturePNG(id, std::string(exportTextures) + "/" + std::to_string(id) + ".png")) ++count;
        printf("Exported %d textures to %s\n", count, exportTextures);
        Host_Shutdown();
        return count ? 0 : 2;
    }
    Game& game = TheGame();
    game.startupScreens = !shot && !missionName;   // automated runs do not wait for the five-second legal splash
    if (!game.init(data, mods)) {
        game.shutdown();
        if (game.quitRequested) { Host_Shutdown(); return 0; }
        std::string msg = "Could not find the game files.\n\nPut the files from your own copy of GTA: Chinatown Wars in:\n" + data;
        fprintf(stderr, "%s\n", msg.c_str());
        const char* hl = std::getenv("CTW_HEADLESS");
        bool headless = shot != nullptr || (hl && *hl && std::strcmp(hl, "0") != 0);
        if (!headless)
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "GTA: Chinatown Wars", msg.c_str(), nullptr);
        Host_Shutdown();
        return 2;
    }
    if (hour >= 0) {
        game.world.timeCycle().setTime((uint32_t)(hour * 4096.f));
        game.world.timeCycle().evaluate();
    }
    if (forceWeather >= 0) game.weather.force(game, forceWeather & 7);
    if (renderDistance > 0.f) game.setRenderDistance(renderDistance);
    if (freeCamSet) {   // (the game camera's lens, then the given place and direction: Plugins' set_free_camera)
        WorldCamera lens;
        game.viewCamera(lens);
        game.freeCam.cam = lens;
        game.freeCam.on = true;
        for (int k = 0; k < 3; ++k) game.freeCam.cam.eye[k] = freeCam[k];
        game.freeCam.cam.setYawPitch(freeCam[3], freeCam[4]);
    }
    if (forceWanted >= 0) game.wanted.setLevel(forceWanted, false, false);
    if (startMoney >= 0) game.giveMoney((uint32_t)startMoney);
    if (sequenceName) game.startSequence(sequenceName);
    if (missionName) {   // (it reports a missing file itself)
        game.actStructure.initialise(game, false);
        game.startupScreens = !shot;   // (missions play their movies)
        if (!game.startMission(missionName, sceneName) && !shot) {
            game.shutdown();
            Host_Shutdown();
            return 4;
        }
    }
    else if (newGame || !shot) game.newGameOrLoad();
    if (swapGroup >= 0) game.world.swaps().setState(swapGroup, swapState);
    for (const char* p = giveWeapons; p && *p;) {
        const int type = atoi(p);
        game.playerWeapons.give(type, Weapons_DefaultAmmo(type), true);
        game.playerWeapons.setUse(type, false);   // testing: hold it (GiveWeapon does not select every weapon)
        while (*p && *p != ',') ++p;
        if (*p) ++p;
    }
    for (const XC& c : extraCars) {
        int32_t at[3] = {(int32_t)(c.x * 4096), (int32_t)(c.y * 4096), 0};
        if (c.id >= 0 && c.id < (int)game.vehicleInfos.size() &&
            (game.vehicleInfos[c.id].type() & 0xFFFE) == 2)   // a boat info: float it on the water
            game.spawnBoat(c.id, at, (int16_t)(c.h * 65536 / 360));
        else
            game.spawnCar(c.id, at, (int16_t)(c.h * 65536 / 360));
    }
    if (shot && playMovie) {
        if (missionName) game.startupScreens = true;   // (Game::startupScreens: missions play their movies)
        else if (!IntroMovie::play(data)) game.quitRequested = true;
    }
    if (shot) {   // automated test: run N game frames, optionally press keys, save a screenshot
        for (int f = 0; f < frames; ++f) {
            if (fireFrom >= 0) game.scriptedFire = f >= fireFrom;
            if (throwFrom >= 0) game.scriptedThrow = f >= throwFrom && f < throwTo;
            if (f == dieAt) game.player.takeDamage(1000, true);
            if (f == teleportFrame) {
                const int32_t at[3] = {(int32_t)(teleportX * 4096), (int32_t)(teleportY * 4096), 0};
                std::copy(at, at + 3, game.player.pos);
                game.player.placeOnGround(&game.collision);
                game.world.loadAllNow(teleportX, teleportY);
            }
            game.tick();
            if (capture && f >= captureFrom) {
                game.render((int)OS_ScreenGetWidth(), (int)OS_ScreenGetHeight());
                char name[32];
                std::snprintf(name, sizeof name, "/%06d.jpg", f);
                saveCaptureJpg(std::string(capture) + name);
            }
            if (shotEvery > 0 && f % shotEvery == 0) {
                game.render((int)OS_ScreenGetWidth(), (int)OS_ScreenGetHeight());
                std::string base = shot;
                if (base.size() > 4 && base.compare(base.size() - 4, 4, ".bmp") == 0) base.resize(base.size() - 4);
                saveBmp((base + "_" + std::to_string(f) + ".bmp").c_str());
            }
            if (trace)
                for (const Projectiles::Projectile& p : game.projectiles.list())
                    printf("f%3d projectile %d at %.2f %.2f %.2f life %d%c", f, p.kind, p.pos[0] / 4096.0,
                           p.pos[1] / 4096.0, p.pos[2] / 4096.0, p.lifetime, 10);
            if (trace && game.playerWeapons.current()) {
                const Weapon& w = *game.playerWeapons.current();
                printf("f%3d weapon %d state %d timer %d ammo %d clip %d target %d:%u%s fire %d,%d%c", f, w.type, w.state, w.timer, w.ammo, w.clip,
                       game.targeting.target.kind, game.targeting.target.uid, game.targeting.locked ? " locked" : "",
                       game.player.fireDir[0], game.player.fireDir[1], 10);
            }
            if (ui) {   // UI tests: this frame's scripted input, then a rendered frame for the immediate-mode UI
                for (const char* p = ui; *p;) {
                    int at = -1, x = 0, y = 0, n = 0;
                    char what[8] = "";
                    if (sscanf(p, "%d:%7[a-z]=%d,%d,%d", &at, what, &x, &y, &n) >= 3 && at == f) {
                        if (!strcmp(what, "key")) {   // as Game::run: a key the game does not take may be the vehicle button
                            if (!game.key(x) && (x == SDL_SCANCODE_F || x == SDL_SCANCODE_RETURN)) {
                                game.enterPressed = true;
                                game.scriptWalk.on = false;
                            }
                        }
                        else if (!strcmp(what, "die")) game.player.takeDamage(0x7FFF, true);   // (die=0,0: a death)
                        else if (!strcmp(what, "garage")) { // headless QA: garage=id,1 opens; garage=id,0 closes
                            if (y) game.garages.open(x); else game.garages.close(x);
                        }
                        else if (!strcmp(what, "goto")) {   // walk or swim (running) to whole units x, y
                            game.scriptWalk.on = true;
                            game.scriptWalk.target[0] = x * 4096; game.scriptWalk.target[1] = y * 4096;
                            game.scriptWalk.walking = false;
                        } else if (!strcmp(what, "tp")) {   // the player, or his car, to whole units x, y
                            const int32_t at[3] = {x * 4096, y * 4096, 0};
                            if (game.playerCar >= 0) {
                                Vehicle& c = game.cars[game.playerCar];
                                int32_t to[3] = {at[0], at[1], c.pos[2]};
                                const float q[4] = {0, 0, 0, 1};
                                const int32_t still[3] = {0, 0, 0};
                                c.setPose(to, q, still);
                            } else {
                                std::copy(at, at + 3, game.player.pos);
                                game.player.placeOnGround(&game.collision);
                            }
                            game.world.loadAllNow((float)x, (float)y);
                        }
                        else if (!strcmp(what, "down") || !strcmp(what, "up")) {   // a held left button (drags)
                            Host_TestMouse(x, y, !strcmp(what, "down") ? 1 : 0, 0);
                            Host_TestMouseHeld(!strcmp(what, "down") ? 1 : 0);
                        } else Host_TestMouse(x, y, !strcmp(what, "click") ? 1 : 0, !strcmp(what, "wheel") ? n : 0);
                    }
                    while (*p && *p != ';') ++p;
                    if (*p) ++p;
                }
                game.render((int)OS_ScreenGetWidth(), (int)OS_ScreenGetHeight());
            }
            if (trace && game.playerCar >= 0) {
                const Vehicle& c = game.cars[game.playerCar];
                printf("f%3d car %.2f %.2f %.2f speed %.2f gear %d head %d phys %d simple %d up %d hp %d\n", f, c.pos[0] / 4096.f, c.pos[1] / 4096.f,
                       c.pos[2] / 4096.f, c.speed() / 4096.f, c.gear(), c.heading(), c.physicsActive(), c.simple(), c.up[2], c.health());
                for (size_t k = 0; k < game.cars.size(); ++k)
                    if ((int)k != game.playerCar && game.cars[k].physicsActive())
                        printf("      car%zu %.2f %.2f %.2f speed %.2f head %d\n", k, game.cars[k].pos[0] / 4096.f, game.cars[k].pos[1] / 4096.f,
                               game.cars[k].pos[2] / 4096.f, game.cars[k].speed() / 4096.f, game.cars[k].heading());
            } else if (trace && game.playerBoat >= 0) {
                const Boat& b = game.boats[game.playerBoat];
                printf("f%3d boat %.2f %.2f %.2f speed %.2f head %d water %d exit %d\n", f, b.pos[0] / 4096.f, b.pos[1] / 4096.f,
                       b.pos[2] / 4096.f, b.speed() / 4096.f, b.heading(), b.inWater, game.task.exitState);
            } else if (trace) {
                float p[3];
                game.player.posf(p);
                printf("f%3d pos %.3f %.3f %.3f lvl %d ground %d vz %.2f head %d cam %d pitch %d wanted %d hp %d%s%s\n", f, p[0], p[1], p[2],
                       game.player.level(), game.player.onGround(), game.player.vel[2] / 4096.f, game.player.heading(),
                       (int16_t)game.camera.yaw, (int16_t)game.camera.pitch(), game.wanted.level(), game.player.health,
                       game.player.dead ? " dead" : "", game.arrested() ? " arrested" : "");
            }
        }
        if (keys)
            for (const char* p = keys; *p;) {
                game.key(atoi(p));
                while (*p && *p != ',') ++p;
                if (*p) ++p;
            }
        game.render((int)OS_ScreenGetWidth(), (int)OS_ScreenGetHeight());
        if (trace) {
            printf("cars %zu:", game.cars.size());
            for (const Vehicle& c : game.cars) printf(" [%s %.1f %.1f]", game.vehicleInfos[c.infoId].name().c_str(), c.pos[0] / 4096.f, c.pos[1] / 4096.f);
            printf("\n");
        }
        if (trace) {
            printf("music playing %d at %.1f s, ", Audio_MusicPlaying() ? 1 : 0, Audio_MusicPosition());
            printf("peds %zu (max %d):", game.peds.peds.size(), game.peds.maxPeds);
            for (const Pedestrians::Ped& p : game.peds.peds)
                printf(" [type %d/%d %.1f %.1f -> %.1f %.1f node %d,%d:%d%s]", p.type, p.subtype, p.body.pos[0] / 4096.f,
                       p.body.pos[1] / 4096.f, p.target[0] / 4096.f, p.target[1] / 4096.f, p.cur.cx, p.cur.cy, p.cur.index,
                       p.deadFrames >= 0 ? " down" : "");
            printf("%c", 10);
        }
        if (trace) printf("world blocks loaded: %zu\n", game.world.stats().blocks);
        if (trace) {
            printf("money %d, pickups %zu:", game.money, game.pickups.list().size());
            for (const Pickups::Pickup& p : game.pickups.list())
                printf(" [type %d amount %d at %.1f %.1f %.1f state %d]", p.type, p.amount, p.pos[0] / 4096.f, p.pos[1] / 4096.f,
                       p.pos[2] / 4096.f, p.state);
            printf("%c", 10);
        }
        bool ok = saveBmp(shot);
        game.shutdown();
        Host_Shutdown();
        return ok ? 0 : 3;
    }
    game.run();
    game.shutdown();
    Host_Shutdown();
    return 0;
}
