// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "pda.h"
#include "game.h"
#include "hud.h"
#include "plugins.h"
#include "radar.h"
#include "sound.h"
#include "audio/audio.h"
#include "gfx/assets.h"
#include "os/datafile.h"
#include "os/gamefs.h"
#include "os/os.h"
#include "os/pak.h"
#include "text/gxt.h"
#include <SDL.h>
#include <glad/gl.h>
#include <stb_image.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

std::string utf16ToUtf8(const std::u16string& s) {
    std::string out;
    for (char16_t c : s) {
        if (!c) continue;
        if (c == 0xFFFF || c == 0xFEFF) continue;
        if (c >= 0xFE00 && c <= 0xFEFF) continue;
        if (c == '\n') { out += ' '; continue; }
        if (c < 128) out += (char)c;
        else if (c < 2048) {
            out += (char)(0xC0 | (c >> 6));
            out += (char)(0x80 | (c & 63));
        } else {
            out += (char)(0xE0 | (c >> 12));
            out += (char)(0x80 | ((c >> 6) & 63));
            out += (char)(0x80 | (c & 63));
        }
    }
    return out;
}

std::string gxtString(const GxtFile& gxt, int id, const char* fallback) {
    if (id < 0 || (size_t)id >= gxt.count()) return fallback;
    std::string s = utf16ToUtf8(gxt.get((size_t)id));
    return s.empty() ? std::string(fallback) : s;
}

bool useBitmapFont() { return Hud_TextWidth("M", 1.f) > 0.f; }

void pdaDrawText(float x, float y, float scale, uint32_t rgba, const std::string& s) {
    if (s.empty()) return;
    if (useBitmapFont()) {
        Hud_Text(x, y, scale, rgba, s);
    } else {
        Hud_UiText(x, y, 12.f * scale, 0.02f, 0, rgba, s.c_str());
    }
}

float pdaTextWidth(float scale, const std::string& s) {
    if (s.empty()) return 0.f;
    if (useBitmapFont()) return Hud_TextWidth(s, scale);
    return Hud_UiTextWidth(12.f * scale, 0.02f, 0, s.c_str());
}

void drawShadowedText(float x, float y, float scale, uint32_t rgba, const std::string& s) {
    const uint32_t a = rgba & 0xFFu;
    pdaDrawText(x + 1.f, y + 1.f, scale, a, s);
    pdaDrawText(x, y, scale, rgba, s);
}

void drawFittedText(float x, float y, float maxW, float scale, uint32_t col,
                    const std::string& text, bool shadow = false, bool centered = false) {
    if (text.empty() || maxW <= 0.f) return;
    const float w = pdaTextWidth(scale, text);
    const float s = (w > maxW && w > 0.f) ? scale * (maxW / w) : scale;
    const float dw = w > 0.f ? w * (s / scale) : 0.f;
    const float dx = centered ? x + std::max(0.f, (maxW - dw) * 0.5f) : x;
    if (shadow) drawShadowedText(dx, y, s, col, text);
    else pdaDrawText(dx, y, s, col, text);
}

uint32_t readCodeU32(const SaveGame& sg, int offset) {
    uint32_t v = 0;
    std::memcpy(&v, sg.codeSection() + offset, sizeof v);
    return v;
}

void writeCodeU32(SaveGame& sg, int offset, uint32_t v) {
    std::memcpy(sg.codeSection() + offset, &v, sizeof v);
}

int readSfxLevel(const Game& g) { return (int)((readCodeU32(g.saveGame, 0xC) >> 3) & 0xFu); }
void writeSfxLevel(Game& g, int v) {
    v = std::clamp(v, 0, 10);
    uint32_t w = readCodeU32(g.saveGame, 0xC);
    w = (w & ~(0xFu << 3)) | ((uint32_t)v << 3);
    writeCodeU32(g.saveGame, 0xC, w);
    Audio_SetSfxVolume(v / 10.f);
}

int readThemeIndex(const Game& g) { return (int)(readCodeU32(g.saveGame, 0x190) % 4u); }
void writeThemeIndex(Game& g, int t) { writeCodeU32(g.saveGame, 0x190, (uint32_t)((t % 4 + 4) % 4)); }

bool readGpsMarkers(const Game& g) { return (readCodeU32(g.saveGame, 0xC) >> 24 & 1u) != 0; }
void writeGpsMarkers(Game& g, bool on) {
    uint32_t w = readCodeU32(g.saveGame, 0xC);
    w = (w & ~(1u << 24)) | (on ? (1u << 24) : 0u);
    writeCodeU32(g.saveGame, 0xC, w);
}

bool readAutoSave(const Game& g) { return g.saveGame.autoSaveEnabled(); }
void writeAutoSave(Game& g, bool on) {
    uint8_t b = g.saveGame.codeSection()[0xF];
    b = (uint8_t)((b & ~4u) | (on ? 4u : 0u));
    g.saveGame.codeSection()[0xF] = b;
}

const char* themeName(int t) {
    static const char* const kNames[4] = {"Badger", "Sprunk", "Tw@t", "Laptop"};
    return kNames[(t % 4 + 4) % 4];
}

uint32_t themeBackdropColour(int t) {
    switch ((t % 4 + 4) % 4) {
    case 0: return 0x1C141CFFu;   // Badger
    case 1: return 0x0C2214FFu;   // Sprunk
    case 2: return 0x26101EFFu;   // Tw@t
    default: return 0x101C2BFFu;  // Laptop
    }
}

std::string formatMinutes(uint32_t totalMinutes) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%uh %02um", totalMinutes / 60u, totalMinutes % 60u);
    return buf;
}

std::string formatMeters(int32_t fixedDist) {
    const double meters = std::max(0.0, (double)fixedDist / 16.0);
    char buf[32];
    if (meters >= 1000.0) std::snprintf(buf, sizeof buf, "%.2f km", meters / 1000.0);
    else std::snprintf(buf, sizeof buf, "%d m", (int)std::lround(meters));
    return buf;
}

std::string slotSummary(Game& g, int slot) {
    uint8_t h[0x44]{};
    if (!g.saveGame.slotHeader(slot, h)) return "Empty Slot";
    int32_t year = 0, month = 0, day = 0, hour = 0, minute = 0;
    std::memcpy(&year, h + 0x28, 4);
    std::memcpy(&month, h + 0x2C, 4);
    std::memcpy(&day, h + 0x30, 4);
    std::memcpy(&hour, h + 0x34, 4);
    std::memcpy(&minute, h + 0x38, 4);
    char buf[64];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02d %02d:%02d", year, month, day, hour, minute);
    return buf;
}

void drawTexturedQuad(unsigned tex, float x, float y, float w, float h,
                      float u0 = 0.f, float v0 = 0.f, float u1 = 1.f, float v1 = 1.f,
                      uint32_t tint = 0xFFFFFFFFu, float alpha = 1.f) {
    if (!tex) return;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex);
    glColor4f((tint >> 24) / 255.f, (tint >> 16 & 0xFF) / 255.f, (tint >> 8 & 0xFF) / 255.f,
              (tint & 0xFF) / 255.f * alpha);
    glBegin(GL_QUADS);
    glTexCoord2f(u0, v0); glVertex2f(x, y);
    glTexCoord2f(u1, v0); glVertex2f(x + w, y);
    glTexCoord2f(u1, v1); glVertex2f(x + w, y + h);
    glTexCoord2f(u0, v1); glVertex2f(x, y + h);
    glEnd();
    glDisable(GL_TEXTURE_2D);
    glColor4f(1, 1, 1, 1);
}

