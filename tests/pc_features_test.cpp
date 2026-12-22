// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Verifies PC settings persistence, fast Audio_Probe, PSP controller layout, touch screen routing,
// weapon HUD icon toggle, native top-down mouse aim, post-KEN_A01 mission transition, and unified PDA apps.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "hud.h"
#include "padinput.h"
#include "pcsettings.h"
#include "pda.h"
#include "pdasettings.h"
#include "plugins.h"
#include "audio/audio.h"
#include "os/os.h"
#include <SDL.h>
#include <glad/gl.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

static int failures;
static void check(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; }
}

static void writeBytes(const std::filesystem::path& path, const std::vector<uint8_t>& data) {
    std::ofstream f(path, std::ios::binary);
    f.write((const char*)data.data(), (std::streamsize)data.size());
}

static std::vector<uint8_t> makeMp3Frames(int frames, bool addId3v2, bool addId3v1, bool xingTag) {
    std::vector<uint8_t> out;
    if (addId3v2) {
        uint8_t id3[42]{'I', 'D', '3', 3, 0, 0, 0, 0, 0, 32};
        out.insert(out.end(), id3, id3 + sizeof id3);
    }
    const uint8_t hdr[4] = {0xFF, 0xFB, 0x90, 0x00};
    const size_t frameSize = 417;
    for (int i = 0; i < frames; ++i) {
        std::vector<uint8_t> frame(frameSize, 0);
        std::memcpy(frame.data(), hdr, 4);
        if (i == 0 && xingTag) {
            const size_t xingOff = 4 + 32;
            std::memcpy(frame.data() + xingOff, "Xing", 4);
            frame[xingOff + 7] = 1;
            const uint32_t n = 100;
            frame[xingOff + 8] = (uint8_t)(n >> 24);
            frame[xingOff + 9] = (uint8_t)(n >> 16);
            frame[xingOff + 10] = (uint8_t)(n >> 8);
            frame[xingOff + 11] = (uint8_t)n;
        }
        out.insert(out.end(), frame.begin(), frame.end());
    }
    if (addId3v1) {
        uint8_t tag[128]{'T', 'A', 'G'};
        out.insert(out.end(), tag, tag + 128);
    }
    return out;
}

