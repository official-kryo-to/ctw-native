// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "hud.h"
#include "pda.h"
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

// Builds a synthetic valid MPEG-1 Layer III (128 kbps, 44100 Hz, Stereo -> 417 bytes/frame) stream.
static std::vector<uint8_t> makeMp3Frames(int frames, bool addId3v2, bool addId3v1, bool xingTag) {
    std::vector<uint8_t> out;
    if (addId3v2) {
        // 10-byte ID3v2.3 header with synchsafe size 32 + 32 zero bytes
        uint8_t id3[42]{'I', 'D', '3', 3, 0, 0, 0, 0, 0, 32};
        out.insert(out.end(), id3, id3 + sizeof id3);
    }
    const uint8_t hdr[4] = {0xFF, 0xFB, 0x90, 0x00};   // MPEG1 Layer3, 128 kbps, 44100 Hz, Joint Stereo
    const size_t frameSize = 417;
    for (int i = 0; i < frames; ++i) {
        std::vector<uint8_t> frame(frameSize, 0);
        std::memcpy(frame.data(), hdr, 4);
        if (i == 0 && xingTag) {
            const size_t xingOff = 4 + 32;   // MPEG1 stereo side-info is 32 bytes
            std::memcpy(frame.data() + xingOff, "Xing", 4);
            frame[xingOff + 7] = 1;   // frames field present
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

struct PdaTestAccess {
    static void run() {
        const auto dir = std::filesystem::temp_directory_path() /
                         ("ctw-pda-test-" + std::to_string(SDL_GetTicks64()));
        std::filesystem::create_directories(dir / "saves");
        OS_SetDocumentsRoot((dir / "saves").string().c_str());

        // 1. Fast MP3 probe (CBR with ID3v2 + ID3v1, and Xing VBR)
        {
            const auto cbr = makeMp3Frames(50, true, true, false);
            const auto cbrPath = dir / "cbr.mp3";
            writeBytes(cbrPath, cbr);
            AudioTrackInfo info{};
            const bool ok = Audio_Probe(cbrPath.string(), &info);
            // 50 frames * 417 bytes * 8 / 128000 = 1.303125 s
            check(ok && info.sampleRate == 44100 && info.channels == 2 && std::fabs(info.seconds - 1.303125) < 0.02,
                  "Audio_Probe fast CBR path parses sampleRate, channels, and duration");

            const auto vbr = makeMp3Frames(4, false, false, true);
            const auto vbrPath = dir / "vbr.mp3";
            writeBytes(vbrPath, vbr);
            AudioTrackInfo vbrInfo{};
            const bool vbrOk = Audio_Probe(vbrPath.string(), &vbrInfo);
            // Xing header reports 100 frames * 1152 / 44100 = 2.61224 s
            check(vbrOk && vbrInfo.sampleRate == 44100 && std::fabs(vbrInfo.seconds - (100.0 * 1152.0 / 44100.0)) < 0.01,
                  "Audio_Probe reads Xing frame count for VBR tracks");
        }

        // 2. Fullscreen state toggle on host
        Host_SetFullscreen(true);
        check(Host_IsFullscreen(), "Host_SetFullscreen(true) enables fullscreen state");
        Host_ToggleFullscreen();
        check(!Host_IsFullscreen(), "Host_ToggleFullscreen disables fullscreen state");

        // 3. Full PDA menu flow
        Game game;
        game.pda.ready_ = true;

        bool mpClicked = false;
        const int btnId = Plugins_HostApi().add_pause_button("MULTIPLAYER", [](void* u) {
            *(bool*)u = true;
        }, &mpClicked);
        check(btnId >= 0, "mod pause button registers for PDA desktop launcher");

        check(game.key(SDL_SCANCODE_ESCAPE) && game.pauseOpen && game.uiPaused && Audio_SfxPaused(),
              "Escape opens the PDA menu when ready and pauses simulation + SFX");
        check(game.pda.app() == PdaApp::Desktop, "PDA opens on the Desktop home screen");

        Host_TestMouse(-1, -1, 0, 0);
        game.renderPause(1280, 720);
        check(glGetError() == GL_NO_ERROR, "PDA Desktop renders cleanly without GL errors");

        // Navigate Desktop items (index 6 is MULTIPLAYER right after Brief)
        for (int i = 0; i < 6; ++i) check(game.key(SDL_SCANCODE_RIGHT), "Right arrow moves across PDA desktop icons");
        check(game.key(SDL_SCANCODE_RETURN) && mpClicked && !game.pauseOpen && !game.uiPaused,
              "activating MULTIPLAYER on the PDA Desktop closes the PDA and invokes its mod menu");

        // Open PDA -> Settings (icon 2)
        check(game.key(SDL_SCANCODE_ESCAPE) && game.pda.app() == PdaApp::Desktop, "Escape reopens PDA Desktop");
        check(game.key(SDL_SCANCODE_RIGHT) && game.key(SDL_SCANCODE_RIGHT) && game.key(SDL_SCANCODE_RETURN),
              "selecting Settings opens the Settings app");
        check(game.pda.app() == PdaApp::Settings, "Settings app is active");

        // Item 0: Fullscreen ON
        check(game.key(SDL_SCANCODE_RIGHT) && Host_IsFullscreen(), "Settings toggles Fullscreen live");
        Host_SetFullscreen(false);
        // Item 1: Theme Sprunk
        check(game.key(SDL_SCANCODE_DOWN) && game.key(SDL_SCANCODE_RIGHT), "Settings cycles PDA Theme");
        uint32_t theme = 0; std::memcpy(&theme, game.saveGame.codeSection() + 0x190, 4);
        check(theme == 1, "PDA Theme persists into save code section");
        // Item 4: Rotating radar, Item 5: GPS markers, Item 6: Auto-Save
        game.key(SDL_SCANCODE_DOWN);   // SFX
        game.key(SDL_SCANCODE_DOWN);   // Music
        game.key(SDL_SCANCODE_DOWN);   // Rotating Radar
        const bool rotBefore = game.gameplayHud.rotation();
        game.key(SDL_SCANCODE_RIGHT);
        check(game.gameplayHud.rotation() != rotBefore, "Settings toggles Rotating Radar");
        game.key(SDL_SCANCODE_DOWN);   // GPS markers
        game.key(SDL_SCANCODE_RIGHT);
        uint32_t cfg = 0; std::memcpy(&cfg, game.saveGame.codeSection() + 0xC, 4);
        check((cfg >> 24 & 1u) == 1u, "Settings toggles GPS Road Markers bit");
        game.key(SDL_SCANCODE_DOWN);   // Auto-Save
        const bool autoBefore = game.saveGame.autoSaveEnabled();
        game.key(SDL_SCANCODE_RIGHT);
        check(game.saveGame.autoSaveEnabled() != autoBefore, "Settings toggles Auto-Save bit");
        game.renderPause(1280, 720);

        // Escape returns from Settings -> Desktop; Game Menu (icon 1) -> Save Slot 1 -> Delete Slot 1
        check(game.key(SDL_SCANCODE_ESCAPE) && game.pda.app() == PdaApp::Desktop, "Escape returns from Settings to Desktop");
        game.key(SDL_SCANCODE_RIGHT);
        game.key(SDL_SCANCODE_RETURN);
        check(game.pda.app() == PdaApp::GameMenu, "Game Menu opens");
        game.renderPause(1280, 720);
        game.key(SDL_SCANCODE_RETURN);   // Save Game -> SaveLoad
        check(game.pda.app() == PdaApp::SaveLoad, "Save/Load slot selector opens");
        game.key(SDL_SCANCODE_RETURN);   // Save to Slot 1
        uint8_t header[0x44]{};
        check(game.saveGame.slotHeader(0, header), "Save Slot 1 writes a valid savegame0 header");
        game.renderPause(1280, 720);
        game.key(SDL_SCANCODE_ESCAPE);   // Back to GameMenu
        game.key(SDL_SCANCODE_DOWN);     // Load Game
        game.key(SDL_SCANCODE_DOWN);     // Delete Save
        game.key(SDL_SCANCODE_RETURN);   // Enter Delete mode
        game.key(SDL_SCANCODE_RETURN);   // Confirm prompt
        game.key(SDL_SCANCODE_RETURN);   // Execute delete
        check(!game.saveGame.slotHeader(0, header), "Delete Save removes savegame0");

        // Stats (icon 4)
        game.key(SDL_SCANCODE_ESCAPE);   // GameMenu
        game.key(SDL_SCANCODE_ESCAPE);   // Desktop
        game.stats.incPeopleKilled();
        game.giveMoney(500);
        for (int i = 0; i < 4; ++i) game.key(SDL_SCANCODE_RIGHT);
        game.key(SDL_SCANCODE_RETURN);
        check(game.pda.app() == PdaApp::Stats, "Stats app opens");
        for (int t = 0; t < 4; ++t) {
            game.renderPause(1280, 720);
            game.key(SDL_SCANCODE_RIGHT);
        }

        // Brief (icon 5)
        game.hudText.displayObjective(u"Drive to Kenny's restaurant.", 120, true);
        check(!game.hudText.briefHistory().empty(), "HudText records objective into brief history");
        game.key(SDL_SCANCODE_ESCAPE);   // Desktop
        for (int i = 0; i < 5; ++i) game.key(SDL_SCANCODE_RIGHT);
        game.key(SDL_SCANCODE_RETURN);
        check(game.pda.app() == PdaApp::Brief, "Brief app opens");
        game.renderPause(1280, 720);
        game.key(SDL_SCANCODE_ESCAPE);   // Desktop
        game.key(SDL_SCANCODE_ESCAPE);   // Resume
        check(!game.pauseOpen && !game.uiPaused && !Audio_SfxPaused(), "Escape on Desktop closes PDA and resumes");

        // Shortcut M opens Map directly
        check(game.key(SDL_SCANCODE_M) && game.pauseOpen && game.pda.app() == PdaApp::Map,
              "M key opens the PDA directly to the Map app");
        game.renderPause(1280, 720);
        game.key(SDL_SCANCODE_RETURN);   // sets waypoint
        check(game.gps.active(), "Enter on Map sets a GPS destination");
        game.key(SDL_SCANCODE_C);        // clears waypoint
        check(!game.gps.active(), "C on Map clears the GPS destination");
        game.key(SDL_SCANCODE_M);        // closes Map/PDA
        check(!game.pauseOpen, "M on Map closes the PDA");

        check(glGetError() == GL_NO_ERROR, "all PDA views render with zero OpenGL errors");
        game.shutdown();
        std::filesystem::remove_all(dir);
    }
};

int main() {
    SDL_setenv("CTW_HEADLESS", "1", 1);
    SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    if (!Host_Init("PDA regression", 1280, 720)) {
        std::fprintf(stderr, "SKIP: no OpenGL test context: %s\n", SDL_GetError());
        Host_Shutdown();
        return 77;
    }
    check(Audio_Init(), "dummy audio opens");
    PdaTestAccess::run();
    Audio_Shutdown();
    Host_Shutdown();
    return failures ? 1 : 0;
}