void drawLine2d(float x0, float y0, float x1, float y1, float width, uint32_t rgba) {
    glColor4ub((GLubyte)(rgba >> 24), (GLubyte)(rgba >> 16), (GLubyte)(rgba >> 8), (GLubyte)rgba);
    glLineWidth(width);
    glBegin(GL_LINES);
    glVertex2f(x0, y0);
    glVertex2f(x1, y1);
    glEnd();
    glLineWidth(1.f);
    glColor4f(1, 1, 1, 1);
}

}   // namespace

void PdaMenu::SpriteTex::clear() {
    if (owned && texture) glDeleteTextures(1, &texture);
    texture = 0;
    w = h = 0;
    owned = true;
    set = SpriteSet{};
}

bool PdaMenu::loadSheet(const std::string& dataDir, const char* binName, const char* pngName, SpriteTex& out) {
    out.clear();
    GameFs fs;
    std::vector<uint8_t> defs, png;
    if (!fs.open(dataDir) || !fs.read(binName, defs) || !out.set.parse(defs) ||
        !Data_ReadAll(dataDir + "/" + pngName, png)) return false;
    int channels = 0;
    unsigned char* pixels = stbi_load_from_memory(png.data(), (int)png.size(), &out.w, &out.h, &channels, 4);
    if (!pixels) return false;
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, out.w, out.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    stbi_image_free(pixels);
    out.texture = tex;
    out.owned = true;
    return true;
}

void PdaMenu::resolveLabels(const std::string& dataDir) {
    GxtFile mainGxt, pdaGxt;
    if (mainGxt.load(dataDir + "/e_main.gxt")) {
        headingMap_ = gxtString(mainGxt, 0x49, "GPS");
        headingGame_ = gxtString(mainGxt, 0x42, "Save / Load");
        headingSettings_ = gxtString(mainGxt, 0x4A, "Settings");
        headingMusic_ = gxtString(mainGxt, 0x3F, "Music Player");
        headingStats_ = gxtString(mainGxt, 0x43, "Stats");
        headingBrief_ = gxtString(mainGxt, 0x40, "Brief");
        headingTrade_ = gxtString(mainGxt, 0x44, "Trade Info");
        headingEmail_ = gxtString(mainGxt, 0x46, "Email");
        headingAmmo_ = gxtString(mainGxt, 0x04, "Ammu-Nation");
    }
    if (pdaGxt.load(dataDir + "/e_pda.gxt")) {
        headingDesktop_ = gxtString(pdaGxt, 0x8A, "PDA");
    }
}

bool PdaMenu::init(const std::string& dataDir, const GameplayHud& hud) {
    shutdown();
    std::vector<uint8_t> gameDir, bgDir;
    if (Assets_Pak().read(0, gameDir) && gameDir.size() >= 56) {
        uint16_t dirId = 0;
        std::memcpy(&dirId, gameDir.data() + 26 * 2, 2);
        if (Assets_Pak().read(dirId, bgDir) && bgDir.size() >= 200) {
            auto readBg = [&](size_t idx) -> int {
                if (idx * 2 + 2 > bgDir.size()) return -1;
                uint16_t id = 0;
                std::memcpy(&id, bgDir.data() + idx * 2, 2);
                return id == 0xFFFF ? -1 : (int)id;
            };
            // Desktop phone surround texture from gGameDir[26] offset 0x20 (index 16)
            surroundTexId_ = readBg(16);
            // Theme wallpapers: Badger (0x59), Sprunk (0x5A), Tw@t (0x5C), Laptop (0x54)
            themeTexIds_[0] = readBg(0x59);
            themeTexIds_[1] = readBg(0x5A);
            themeTexIds_[2] = readBg(0x5C);
            themeTexIds_[3] = readBg(0x54);
        }
    }
    const bool iconsOk = loadSheet(dataDir, "SS_Icons.bin", "ss_icons.png", icons_);
    loadSheet(dataDir, "SS_PdaSprites.bin", "ss_pdasprites.png", pdaSprites_);
    if (hud.alwaysLoadedTexture() && hud.alwaysLoadedWidth() > 0 && hud.alwaysLoadedHeight() > 0) {
        alwaysLoaded_.set = hud.alwaysLoaded();
        alwaysLoaded_.texture = hud.alwaysLoadedTexture();
        alwaysLoaded_.w = hud.alwaysLoadedWidth();
        alwaysLoaded_.h = hud.alwaysLoadedHeight();
        alwaysLoaded_.owned = false;
    }
    resolveLabels(dataDir);
    ready_ = iconsOk || surroundTexId_ >= 0;
    return ready_;
}

void PdaMenu::shutdown() {
    open_ = false;
    ready_ = false;
    surroundTexId_ = -1;
    for (int& id : themeTexIds_) id = -1;
    icons_.clear();
    pdaSprites_.clear();
    alwaysLoaded_.clear();
    statusMessage_.clear();
    noticeTitle_.clear();
    noticeBody_.clear();
}

void PdaMenu::open(Game& game, PdaApp app) {
    open_ = true;
    openedAt_ = OS_TimeAccurate();
    app_ = app;
    selected_ = 0;
    scroll_ = 0;
    confirmSlot_ = -1;
    confirmAction_ = false;
    mapDragging_ = mapMoved_ = false;
    statusMessage_.clear();
    if (app == PdaApp::Map) RadarMap::worldToMap(game.player.pos, mapCenterX_, mapCenterY_);
}

void PdaMenu::close() {
    open_ = false;
    mapDragging_ = false;
    confirmSlot_ = -1;
    confirmAction_ = false;
    statusMessage_.clear();
}

void PdaMenu::screenTransform(int width, int height, float& ox, float& oy, float& scale) {
    // Fit the 480x320 PDA LCD screen inside a comfortable surround margin.
    scale = std::min((float)width / 760.f, (float)height / 480.f);
    ox = ((float)width - kLogicalW * scale) * 0.5f;
    oy = ((float)height - kLogicalH * scale) * 0.5f;
}

void PdaMenu::drawSheetSprite(const SpriteTex& sheet, int index, float x, float y, float w, float h,
                              float alpha, uint32_t tint) {
    const SpriteDef* d = sheet.def(index);
    if (!d || !sheet.texture || sheet.w <= 0 || sheet.h <= 0 || !d->w || !d->h) return;
    const float u0 = d->x * 2.f / sheet.w, v0 = d->y * 2.f / sheet.h;
    const float u1 = (d->x + d->w) * 2.f / sheet.w, v1 = (d->y + d->h) * 2.f / sheet.h;
    const float dw = w > 0.f ? w : (float)d->w;
    const float dh = h > 0.f ? h : (float)d->h;
    drawTexturedQuad(sheet.texture, x, y, dw, dh, u0, v0, u1, v1, tint, alpha);
}