int main() {
    SDL_setenv("CTW_HEADLESS", "1", 1);
    if (!Host_Init("pc-features-test", 1280, 720)) {
        std::fprintf(stderr, "pc_features_test: no headless GL context, skipping\n");
        return 77;
    }

    const auto dir = std::filesystem::temp_directory_path() /
                     ("ctw-pc-features-" + std::to_string(SDL_GetTicks64()));
    std::filesystem::create_directories(dir / "saves");
    OS_SetDocumentsRoot((dir / "saves").string().c_str());

    // 1. Fast MP3 probe (CBR & Xing VBR)
    {
        const auto cbrPath = dir / "cbr.mp3";
        writeBytes(cbrPath, makeMp3Frames(50, true, true, false));
        AudioTrackInfo cbr{};
        check(Audio_Probe(cbrPath.string(), &cbr) && cbr.sampleRate == 44100 && cbr.channels == 2 &&
                  std::fabs(cbr.seconds - 1.303125) < 0.02,
              "Audio_Probe parses CBR MP3 duration accurately from headers");

        const auto vbrPath = dir / "vbr.mp3";
        writeBytes(vbrPath, makeMp3Frames(4, false, false, true));
        AudioTrackInfo vbr{};
        check(Audio_Probe(vbrPath.string(), &vbr) && vbr.sampleRate == 44100 &&
                  std::fabs(vbr.seconds - (100.0 * 1152.0 / 44100.0)) < 0.01,
              "Audio_Probe reads Xing frame count for VBR tracks");
    }

    // 2. Host toggles (Fullscreen, VSync, Controller Layout, Touch Input)
    {
        Host_SetFullscreen(true);
        check(Host_IsFullscreen(), "Host_SetFullscreen(true) sets fullscreen state");
        Host_ToggleFullscreen();
        check(!Host_IsFullscreen(), "Host_ToggleFullscreen() toggles fullscreen off");

        Host_SetVSync(false);
        check(!Host_IsVSync(), "Host_SetVSync(false) disables VSync");
        Host_SetVSync(true);
        check(Host_IsVSync(), "Host_SetVSync(true) enables VSync");

        Host_SetControllerLayout(1);
        check(Host_GetControllerLayout() == 1, "Host_SetControllerLayout selects PSP Classic layout");
        Host_SetStickDeadzone(0.32f);
        check(std::fabs(Host_GetStickDeadzone() - 0.32f) < 0.01f, "Host_SetStickDeadzone stores stick deadzone");

        Host_SetTouchEnabled(true);
        Host_TestTouch(420, 310, true);
        int tx = 0, ty = 0;
        Host_GetMouse(&tx, &ty);
        check(Host_TouchActive() && Host_MouseDown(0) && tx == 420 && ty == 310,
              "Touch input activates pointer and maps coordinates cleanly");
        Host_TestTouch(-1, -1, false);
        check(!Host_TouchActive(), "Clearing test touch deactivates touch pointer");
    }

    // 3. PcSettings save/load round-trip
    {
        PcSettings out;
        out.fullscreen = true;
        out.vsync = false;
        out.drawDistanceMode = 2;
        out.showWeaponButton = false;
        out.pdaTheme = 3;
        out.mouseAim = true;
        out.mouseCrosshair = false;
        out.mouseAimAssist = false;
        out.mouseWheelWeapons = false;
        out.mouseSensitivity = 8;
        out.keyFire = SDL_SCANCODE_K;
        out.keyThrow = SDL_SCANCODE_L;
        out.controllerLayout = 1;
        out.stickDeadzonePct = 30;
        out.touchEnabled = true;
        out.touchControlsOverlay = true;
        check(out.save(), "PcSettings::save writes saves/settings.ini");

        PcSettings in;
        check(in.load(), "PcSettings::load reads back saves/settings.ini");
        check(in.fullscreen && !in.vsync && in.drawDistanceMode == 2 && !in.showWeaponButton && in.pdaTheme == 3,
              "Graphics settings round-trip intact");
        check(in.mouseAim && !in.mouseCrosshair && !in.mouseAimAssist && !in.mouseWheelWeapons &&
                  in.mouseSensitivity == 8 && in.keyFire == SDL_SCANCODE_K && in.keyThrow == SDL_SCANCODE_L,
              "Keyboard & Mouse settings + keybinds round-trip intact");
        check(in.controllerLayout == 1 && in.stickDeadzonePct == 30 && in.touchEnabled && in.touchControlsOverlay,
              "Controller & Touch settings round-trip intact");
        out.resetKeybinds();
        check(out.keyFire == SDL_SCANCODE_SPACE && out.keyPda == SDL_SCANCODE_P, "resetKeybinds restores defaults");
    }

    // 4. PSP Classic vs Modern controller layout inputs
    {
        HostPad pad;
        pad.connected = true;
        pad.a = true;    // Cross: sprint on foot / gas in car (PSP) vs handbrake in car (Modern)
        pad.b = true;    // Circle: fire on foot (PSP)
        pad.x = false;
        pad.lb = true;   // L1: horn in car (PSP)
        pad.rb = true;   // R1: handbrake in car (PSP)

        bool fire = false, throwing = false;
        PadInput_Weapons(pad, fire, throwing, 1);
        check(fire && !throwing, "PSP Classic layout fires on Circle (B) without throwing");

        Vehicle::Controls dcModern{};
        bool hornModern = false;
        PadInput_Driving(pad, dcModern, hornModern, 0);
        check(dcModern.throttle == 0 && dcModern.handbrake && !hornModern,
              "Modern layout treats A as handbrake and leaves throttle on RT");

        Vehicle::Controls dcPsp{};
        bool hornPsp = false;
        PadInput_Driving(pad, dcPsp, hornPsp, 1);
        check(dcPsp.throttle == 0x1000 && dcPsp.handbrake && hornPsp,
              "PSP Classic layout uses A/Cross for throttle, RB for handbrake, LB for horn");
    }

    // 5. Game integration: Mouse Aim, KEN_A02 car blip persistence, SettingsPdaApp + Pda host
    {
        Game game;
        game.player.pos[0] = 0;
        game.player.pos[1] = 0;
        game.player.pos[2] = 0;
        game.camera.reset(game.player.pos, 0);

        // Native top-down mouse aim
        Host_TestMouse(900, 240, 0, 0);
        game.pcSettings.mouseAim = true;
        game.tick();
        check(game.aimOverride.on, "Native top-down mouseAim drives aimOverride on foot");
        game.pcSettings.mouseAim = false;
        game.tick();
        check(!game.aimOverride.on, "Disabling mouseAim releases aimOverride cleanly");

        // KEN_A02's contact halo stays visible when in a vehicle
        game.actStructure.initialise(game, true);
        game.actStructure.passMission(game, 0x3B1);
        game.actStructure.passMission(game, 0x3BA);
        game.vehicleInfos.resize(1);
        game.playerCar = game.spawnCar(0, game.player.pos, 0, 0);
        game.tick();
        bool hasKenA02Blip = false;
        for (const RadarBlip& b : game.blips) {
            if (b.id == 0x7F02) { hasKenA02Blip = true; break; }
        }
        check(hasKenA02Blip && game.actStructure.launcherCount() == 1 && game.actStructure.launcher(0).mission() == 0x3B2,
              "KEN_A02 yellow restaurant blip remains visible on radar while driving");
        game.playerCar = -1;

        // Multiplayer plugin entry in Pda Home Carousel + SettingsPdaApp interaction
        bool mpTriggered = false;
        Plugins_HostApi().add_pause_button("MULTIPLAYER", [](void* u) { *(bool*)u = true; }, &mpTriggered);
        game.openPda(pda::kAppSettings);
        for (int i = 0; i < 14; ++i) game.pda.process(12, 30);   // finish transition to Running
        check(game.uiPaused && game.pdaOpen_, "openPda pauses game simulation cleanly");

        auto* settings = dynamic_cast<SettingsPdaApp*>(game.pda.app());
        check(settings != nullptr, "SettingsPdaApp loads inside pda::Pda");
        if (settings) {
            // Index 4 in Tab 0 (Graphics): Weapon HUD Icon
            const bool beforeIcon = game.pcSettings.showWeaponButton;
            for (int i = 0; i < 4; ++i) game.pdaKey(SDL_SCANCODE_DOWN);
            game.pdaKey(SDL_SCANCODE_RETURN);
            check(game.pcSettings.showWeaponButton == !beforeIcon,
                  "Toggling Weapon HUD Icon in SettingsPdaApp updates pcSettings.showWeaponButton");

            // Switch to Controls tab, select Fire Key (index 6), rebind to M
            settings->setTab(1);
            for (int i = 0; i < 6; ++i) game.pdaKey(SDL_SCANCODE_DOWN);
            game.pdaKey(SDL_SCANCODE_RETURN);
            check(settings->capturingKey(), "Selecting a keybind row enters capture mode");
            game.pdaKey(SDL_SCANCODE_K);
            check(!settings->capturingKey() && game.pcSettings.keyFire == SDL_SCANCODE_K,
                  "Pressing a key during capture rebinds pcSettings.keyFire");
        }

        // Render PDA cleanly without GL errors
        Hud_BeginOrtho(1024, 768, 1280, 720);
        game.pda.render(1024, 768);
        Hud_End();
        check(glGetError() == GL_NO_ERROR, "Unified PDA renders SettingsPdaApp cleanly without GL errors");

        // Return to Home Carousel and activate MULTIPLAYER plugin entry
        game.pda.returnToHome();
        int safety = 0;
        while (safety++ < 15 && !game.pda.homeOpen()) game.pda.process(0, 0);
        // Navigate right 7 times (GPS MAP -> SETTINGS -> LOAD/SAVE -> STATS -> CONTACTS -> BRIEF -> MUSIC -> MULTIPLAYER)
        for (int i = 0; i < 7; ++i) game.pdaKey(SDL_SCANCODE_RIGHT);
        game.pdaKey(SDL_SCANCODE_RETURN);
        check(mpTriggered && !game.pdaOpen_ && !game.uiPaused,
              "Activating MULTIPLAYER inside Pda Home Carousel closes PDA and launches Multiplayer menu");
        game.shutdown();
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    Host_Shutdown();
    if (failures == 0) std::printf("pc_features_test: all checks passed\n");
    return failures ? 1 : 0;
}