std::vector<PdaMenu::DesktopItem> PdaMenu::buildDesktopItems(const Game& game) const {
    std::vector<DesktopItem> items;
    const bool canRadio = !game.player.dead && game.playerCar >= 0 && game.playerCar < (int)game.cars.size() &&
                          !game.cars[game.playerCar].isBike() && !game.cars[game.playerCar].dead();
    items.push_back({headingMap_, 0x0B, -1, PdaApp::Map, {}, false});
    items.push_back({headingGame_, 0x13, -1, PdaApp::GameMenu, {}, false});
    items.push_back({headingSettings_, 0x03, -1, PdaApp::Settings, {}, false});
    items.push_back({headingMusic_, 0x11, -1, PdaApp::InfoNotice,
                     canRadio ? std::string() : std::string("Get inside a car with a radio to use Music Player."), !canRadio});
    items.push_back({headingStats_, 0x12, -1, PdaApp::Stats, {}, false});
    items.push_back({headingBrief_, 0x07, -1, PdaApp::Brief, {}, false});

    // Surface all visible mod/plugin pause buttons (e.g. MULTIPLAYER) right inside the PDA home screen.
    const auto& buttons = Plugins_PauseButtons();
    for (int i = 0; i < (int)buttons.size(); ++i) {
        if (!buttons[(size_t)i].visible) continue;
        items.push_back({buttons[(size_t)i].label, 0x0F, i, PdaApp::Desktop, {}, false});
    }

    items.push_back({headingTrade_, 0x14, -1, PdaApp::InfoNotice,
                     "Street drug trading app unlocks once progression is ported.", false});
    items.push_back({headingEmail_, 0x0A, -1, PdaApp::InfoNotice,
                     "No unread PDA messages.", false});
    items.push_back({headingAmmo_, 0x05, -1, PdaApp::InfoNotice,
                     "Ammu-Nation online ordering unlocks later in the campaign.", false});
    return items;
}

void PdaMenu::switchApp(Game& game, PdaApp next) {
    app_ = next;
    selected_ = 0;
    scroll_ = 0;
    confirmSlot_ = -1;
    confirmAction_ = false;
    statusMessage_.clear();
    if (next == PdaApp::Map) {
        RadarMap::worldToMap(game.player.pos, mapCenterX_, mapCenterY_);
        mapDragging_ = mapMoved_ = false;
    }
    TheSound().playHud(326, 127);
}

void PdaMenu::activateDesktopItem(Game& game, int index) {
    const auto items = buildDesktopItems(game);
    if (index < 0 || index >= (int)items.size()) return;
    const DesktopItem& item = items[(size_t)index];
    if (item.pauseButtonIndex >= 0) {
        const auto& buttons = Plugins_PauseButtons();
        if (item.pauseButtonIndex < (int)buttons.size()) {
            const PauseButton b = buttons[(size_t)item.pauseButtonIndex];
            TheSound().playHud(326, 127);
            game.setPause(false);
            b.fn(b.user);
        }
        return;
    }
    if (item.label == headingMusic_ && !item.disabled) {
        TheSound().playHud(326, 127);
        game.setPause(false);
        game.radio.openApp(true, game);
        return;
    }
    if (item.target == PdaApp::InfoNotice) {
        noticeTitle_ = item.label;
        noticeBody_ = item.notice;
    }
    switchApp(game, item.target);
}

bool PdaMenu::key(Game& game, int k) {
    if (!open_) return false;
    const auto playTick = [] { TheSound().playHud(326, 64); };
    if (k == SDL_SCANCODE_ESCAPE) {
        if (app_ == PdaApp::Desktop) {
            TheSound().playHud(326, 127);
            game.setPause(false);
        } else if (app_ == PdaApp::SaveLoad) {
            switchApp(game, PdaApp::GameMenu);
        } else {
            switchApp(game, PdaApp::Desktop);
        }
        return true;
    }
    if (k == SDL_SCANCODE_BACKSPACE && app_ != PdaApp::Map) {
        if (app_ == PdaApp::Desktop) {
            TheSound().playHud(326, 127);
            game.setPause(false);
        } else if (app_ == PdaApp::SaveLoad) {
            switchApp(game, PdaApp::GameMenu);
        } else {
            switchApp(game, PdaApp::Desktop);
        }
        return true;
    }

    switch (app_) {
    case PdaApp::Desktop: {
        const auto items = buildDesktopItems(game);
        const int n = (int)items.size();
        if (!n) return true;
        if (k == SDL_SCANCODE_LEFT || k == SDL_SCANCODE_A) { selected_ = (selected_ - 1 + n) % n; playTick(); }
        else if (k == SDL_SCANCODE_RIGHT || k == SDL_SCANCODE_D) { selected_ = (selected_ + 1) % n; playTick(); }
        else if (k == SDL_SCANCODE_UP || k == SDL_SCANCODE_W) { selected_ = (selected_ - 4 + n * 4) % n; playTick(); }
        else if (k == SDL_SCANCODE_DOWN || k == SDL_SCANCODE_S) { selected_ = (selected_ + 4) % n; playTick(); }
        else if (k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_SPACE) activateDesktopItem(game, selected_);
        const int row = selected_ / 4;
        if (row < scroll_) scroll_ = row;
        else if (row >= scroll_ + 2) scroll_ = row - 1;
        return true;
    }
    case PdaApp::Map: {
        const float step = 28.f / std::max(0.15f, mapZoom_);
        if (k == SDL_SCANCODE_M) { TheSound().playHud(326, 127); game.setPause(false); return true; }
        if (k == SDL_SCANCODE_LEFT || k == SDL_SCANCODE_A) mapCenterX_ -= step;
        else if (k == SDL_SCANCODE_RIGHT || k == SDL_SCANCODE_D) mapCenterX_ += step;
        else if (k == SDL_SCANCODE_UP || k == SDL_SCANCODE_W) mapCenterY_ -= step;
        else if (k == SDL_SCANCODE_DOWN || k == SDL_SCANCODE_S) mapCenterY_ += step;
        else if (k == SDL_SCANCODE_EQUALS || k == SDL_SCANCODE_KP_PLUS || k == SDL_SCANCODE_E)
            mapZoom_ = std::min(1.6f, mapZoom_ * 1.25f);
        else if (k == SDL_SCANCODE_MINUS || k == SDL_SCANCODE_KP_MINUS || k == SDL_SCANCODE_Q)
            mapZoom_ = std::max(0.15f, mapZoom_ / 1.25f);
        else if (k == SDL_SCANCODE_C || k == SDL_SCANCODE_BACKSPACE) {
            game.gps.clearPlayerDestination();
            statusMessage_ = "GPS waypoint cleared.";
            playTick();
        } else if (k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_SPACE) {
            const int32_t dest[3] = {
                (int32_t)std::lround((mapCenterX_ * 4096.f / 1638.f - 3540.f) * 4096.f),
                (int32_t)std::lround((2520.f - mapCenterY_ * 4096.f / 1638.f) * 4096.f), 0};
            game.gps.setPlayerDestination(game, dest);
            statusMessage_ = "GPS waypoint set.";
            TheSound().playHud(326, 127);
        }
        return true;
    }
    case PdaApp::GameMenu: {
        constexpr int kCount = 7;
        if (k == SDL_SCANCODE_UP || k == SDL_SCANCODE_W) { selected_ = (selected_ - 1 + kCount) % kCount; confirmAction_ = false; playTick(); }
        else if (k == SDL_SCANCODE_DOWN || k == SDL_SCANCODE_S) { selected_ = (selected_ + 1) % kCount; confirmAction_ = false; playTick(); }
        else if (k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_SPACE) {
            if (selected_ == 0) { saveMode_ = SaveMode::Save; switchApp(game, PdaApp::SaveLoad); }
            else if (selected_ == 1) { saveMode_ = SaveMode::Load; switchApp(game, PdaApp::SaveLoad); }
            else if (selected_ == 2) { saveMode_ = SaveMode::Delete; switchApp(game, PdaApp::SaveLoad); }
            else if (selected_ == 3) {
                if (!confirmAction_) { confirmAction_ = true; statusMessage_ = "Press again to start a New Game."; playTick(); }
                else {
                    TheSound().playHud(326, 127);
                    game.saveGame.clearCurrentSaveData(game, true);
                    game.mission.reset();
                    game.stopSequence();
                    game.setPause(false);
                    game.startMission("kena01");
                }
            } else if (selected_ == 4) { switchApp(game, PdaApp::Settings); }
            else if (selected_ == 5) { TheSound().playHud(326, 127); game.setPause(false); }
            else if (selected_ == 6) {
                if (!confirmAction_) { confirmAction_ = true; statusMessage_ = "Press again to Quit to Desktop."; playTick(); }
                else { game.quitRequested = true; game.setPause(false); }
            }
        }
        return true;
    }
    case PdaApp::SaveLoad: {
        constexpr int kCount = 2;
        if (k == SDL_SCANCODE_UP || k == SDL_SCANCODE_DOWN || k == SDL_SCANCODE_W || k == SDL_SCANCODE_S) {
            selected_ = (selected_ + 1) % kCount;
            confirmSlot_ = -1;
            playTick();
        } else if (k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_SPACE) {
            const int slot = selected_;
            if (saveMode_ == SaveMode::Save) {
                if (game.saveGame.saveCurrent(game, slot, true, false)) {
                    statusMessage_ = "Saved to Slot " + std::to_string(slot + 1) + ".";
                    TheSound().playHud(326, 127);
                } else {
                    statusMessage_ = "Failed to save to Slot " + std::to_string(slot + 1) + ".";
                }
            } else if (saveMode_ == SaveMode::Load) {
                uint8_t h[0x44]{};
                if (!game.saveGame.slotHeader(slot, h)) {
                    statusMessage_ = "Slot " + std::to_string(slot + 1) + " is empty.";
                } else if (game.saveGame.load(game, slot)) {
                    game.saveGame.loadComplete();
                    Audio_SetSfxVolume(readSfxLevel(game) / 10.f);
                    TheSound().playHud(326, 127);
                    game.setPause(false);
                }
            } else {
                uint8_t h[0x44]{};
                if (!game.saveGame.slotHeader(slot, h)) {
                    statusMessage_ = "Slot " + std::to_string(slot + 1) + " is already empty.";
                } else if (confirmSlot_ != slot) {
                    confirmSlot_ = slot;
                    statusMessage_ = "Press again to delete Slot " + std::to_string(slot + 1) + ".";
                    playTick();
                } else {
                    game.saveGame.deleteSlot(slot);
                    confirmSlot_ = -1;
                    statusMessage_ = "Deleted Slot " + std::to_string(slot + 1) + ".";
                    TheSound().playHud(326, 127);
                }
            }
        }
        return true;
    }
    case PdaApp::Settings: {
        constexpr int kCount = 8;
        if (k == SDL_SCANCODE_UP || k == SDL_SCANCODE_W) { selected_ = (selected_ - 1 + kCount) % kCount; playTick(); }
        else if (k == SDL_SCANCODE_DOWN || k == SDL_SCANCODE_S) { selected_ = (selected_ + 1) % kCount; playTick(); }
        else if (k == SDL_SCANCODE_LEFT || k == SDL_SCANCODE_A ||
                 k == SDL_SCANCODE_RIGHT || k == SDL_SCANCODE_D ||
                 k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_SPACE) {
            const int dir = (k == SDL_SCANCODE_LEFT || k == SDL_SCANCODE_A) ? -1 : 1;
            if (selected_ == 0) Host_ToggleFullscreen();
            else if (selected_ == 1) writeThemeIndex(game, readThemeIndex(game) + dir);
            else if (selected_ == 2) writeSfxLevel(game, readSfxLevel(game) + dir);
            else if (selected_ == 3) game.radio.setVolume(std::clamp(game.radio.volumeLevel() + dir, 0, 10));
            else if (selected_ == 4) game.gameplayHud.setRotation(!game.gameplayHud.rotation());
            else if (selected_ == 5) writeGpsMarkers(game, !readGpsMarkers(game));
            else if (selected_ == 6) writeAutoSave(game, !readAutoSave(game));
            else if (selected_ == 7) {
                static constexpr float kDists[3] = {120.f, 240.f, 360.f};
                int cur = game.renderDistance > 300.f ? 2 : (game.renderDistance > 180.f ? 1 : 0);
                cur = (cur + dir + 3) % 3;
                game.setRenderDistance(kDists[cur]);
            }
            playTick();
        }
        if (selected_ < scroll_) scroll_ = selected_;
        else if (selected_ >= scroll_ + 6) scroll_ = selected_ - 5;
        return true;
    }
    case PdaApp::Stats: {
        if (k == SDL_SCANCODE_LEFT || k == SDL_SCANCODE_A) { statsTab_ = (statsTab_ + 3) % 4; playTick(); }
        else if (k == SDL_SCANCODE_RIGHT || k == SDL_SCANCODE_D) { statsTab_ = (statsTab_ + 1) % 4; playTick(); }
        return true;
    }
    case PdaApp::Brief: {
        const int maxScroll = std::max(0, (int)game.hudText.briefHistory().size() - 5);
        if (k == SDL_SCANCODE_UP || k == SDL_SCANCODE_W) scroll_ = std::max(0, scroll_ - 1);
        else if (k == SDL_SCANCODE_DOWN || k == SDL_SCANCODE_S) scroll_ = std::min(maxScroll, scroll_ + 1);
        return true;
    }
    case PdaApp::InfoNotice:
        if (k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_SPACE) switchApp(game, PdaApp::Desktop);
        return true;
    }
    return true;
}

void PdaMenu::handlePointer(Game& game, float lx, float ly, bool outOfBezel, bool leftClick, bool leftDown,
                            bool rightClick, int wheel, const GameplayHud& /*hud*/) {
    if (OS_TimeAccurate() < openedAt_ + 0.15) {
        mapDragging_ = false;
        return;
    }
    if (leftClick && outOfBezel) {
        TheSound().playHud(326, 127);
        game.setPause(false);
        return;
    }
    // Back button in the top-left of the PDA screen (x 6..84, y 4..32)
    if (leftClick && lx >= 4.f && lx <= 88.f && ly >= 2.f && ly <= 34.f) {
        key(game, SDL_SCANCODE_ESCAPE);
        return;
    }

    if (app_ == PdaApp::Desktop) {
        const auto items = buildDesktopItems(game);
        if (wheel != 0) {
            const int maxRow = std::max(0, ((int)items.size() + 3) / 4 - 2);
            scroll_ = std::clamp(scroll_ - wheel, 0, maxRow);
        }
        for (int idx = scroll_ * 4; idx < (int)items.size() && idx < (scroll_ + 2) * 4; ++idx) {
            const int vis = idx - scroll_ * 4;
            const int col = vis % 4, row = vis / 4;
            const float x = 22.f + col * 112.f, y = 48.f + row * 114.f;
            if (lx >= x && lx < x + 100.f && ly >= y && ly < y + 102.f) {
                selected_ = idx;
                if (leftClick) { activateDesktopItem(game, idx); return; }
            }
        }
        return;
    }

    if (app_ == PdaApp::Map) {
        if (lx >= 0.f && lx <= kLogicalW && ly >= 36.f && ly <= kLogicalH - 22.f) {
            if (wheel != 0) {
                mapZoom_ = std::clamp(mapZoom_ * (wheel > 0 ? 1.2f : 1.f / 1.2f), 0.15f, 1.6f);
            }
            if (rightClick) {
                game.gps.clearPlayerDestination();
                statusMessage_ = "GPS waypoint cleared.";
                TheSound().playHud(326, 64);
                return;
            }
            if (leftDown) {
                if (!mapDragging_) {
                    mapDragging_ = true;
                    mapMoved_ = false;
                    dragStartX_ = dragLastX_ = lx;
                    dragStartY_ = dragLastY_ = ly;
                } else {
                    const float dx = lx - dragLastX_, dy = ly - dragLastY_;
                    if (std::hypot(lx - dragStartX_, ly - dragStartY_) > 4.f) mapMoved_ = true;
                    mapCenterX_ -= dx / mapZoom_;
                    mapCenterY_ -= dy / mapZoom_;
                    dragLastX_ = lx;
                    dragLastY_ = ly;
                }
            } else {
                if (mapDragging_ && !mapMoved_) {
                    const float mx = mapCenterX_ + (lx - kLogicalW * 0.5f) / mapZoom_;
                    const float my = mapCenterY_ + (ly - 170.f) / mapZoom_;
                    const int32_t dest[3] = {
                        (int32_t)std::lround((mx * 4096.f / 1638.f - 3540.f) * 4096.f),
                        (int32_t)std::lround((2520.f - my * 4096.f / 1638.f) * 4096.f), 0};
                    game.gps.setPlayerDestination(game, dest);
                    statusMessage_ = "GPS waypoint set.";
                    TheSound().playHud(326, 127);
                }
                mapDragging_ = false;
            }
            if (leftClick && !mapDragging_) {
                const float mx = mapCenterX_ + (lx - kLogicalW * 0.5f) / mapZoom_;
                const float my = mapCenterY_ + (ly - 170.f) / mapZoom_;
                const int32_t dest[3] = {
                    (int32_t)std::lround((mx * 4096.f / 1638.f - 3540.f) * 4096.f),
                    (int32_t)std::lround((2520.f - my * 4096.f / 1638.f) * 4096.f), 0};
                game.gps.setPlayerDestination(game, dest);
                statusMessage_ = "GPS waypoint set.";
                TheSound().playHud(326, 127);
            }
        } else if (!leftDown) {
            mapDragging_ = false;
        }
        return;
    }

    if (app_ == PdaApp::GameMenu) {
        for (int i = 0; i < 7; ++i) {
            const float ry = 46.f + i * 34.f;
            if (lx >= 28.f && lx <= kLogicalW - 28.f && ly >= ry && ly < ry + 28.f) {
                selected_ = i;
                if (leftClick) { key(game, SDL_SCANCODE_RETURN); return; }
            }
        }
        return;
    }

    if (app_ == PdaApp::SaveLoad) {
        for (int i = 0; i < 2; ++i) {
            const float ry = 70.f + i * 74.f;
            if (lx >= 28.f && lx <= kLogicalW - 28.f && ly >= ry && ly < ry + 62.f) {
                selected_ = i;
                if (leftClick) { key(game, SDL_SCANCODE_RETURN); return; }
            }
        }
        return;
    }

    if (app_ == PdaApp::Settings) {
        if (wheel != 0) scroll_ = std::clamp(scroll_ - wheel, 0, 2);
        for (int vis = 0; vis < 6; ++vis) {
            const int i = scroll_ + vis;
            if (i >= 8) break;
            const float ry = 48.f + vis * 38.f;
            if (lx >= 20.f && lx <= kLogicalW - 20.f && ly >= ry && ly < ry + 32.f) {
                selected_ = i;
                if (leftClick) {
                    key(game, lx < 320.f ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RIGHT);
                    return;
                }
            }
        }
        return;
    }

    if (app_ == PdaApp::Stats) {
        for (int t = 0; t < 4; ++t) {
            const float tx = 14.f + t * 114.f;
            if (lx >= tx && lx < tx + 110.f && ly >= 40.f && ly < 64.f && leftClick) {
                statsTab_ = t;
                TheSound().playHud(326, 64);
                return;
            }
        }
        return;
    }

    if (app_ == PdaApp::Brief && wheel != 0) {
        const int maxScroll = std::max(0, (int)game.hudText.briefHistory().size() - 5);
        scroll_ = std::clamp(scroll_ - wheel, 0, maxScroll);
        return;
    }

    if (app_ == PdaApp::InfoNotice && leftClick) {
        switchApp(game, PdaApp::Desktop);
    }
}

void PdaMenu::renderChrome(Game& game, float ox, float oy, float scale) const {
    const int theme = readThemeIndex(game);
    Hud_Rect(0, 0, (float)kLogicalW, (float)kLogicalH, themeBackdropColour(theme));
    const int bgId = themeTexIds_[theme];
    const unsigned bgTex = bgId >= 0 ? Assets_Texture(bgId) : 0;
    if (bgTex) drawTexturedQuad(bgTex, 0.f, 0.f, (float)kLogicalW, (float)kLogicalH, 0.f, 0.f, 1.f, 1.f);

    // Top heading bar
    Hud_Rect(0.f, 0.f, (float)kLogicalW, 36.f, 0x0A0E14CCu);
    if (pdaSprites_.def(13)) {
        drawSheetSprite(pdaSprites_, 13, 0.f, 0.f, (float)kLogicalW, 36.f, 0.85f);
        Hud_Rect(0.f, 0.f, (float)kLogicalW, 35.f, 0x0A0E1499u);
    }
    Hud_Rect(0.f, 35.f, (float)kLogicalW, 2.f, 0xF2C230D0u);

    // Back / Home button on top-left
    if (alwaysLoaded_.def(96)) {
        drawSheetSprite(alwaysLoaded_, 96, 8.f, 5.f, 26.f, 26.f);
        pdaDrawText(38.f, 7.f, 1.0f, 0xFFFFFFFFu, app_ == PdaApp::Desktop ? "CLOSE" : "BACK");
    } else {
        Hud_Rect(8.f, 6.f, 68.f, 24.f, 0x242A34EEu);
        pdaDrawText(16.f, 7.f, 1.0f, 0xF2C230FFu, app_ == PdaApp::Desktop ? "CLOSE" : "BACK");
    }

    std::string title = headingDesktop_;
    if (app_ == PdaApp::Map) title = headingMap_;
    else if (app_ == PdaApp::GameMenu) title = headingGame_;
    else if (app_ == PdaApp::SaveLoad) title = saveMode_ == SaveMode::Save ? "Save Game"
                                            : saveMode_ == SaveMode::Load ? "Load Game" : "Delete Save";
    else if (app_ == PdaApp::Settings) title = headingSettings_;
    else if (app_ == PdaApp::Stats) title = headingStats_;
    else if (app_ == PdaApp::Brief) title = headingBrief_;
    else if (app_ == PdaApp::InfoNotice) title = noticeTitle_;

    const float tw = pdaTextWidth(1.25f, title);
    drawShadowedText((kLogicalW - tw) * 0.5f, 5.f, 1.25f, 0xFFFFFFFFu, title);

    // Clock & Day readout
    static const char* const kDays[7] = {"MON", "TUE", "WED", "THU", "FRI", "SAT", "SUN"};
    const uint32_t t = game.world.timeCycle().time();
    const int hour = (int)(t >> 12) % 24;
    const int minute = (int)(((t & 0xFFFu) * 60u) >> 12);
    const int day = ((game.world.timeCycle().day % 7) + 7) % 7;
    char clockStr[24];
    std::snprintf(clockStr, sizeof clockStr, "%s %02d:%02d", kDays[day], hour, minute);
    const float cw = pdaTextWidth(1.0f, clockStr);
    drawShadowedText(kLogicalW - cw - 10.f, 7.f, 1.0f, 0xF2C230FFu, clockStr);

    (void)ox; (void)oy; (void)scale;
}

void PdaMenu::renderDesktop(const Game& game, float /*lx*/, float /*ly*/) {
    const auto items = buildDesktopItems(game);
    const int end = std::min((int)items.size(), (scroll_ + 2) * 4);
    for (int i = scroll_ * 4; i < end; ++i) {
        const int vis = i - scroll_ * 4;
        const int col = vis % 4, row = vis / 4;
        const float x = 22.f + col * 112.f, y = 48.f + row * 114.f;
        const bool hot = (i == selected_);
        const DesktopItem& item = items[(size_t)i];
        const float alpha = item.disabled ? 0.45f : 1.f;
        Hud_Rect(x, y, 100.f, 102.f, hot ? 0x2F2918E8u : 0x10141AD0u);
        if (hot) {
            Hud_Rect(x, y, 100.f, 2.f, 0xF2C230FFu);
            Hud_Rect(x, y + 100.f, 100.f, 2.f, 0xF2C230FFu);
        }
        // Icon backing (SS_Icons[6], highlight SS_Icons[8]) + Icon sprite
        if (icons_.def(hot ? 8 : 6)) drawSheetSprite(icons_, hot ? 8 : 6, x + 22.f, y + 12.f, 56.f, 56.f, alpha);
        if (icons_.def(item.iconIndex)) drawSheetSprite(icons_, item.iconIndex, x + 26.f, y + 16.f, 48.f, 48.f, alpha);
        else Hud_Rect(x + 30.f, y + 20.f, 40.f, 40.f, hot ? 0xF2C230C0u : 0x507090C0u);

        std::string shortLabel = item.label;
        if (shortLabel.size() > 13) shortLabel.resize(13);
        drawFittedText(x + 4.f, y + 75.f, 92.f, 0.9f,
                       hot ? 0xF2C230FFu : (item.disabled ? 0x909090FFu : 0xFFFFFFFFu), shortLabel, true, true);
    }
    Hud_Rect(0.f, kLogicalH - 22.f, (float)kLogicalW, 22.f, 0x0A0E14DDu);
    drawFittedText(10.f, kLogicalH - 18.f, kLogicalW - 20.f, 0.85f, 0xB8C0CCFFu,
                   "Click/Arrows: Select - Enter: Open - M: Map - F11: Fullscreen");
}

void PdaMenu::renderMap(Game& game, int height, float ox, float oy, float scale, float lx, float ly) {
    const float viewX = 0.f, viewY = 37.f, viewW = (float)kLogicalW, viewH = (float)kLogicalH - 59.f;
    glScissor((GLint)std::floor(ox), (GLint)std::floor((float)height - (oy + (viewY + viewH) * scale)),
              (GLsizei)std::ceil(viewW * scale), (GLsizei)std::ceil(viewH * scale));
    Hud_Rect(viewX, viewY, viewW, viewH, 0x081C24FFu);

    const RadarMap& rm = game.gameplayHud.map();
    const float cy = viewY + viewH * 0.5f, cx = viewW * 0.5f;
    if (rm.columns() > 0 && rm.rows() > 0) {
        const float spanX = viewW / (2.f * mapZoom_), spanY = viewH / (2.f * mapZoom_);
        const int c0 = (int)std::floor((mapCenterX_ - spanX - rm.originX()) / 256.f);
        const int c1 = (int)std::floor((mapCenterX_ + spanX - rm.originX()) / 256.f);
        const int r0 = (int)std::floor((mapCenterY_ - spanY - rm.originY()) / 256.f);
        const int r1 = (int)std::floor((mapCenterY_ + spanY - rm.originY()) / 256.f);
        for (int r = r0; r <= r1; ++r) {
            for (int c = c0; c <= c1; ++c) {
                int id = rm.texture(c, r);
                if (id < 0) id = rm.defaultTexture();
                const unsigned tex = id >= 0 ? Assets_Texture(id) : 0;
                if (!tex) continue;
                const float px = cx + (rm.originX() + c * 256.f - mapCenterX_) * mapZoom_;
                const float py = cy + (rm.originY() + r * 256.f - mapCenterY_) * mapZoom_;
                drawTexturedQuad(tex, px, py, 256.f * mapZoom_, 256.f * mapZoom_);
            }
        }
    }

    auto worldToScreen = [&](const int32_t pos[3], float& sx, float& sy) {
        float mx = 0.f, my = 0.f;
        RadarMap::worldToMap(pos, mx, my);
        sx = cx + (mx - mapCenterX_) * mapZoom_;
        sy = cy + (my - mapCenterY_) * mapZoom_;
    };

    // Garages (Pay 'n' Spray / bomb shops) as cyan squares
    for (int i = 0; i < game.garages.count(); ++i) {
        int32_t p[3]; game.garages.position(i, p);
        float sx, sy; worldToScreen(p, sx, sy);
        if (sx >= -6 && sx <= viewW + 6 && sy >= viewY - 6 && sy <= viewY + viewH + 6)
            Hud_Rect(sx - 3.f, sy - 3.f, 6.f, 6.f, 0x38D6FFFFu);
    }

    // Safehouses as green/amber markers
    for (int i = 0; i < game.safehouses.count(); ++i) {
        int32_t p[3];
        if (!game.safehouses.markerPos(i, p)) continue;
        float sx, sy; worldToScreen(p, sx, sy);
        if (sx >= -6 && sx <= viewW + 6 && sy >= viewY - 6 && sy <= viewY + viewH + 6)
            Hud_Rect(sx - 4.f, sy - 4.f, 8.f, 8.f,
                     game.saveGame.safehouseOwned(i) ? 0x3CE050FFu : 0xD0A030FFu);
    }

    // Active GPS Route polyline + Destination marker
    if (game.gps.active()) {
        std::vector<std::array<int32_t, 3>> pts;
        game.gps.routePoints(game, pts);
        glDisable(GL_TEXTURE_2D);
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            float x0, y0, x1, y1;
            worldToScreen(pts[i].data(), x0, y0);
            worldToScreen(pts[i + 1].data(), x1, y1);
            drawLine2d(x0, y0, x1, y1, 3.f, 0xF2D430FFu);
        }
        float dx, dy; worldToScreen(game.gps.destination(), dx, dy);
        Hud_Rect(dx - 5.f, dy - 5.f, 10.f, 10.f, 0xF23030FFu);
        Hud_Rect(dx - 2.f, dy - 2.f, 4.f, 4.f, 0xFFFFFFFFu);
    }

    // Player marker
    {
        float px, py; worldToScreen(game.player.pos, px, py);
        Hud_Rect(px - 5.f, py - 5.f, 10.f, 10.f, 0xFFFFFFFFu);
        Hud_Rect(px - 3.f, py - 3.f, 6.f, 6.f, 0xF2C230FFu);
    }

    // Crosshair at hovered position
    if (lx >= 0.f && lx <= viewW && ly >= viewY && ly <= viewY + viewH) {
        Hud_Rect(lx - 6.f, ly, 13.f, 1.f, 0xFFFFFF80u);
        Hud_Rect(lx, ly - 6.f, 1.f, 13.f, 0xFFFFFF80u);
    }

    glScissor((GLint)std::floor(ox), (GLint)std::floor((float)height - (oy + kLogicalH * scale)),
              (GLsizei)std::ceil(kLogicalW * scale), (GLsizei)std::ceil(kLogicalH * scale));
    Hud_Rect(0.f, kLogicalH - 22.f, (float)kLogicalW, 22.f, 0x0A0E14DDu);
    const std::string tip = statusMessage_.empty()
                                ? "Click: Set GPS - Right-Click/C: Clear - Drag/Wheel: Pan/Zoom"
                                : statusMessage_;
    drawFittedText(10.f, kLogicalH - 18.f, kLogicalW - 20.f, 0.82f, 0xE6EDF5FFu, tip);
}

void PdaMenu::renderGameMenu(const Game& /*game*/, float /*lx*/, float /*ly*/) {
    static const char* const kLabels[7] = {
        "Save Game", "Load Game", "Delete Save", "New Game", "Settings", "Resume Game", "Quit to Desktop"};
    for (int i = 0; i < 7; ++i) {
        const float y = 46.f + i * 34.f;
        const bool hot = (i == selected_);
        Hud_Rect(28.f, y, kLogicalW - 56.f, 28.f, hot ? 0x3B331CF0u : 0x12161EE0u);
        if (hot) Hud_Rect(28.f, y + 26.f, kLogicalW - 56.f, 2.f, 0xF2C230FFu);
        drawShadowedText(42.f, y + 4.f, 1.15f, hot ? 0xF2C230FFu : 0xFFFFFFFFu, kLabels[i]);
    }
    Hud_Rect(0.f, kLogicalH - 22.f, (float)kLogicalW, 22.f, 0x0A0E14DDu);
    if (!statusMessage_.empty()) drawFittedText(12.f, kLogicalH - 18.f, kLogicalW - 24.f, 0.85f, 0xF2C230FFu, statusMessage_);
}

void PdaMenu::renderSaveLoad(Game& game, float /*lx*/, float /*ly*/) {
    for (int slot = 0; slot < 2; ++slot) {
        const float y = 70.f + slot * 74.f;
        const bool hot = (slot == selected_);
        Hud_Rect(28.f, y, kLogicalW - 56.f, 62.f, hot ? 0x3B331CF0u : 0x12161EE0u);
        if (hot) Hud_Rect(28.f, y + 60.f, kLogicalW - 56.f, 2.f, 0xF2C230FFu);
        drawShadowedText(42.f, y + 10.f, 1.25f, hot ? 0xF2C230FFu : 0xFFFFFFFFu,
                         "Save Slot " + std::to_string(slot + 1));
        pdaDrawText(42.f, y + 36.f, 0.95f, 0xC8D0DCFFu, slotSummary(game, slot));
    }
    Hud_Rect(0.f, kLogicalH - 22.f, (float)kLogicalW, 22.f, 0x0A0E14DDu);
    const std::string tip = statusMessage_.empty() ? "Enter/Click: Confirm - Esc: Back" : statusMessage_;
    drawFittedText(12.f, kLogicalH - 18.f, kLogicalW - 24.f, 0.85f, 0xF2C230FFu, tip);
}

void PdaMenu::renderSettings(const Game& game, float /*lx*/, float /*ly*/) {
    struct Row { std::string name, val; };
    const int renderDist = game.renderDistance > 300.f ? 2 : (game.renderDistance > 180.f ? 1 : 0);
    static const char* const kDistNames[3] = {"Normal", "Far", "Very Far"};
    const Row rows[8] = {
        {"Fullscreen", Host_IsFullscreen() ? "ON" : "OFF"},
        {"PDA Theme", themeName(readThemeIndex(game))},
        {"SFX Volume", std::to_string(readSfxLevel(game)) + " / 10"},
        {"Music Volume", std::to_string(game.radio.volumeLevel()) + " / 10"},
        {"Rotating Radar", game.gameplayHud.rotation() ? "ON" : "OFF"},
        {"GPS Road Markers", readGpsMarkers(game) ? "ON" : "OFF"},
        {"Auto-Save", readAutoSave(game) ? "ON" : "OFF"},
        {"Draw Distance", kDistNames[renderDist]},
    };
    for (int vis = 0; vis < 6; ++vis) {
        const int i = scroll_ + vis;
        if (i >= 8) break;
        const float y = 48.f + vis * 38.f;
        const bool hot = (i == selected_);
        Hud_Rect(20.f, y, kLogicalW - 40.f, 32.f, hot ? 0x3B331CF0u : 0x12161EE0u);
        if (hot) Hud_Rect(20.f, y + 30.f, kLogicalW - 40.f, 2.f, 0xF2C230FFu);
        drawShadowedText(32.f, y + 5.f, 1.1f, hot ? 0xF2C230FFu : 0xFFFFFFFFu, rows[i].name);
        const std::string v = "< " + rows[i].val + " >";
        const float vw = pdaTextWidth(1.1f, v);
        drawShadowedText(kLogicalW - 32.f - vw, y + 5.f, 1.1f, hot ? 0xF2C230FFu : 0xA8C8E8FFu, v);
    }
    Hud_Rect(0.f, kLogicalH - 22.f, (float)kLogicalW, 22.f, 0x0A0E14DDu);
    drawFittedText(10.f, kLogicalH - 18.f, kLogicalW - 20.f, 0.85f, 0xB8C0CCFFu,
                   "Left/Right/Click: Change - F11: Fullscreen - Esc: Back");
}

void PdaMenu::renderStats(const Game& game, float /*lx*/, float /*ly*/) {
    static const char* const kTabs[4] = {"General", "Combat", "Crimes", "Travel"};
    for (int t = 0; t < 4; ++t) {
        const float tx = 14.f + t * 114.f;
        const bool hot = (t == statsTab_);
        Hud_Rect(tx, 40.f, 110.f, 24.f, hot ? 0xF2C230FFu : 0x1A202CE0u);
        pdaDrawText(tx + 12.f, 42.f, 1.0f, hot ? 0x101010FFu : 0xE0E6F0FFu, kTabs[t]);
    }
    const StatsData& sd = game.stats.data();
    const int pct = (game.saveGame.percentageComplete(sd) * 100) >> 12;
    struct KV { std::string k, v; };
    std::vector<KV> rows;
    if (statsTab_ == 0) {
        rows = {
            {"Progress", std::to_string(pct) + "%"},
            {"Cash", "$" + std::to_string(game.money)},
            {"Playing Time", formatMinutes(sd.totalPlayingTime)},
            {"Times Wasted", std::to_string(game.stats.timesWasted())},
            {"Times Busted", std::to_string(game.stats.timesBusted())},
            {"Times Saved", std::to_string(game.stats.timesSaved())},
            {"Lions Found", std::to_string(sd.lionsCollected)},
        };
    } else if (statsTab_ == 1) {
        const int accPct = game.stats.calcAccuracy() >> 12;
        rows = {
            {"People Killed", std::to_string(sd.peopleKilled)},
            {"Gang Kills", std::to_string(sd.gangKills)},
            {"Criminals Killed", std::to_string(sd.criminalsKilled)},
            {"Melee Kills", std::to_string(sd.meleeKills)},
            {"Bullets Fired", std::to_string(sd.bulletsFired)},
            {"Bullets Hit", std::to_string(sd.bulletsThatHit)},
            {"Accuracy", std::to_string(accPct) + "%"},
        };
    } else if (statsTab_ == 2) {
        rows = {
            {"Wanted Stars Gained", std::to_string(sd.wantedStarsAttained)},
            {"Wanted Stars Evaded", std::to_string(sd.wantedStarsEvaded)},
            {"Longest Chase", std::to_string(sd.longestPoliceChase) + " s"},
            {"Longest 6-Star", std::to_string(sd.longestChaseWith6Stars) + " s"},
            {"Vehicles Stolen", std::to_string(sd.vehiclesStolen)},
            {"Vehicles Destroyed", std::to_string(sd.carsAndBikesDestroyed)},
            {"Explosions", std::to_string(game.stats.explosions())},
        };
    } else {
        rows = {
            {"Total Distance", formatMeters(game.stats.calcTotalDistanceTravelled())},
            {"On Foot", formatMeters((int32_t)sd.distance[0])},
            {"By Car", formatMeters((int32_t)sd.distance[2])},
            {"By Bike", formatMeters((int32_t)sd.distance[3])},
            {"Swimming", formatMeters((int32_t)sd.distance[1])},
            {"Longest Drive", std::to_string(sd.longestTimeInVehicle) + " s"},
            {"Spent Pay 'n' Spray", "$" + std::to_string(sd.spentOnPayNSpray)},
        };
    }
    for (int i = 0; i < (int)rows.size() && i < 7; ++i) {
        const float y = 74.f + i * 31.f;
        Hud_Rect(18.f, y, kLogicalW - 36.f, 26.f, 0x10141AD8u);
        pdaDrawText(28.f, y + 4.f, 1.0f, 0xC8D0DCFFu, rows[(size_t)i].k);
        const float vw = pdaTextWidth(1.0f, rows[(size_t)i].v);
        drawShadowedText(kLogicalW - 28.f - vw, y + 4.f, 1.0f, 0xF2C230FFu, rows[(size_t)i].v);
    }
    Hud_Rect(0.f, kLogicalH - 22.f, (float)kLogicalW, 22.f, 0x0A0E14DDu);
    drawFittedText(10.f, kLogicalH - 18.f, kLogicalW - 20.f, 0.85f, 0xB8C0CCFFu,
                   "Left/Right or Click Tab: Switch - Esc: Back");
}

void PdaMenu::renderBrief(const Game& game, float /*lx*/, float /*ly*/) {
    const auto& hist = game.hudText.briefHistory();
    if (hist.empty()) {
        Hud_Rect(24.f, 90.f, kLogicalW - 48.f, 96.f, 0x10141AE0u);
        pdaDrawText(48.f, 130.f, 1.1f, 0xC0C8D4FFu, "No recent mission objectives or messages.");
    } else {
        for (int vis = 0; vis < 5; ++vis) {
            const int i = scroll_ + vis;
            if (i >= (int)hist.size()) break;
            const float y = 44.f + vis * 50.f;
            Hud_Rect(16.f, y, kLogicalW - 32.f, 44.f, 0x10141AE0u);
            std::string line = utf16ToUtf8(hist[(size_t)i]);
            if (line.size() > 60) line.resize(57), line += "...";
            pdaDrawText(24.f, y + 14.f, 0.95f, 0xF0F4FAFFu, line);
        }
    }
    Hud_Rect(0.f, kLogicalH - 22.f, (float)kLogicalW, 22.f, 0x0A0E14DDu);
    drawFittedText(10.f, kLogicalH - 18.f, kLogicalW - 20.f, 0.85f, 0xB8C0CCFFu,
                   "Wheel/Up/Down: Scroll - Esc: Back");
}

void PdaMenu::renderInfoNotice() {
    Hud_Rect(28.f, 84.f, kLogicalW - 56.f, 130.f, 0x10141AE8u);
    Hud_Rect(28.f, 84.f, kLogicalW - 56.f, 3.f, 0xF2C230FFu);
    drawShadowedText(44.f, 102.f, 1.25f, 0xF2C230FFu, noticeTitle_);
    pdaDrawText(44.f, 138.f, 1.0f, 0xE6EDF5FFu, noticeBody_);
    pdaDrawText(44.f, 186.f, 0.9f, 0xA8B0BCFFu, "Click anywhere or press Enter / Esc to return.");
}

void PdaMenu::render(Game& game, int width, int height) {
    if (!open_ || width <= 0 || height <= 0) return;

    float ox = 0.f, oy = 0.f, scale = 1.f;
    screenTransform(width, height, ox, oy, scale);

    // Phone surround bezel geometry relative to the 480x320 LCD cutout at [ox, oy]
    const unsigned bezelTex = surroundTexId_ >= 0 ? Assets_Texture(surroundTexId_) : 0;
    int bw = 1024, bh = 512;
    if (bezelTex) Assets_TextureSize(surroundTexId_, &bw, &bh);
    const float bezelW = 1020.f * scale;
    const float bezelH = (bw > 0 ? 1020.f * (float)bh / (float)bw : 510.f) * scale;
    const float bezelX = ox - 128.f * scale;
    const float bezelY = oy + 216.f * scale - bezelH * 0.5f;

    int mx = 0, my = 0;
    Host_GetMouse(&mx, &my);
    const float lx = (mx - ox) / scale;
    const float ly = (my - oy) / scale;
    const bool outOfBezel = bezelTex
                                ? (mx < bezelX || mx > bezelX + bezelW || my < bezelY || my > bezelY + bezelH)
                                : (lx < 0.f || lx > kLogicalW || ly < 0.f || ly > kLogicalH);
    const bool leftClick = Plugins_HostApi().mouse_clicked(0) != 0;
    const bool rightClick = Plugins_HostApi().mouse_clicked(2) != 0;
    const bool leftDown = Host_MouseDown(0);
    const int wheel = Host_PopWheel();
    handlePointer(game, lx, ly, outOfBezel, leftClick, leftDown, rightClick, wheel, game.gameplayHud);
    if (!open_) return;

    // Dim the frozen world behind the phone surround (alpha 128)
    Hud_Rect(0, 0, (float)width, (float)height, 0x00000080u);

    if (bezelTex) {
        drawTexturedQuad(bezelTex, bezelX, bezelY, bezelW, bezelH, 0.f, 0.f, 1.f, 1.f);
    } else {
        // Synthetic / fallback phone frame
        Hud_Rect(ox - 24.f * scale, oy - 14.f * scale, (kLogicalW + 48.f) * scale, (kLogicalH + 28.f) * scale, 0x16181EEEu);
        Hud_Rect(ox - 2.f * scale, oy - 2.f * scale, (kLogicalW + 4.f) * scale, (kLogicalH + 4.f) * scale, 0x3A404CFFu);
    }

    glPushMatrix();
    glTranslatef(ox, oy, 0.f);
    glScalef(scale, scale, 1.f);

    glEnable(GL_SCISSOR_TEST);
    glScissor((GLint)std::floor(ox), (GLint)std::floor((float)height - (oy + kLogicalH * scale)),
              (GLsizei)std::ceil(kLogicalW * scale), (GLsizei)std::ceil(kLogicalH * scale));

    renderChrome(game, ox, oy, scale);
    switch (app_) {
    case PdaApp::Desktop: renderDesktop(game, lx, ly); break;
    case PdaApp::Map: renderMap(game, height, ox, oy, scale, lx, ly); break;
    case PdaApp::GameMenu: renderGameMenu(game, lx, ly); break;
    case PdaApp::SaveLoad: renderSaveLoad(game, lx, ly); break;
    case PdaApp::Settings: renderSettings(game, lx, ly); break;
    case PdaApp::Stats: renderStats(game, lx, ly); break;
    case PdaApp::Brief: renderBrief(game, lx, ly); break;
    case PdaApp::InfoNotice: renderInfoNotice(); break;
    }

    glDisable(GL_SCISSOR_TEST);
    glPopMatrix();
}
