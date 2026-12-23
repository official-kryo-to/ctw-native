// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "pdasettings.h"
#include "game.h"
#include "hud.h"
#include "script/menupad.h"
#include "sound.h"
#include "audio/audio.h"
#include "gfx/assets.h"
#include "os/os.h"
#include "devicetext.h"
#include <SDL_scancode.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {
constexpr float kPanelX = 64.f;
constexpr float kPanelW = 896.f;
constexpr float kTabY = 74.f;
constexpr float kTabH = 42.f;
constexpr float kListY = 132.f;
constexpr float kRowPitch = 66.f;
constexpr float kRowH = 56.f;
constexpr int kVisibleRows = 8;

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
bool readGpsMarkers(const Game& g) { return ((readCodeU32(g.saveGame, 0xC) >> 24) & 1u) != 0; }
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

const char* themeLabel(int t) {
    static const char* const kThemes[4] = {"Badger", "Sprunk", "Tw@t", "Laptop"};
    return kThemes[(t % 4 + 4) % 4];
}
int themeResourceOffset(int t) {
    static const int kOffsets[4] = {0x59, 0x5A, 0x5C, 0x54};
    return kOffsets[(t % 4 + 4) % 4];
}
const char* drawDistLabel(int mode) {
    static const char* const kDists[3] = {"Normal", "Far", "Very Far"};
    return kDists[std::clamp(mode, 0, 2)];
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
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02d  %02d:%02d", year, month, day, hour, minute);
    return buf;
}

std::string utf16ToUtf8(const std::u16string& s) {
    std::string out;
    out.reserve(s.size());
    for (char16_t c : s) {
        if (c == 0xFEFE || c == 0xFEFF) continue;
        if (c < 0x80) out.push_back((char)c);
        else if (c < 0x800) {
            out.push_back((char)(0xC0 | (c >> 6)));
            out.push_back((char)(0x80 | (c & 0x3F)));
        } else {
            out.push_back((char)(0xE0 | (c >> 12)));
            out.push_back((char)(0x80 | ((c >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (c & 0x3F)));
        }
    }
    return out;
}

const char* padLayoutLabel(int layout) {
    return layout == 1 ? "PSP Classic (Xbox/PS)" : layout == 2 ? "Original" : "Modern (Xbox/PS)";
}

enum SettingId {
    S_Tab = 100,
    S_Fullscreen = 1, S_Vsync, S_DrawDist, S_WeaponIcon, S_Theme, S_RotRadar, S_GpsMarkers,
    S_MouseAim = 20, S_MouseCrosshair, S_MouseAssist, S_MouseWheel, S_MouseSens,
    S_KeyFire, S_KeyThrow, S_KeyEnterCar, S_KeySprint, S_KeyWheel, S_KeyPda, S_KeyMap, S_KeyHorn, S_ResetKeys,
    S_PadLayout = 50, S_StickDeadzone, S_TouchEnabled, S_TouchOverlay,
    S_SfxVol = 70, S_MusicVol, S_AutoSave
};
}  // namespace

// ---------------------------------------------------------------------------
// SettingsPdaApp
// ---------------------------------------------------------------------------
SettingsPdaApp::SettingsPdaApp(Game& game, int appId) : pda::PdaApp(appId), game_(game) {}

void SettingsPdaApp::setTab(int t) {
    tab_ = (t % 4 + 4) % 4;
    selected_ = 0;
    scroll_ = 0;
    captureRow_ = -1;
    notice_.clear();
}

std::vector<SettingsPdaApp::RowDesc> SettingsPdaApp::buildRows() const {
    const PcSettings& pc = game_.pcSettings;
    std::vector<RowDesc> rows;
    static const char* const kTabNames[4] = {"Graphics", "Controls", "Controller / Touch", "Audio / Save"};
    rows.push_back({"Category", kTabNames[tab_], RowKind::Category, S_Tab});

    auto keyVal = [&](int id, int sc) -> std::string {
        return captureRow_ == id ? "Press any key..." : PcSettings::keyName(sc);
    };

    if (tab_ == 0) {
        rows.push_back({"Fullscreen", pc.fullscreen ? "ON" : "OFF", RowKind::Toggle, S_Fullscreen});
        rows.push_back({"VSync", pc.vsync ? "ON" : "OFF", RowKind::Toggle, S_Vsync});
        rows.push_back({"Draw Distance", drawDistLabel(pc.drawDistanceMode), RowKind::Choice, S_DrawDist});
        rows.push_back({"Weapon HUD Icon", pc.showWeaponButton ? "ON" : "OFF", RowKind::Toggle, S_WeaponIcon});
        rows.push_back({"PDA Theme", themeLabel(pc.pdaTheme), RowKind::Choice, S_Theme});
        rows.push_back({"Rotating Radar", game_.gameplayHud.rotation() ? "ON" : "OFF", RowKind::Toggle, S_RotRadar});
        rows.push_back({"GPS Road Markers", readGpsMarkers(game_) ? "ON" : "OFF", RowKind::Toggle, S_GpsMarkers});
    } else if (tab_ == 1) {
        rows.push_back({"Top-Down Mouse Aim", pc.mouseAim ? "ON" : "OFF", RowKind::Toggle, S_MouseAim});
        rows.push_back({"Aim Crosshair", pc.mouseCrosshair ? "ON" : "OFF", RowKind::Toggle, S_MouseCrosshair});
        rows.push_back({"Mouse Aim Assist", pc.mouseAimAssist ? "ON" : "OFF", RowKind::Toggle, S_MouseAssist});
        rows.push_back({"Wheel Cycles Weapons", pc.mouseWheelWeapons ? "ON" : "OFF", RowKind::Toggle, S_MouseWheel});
        rows.push_back({"Mouse Sensitivity", std::to_string(pc.mouseSensitivity) + " / 10", RowKind::Slider, S_MouseSens});
        rows.push_back({"Fire Key", keyVal(S_KeyFire, pc.keyFire), RowKind::Keybind, S_KeyFire});
        rows.push_back({"Throw Key", keyVal(S_KeyThrow, pc.keyThrow), RowKind::Keybind, S_KeyThrow});
        rows.push_back({"Enter / Exit Car Key", keyVal(S_KeyEnterCar, pc.keyEnterCar), RowKind::Keybind, S_KeyEnterCar});
        rows.push_back({"Sprint Key", keyVal(S_KeySprint, pc.keySprint), RowKind::Keybind, S_KeySprint});
        rows.push_back({"Weapon Wheel / Radio Key", keyVal(S_KeyWheel, pc.keyWheel), RowKind::Keybind, S_KeyWheel});
        rows.push_back({"PDA Menu Key", keyVal(S_KeyPda, pc.keyPda), RowKind::Keybind, S_KeyPda});
        rows.push_back({"Map Shortcut Key", keyVal(S_KeyMap, pc.keyMap), RowKind::Keybind, S_KeyMap});
        rows.push_back({"Horn Key", keyVal(S_KeyHorn, pc.keyHorn), RowKind::Keybind, S_KeyHorn});
        rows.push_back({"Reset Default Keys", "Reset", RowKind::Action, S_ResetKeys});
    } else if (tab_ == 2) {
        rows.push_back({"Controller Layout", padLayoutLabel(pc.controllerLayout), RowKind::Choice, S_PadLayout});
        rows.push_back({"Stick Deadzone", std::to_string(pc.stickDeadzonePct) + "%", RowKind::Slider, S_StickDeadzone});
        rows.push_back({"Touch Screen Input", pc.touchEnabled ? "ON" : "OFF", RowKind::Toggle, S_TouchEnabled});
        rows.push_back({"Touch Controls", pc.touchControlsOverlay ? "ALWAYS" : "AUTO", RowKind::Toggle, S_TouchOverlay});
    } else {
        rows.push_back({"SFX Volume", std::to_string(readSfxLevel(game_)) + " / 10", RowKind::Slider, S_SfxVol});
        rows.push_back({"Music Volume", std::to_string(game_.radio.volumeLevel()) + " / 10", RowKind::Slider, S_MusicVol});
        rows.push_back({"Auto-Save", readAutoSave(game_) ? "ON" : "OFF", RowKind::Toggle, S_AutoSave});
    }
    return rows;
}

void SettingsPdaApp::adjustRow(int rowId, int dir, bool activate) {
    PcSettings& pc = game_.pcSettings;
    notice_.clear();
    switch (rowId) {
    case S_Tab: setTab(tab_ + (dir != 0 ? dir : 1)); TheSound().playHud(0x19d, 127); return;
    case S_Fullscreen:
        pc.fullscreen = !pc.fullscreen;
        Host_SetFullscreen(pc.fullscreen);
        notice_ = pc.fullscreen ? "Fullscreen enabled." : "Windowed mode.";
        break;
    case S_Vsync:
        pc.vsync = !pc.vsync;
        Host_SetVSync(pc.vsync);
        notice_ = pc.vsync ? "VSync enabled." : "VSync disabled.";
        break;
    case S_DrawDist:
        pc.drawDistanceMode = ((pc.drawDistanceMode + (dir != 0 ? dir : 1)) % 3 + 3) % 3;
        game_.setRenderDistance(PcSettings::drawDistanceMeters(pc.drawDistanceMode));
        break;
    case S_WeaponIcon:
        pc.showWeaponButton = !pc.showWeaponButton;
        notice_ = pc.showWeaponButton ? "Weapon HUD button visible." : "Weapon HUD button hidden.";
        break;
    case S_Theme:
        pc.pdaTheme = ((pc.pdaTheme + (dir != 0 ? dir : 1)) % 4 + 4) % 4;
        if (Assets_PdaThemeTableResId() >= 0)
            game_.pda.loadBody(game_.dataDir, Assets_PdaThemeTableResId(), themeResourceOffset(pc.pdaTheme));
        break;
    case S_RotRadar:
        game_.gameplayHud.setRotation(!game_.gameplayHud.rotation());
        notice_ = "Radar orientation updated.";
        break;
    case S_GpsMarkers:
        writeGpsMarkers(game_, !readGpsMarkers(game_));
        break;
    case S_MouseAim:
        pc.mouseAim = !pc.mouseAim;
        notice_ = pc.mouseAim ? "Top-down mouse aim enabled." : "Classic auto-aim active.";
        break;
    case S_MouseCrosshair: pc.mouseCrosshair = !pc.mouseCrosshair; break;
    case S_MouseAssist: pc.mouseAimAssist = !pc.mouseAimAssist; break;
    case S_MouseWheel: pc.mouseWheelWeapons = !pc.mouseWheelWeapons; break;
    case S_MouseSens: pc.mouseSensitivity = std::clamp(pc.mouseSensitivity + (dir ? dir : 1), 1, 10); break;
    case S_KeyFire: case S_KeyThrow: case S_KeyEnterCar: case S_KeySprint:
    case S_KeyWheel: case S_KeyPda: case S_KeyMap: case S_KeyHorn:
        if (activate) {
            captureRow_ = rowId;
            notice_ = Menu_Tip("Press a new key (Esc cancels).", "Press a new key on the keyboard ({B} cancels).",
                               "Press a new key on a keyboard (a tap cancels).");
            TheSound().playHud(0x145, 127);
            return;
        }
        break;
    case S_ResetKeys:
        if (activate) {
            pc.resetKeybinds();
            notice_ = "Default keybindings restored.";
        }
        break;
    case S_PadLayout:
        pc.controllerLayout = ((pc.controllerLayout + (dir != 0 ? dir : 1)) % 3 + 3) % 3;
        Host_SetControllerLayout(pc.controllerLayout);
        notice_ = pc.controllerLayout == 1
                      ? "PSP Classic: A Sprint/Gas, B Fire, X Throw/Brake."
                  : pc.controllerLayout == 2
                      ? "Original: A Run/Gas, B Attack, X Brake, LB + stick Throw, LT Camera."
                      : "Modern: A Sprint/Handbrake, RT Fire/Gas, LT Throw/Brake.";
        break;
    case S_StickDeadzone:
        pc.stickDeadzonePct = std::clamp(pc.stickDeadzonePct + (dir ? dir * 2 : 2), 10, 40);
        Host_SetStickDeadzone((float)pc.stickDeadzonePct / 100.f);
        break;
    case S_TouchEnabled:
        pc.touchEnabled = !pc.touchEnabled;
        Host_SetTouchEnabled(pc.touchEnabled);
        break;
    case S_TouchOverlay:
        pc.touchControlsOverlay = !pc.touchControlsOverlay;
        break;
    case S_SfxVol:
        writeSfxLevel(game_, readSfxLevel(game_) + (dir ? dir : 1));
        break;
    case S_MusicVol:
        game_.radio.setVolume(std::clamp(game_.radio.volumeLevel() + (dir ? dir : 1), 0, 10));
        break;
    case S_AutoSave:
        writeAutoSave(game_, !readAutoSave(game_));
        break;
    default: break;
    }
    pc.save();
    TheSound().playHud(0x19d, 127);
}

void SettingsPdaApp::scroll(int delta) {
    const int n = rowCount();
    const int maxScroll = std::max(0, n - kVisibleRows);
    scroll_ = std::clamp(scroll_ + delta, 0, maxScroll);
    selected_ = std::clamp(selected_, scroll_, std::min(n - 1, scroll_ + kVisibleRows - 1));
}

bool SettingsPdaApp::key(int scancode) {
    if (captureRow_ >= 0) {
        const bool pad = Host_ActiveDevice() == InputDevice::Gamepad;   // (a button is no key to bind)
        if (pad && scancode != SDL_SCANCODE_ESCAPE && scancode != SDL_SCANCODE_BACKSPACE) return true;
        if (pad || scancode == SDL_SCANCODE_ESCAPE) {
            captureRow_ = -1;
            notice_ = "Keybind cancelled.";
            TheSound().playHud(0x19d, 127);
            return true;
        }
        PcSettings& pc = game_.pcSettings;
        if (captureRow_ == S_KeyFire) pc.keyFire = scancode;
        else if (captureRow_ == S_KeyThrow) pc.keyThrow = scancode;
        else if (captureRow_ == S_KeyEnterCar) pc.keyEnterCar = scancode;
        else if (captureRow_ == S_KeySprint) pc.keySprint = scancode;
        else if (captureRow_ == S_KeyWheel) pc.keyWheel = scancode;
        else if (captureRow_ == S_KeyPda) pc.keyPda = scancode;
        else if (captureRow_ == S_KeyMap) pc.keyMap = scancode;
        else if (captureRow_ == S_KeyHorn) pc.keyHorn = scancode;
        captureRow_ = -1;
        pc.save();
        notice_ = "Key rebound to " + PcSettings::keyName(scancode) + ".";
        TheSound().playHud(0x145, 127);
        return true;
    }
    const auto rows = buildRows();
    const int n = (int)rows.size();
    if (n <= 0) return false;

    if (scancode == SDL_SCANCODE_UP || scancode == SDL_SCANCODE_W) {
        selected_ = (selected_ + n - 1) % n;
        if (selected_ < scroll_) scroll_ = selected_;
        else if (selected_ >= scroll_ + kVisibleRows) scroll_ = selected_ - kVisibleRows + 1;
        TheSound().playHud(0x19d, 127);
        return true;
    }
    if (scancode == SDL_SCANCODE_DOWN || scancode == SDL_SCANCODE_S) {
        selected_ = (selected_ + 1) % n;
        if (selected_ < scroll_) scroll_ = selected_;
        else if (selected_ >= scroll_ + kVisibleRows) scroll_ = selected_ - kVisibleRows + 1;
        TheSound().playHud(0x19d, 127);
        return true;
    }
    const int id = rows[(size_t)selected_].id;
    if (scancode == SDL_SCANCODE_LEFT || scancode == SDL_SCANCODE_A) { adjustRow(id, -1, false); return true; }
    if (scancode == SDL_SCANCODE_RIGHT || scancode == SDL_SCANCODE_D) { adjustRow(id, 1, false); return true; }
    if (scancode == SDL_SCANCODE_RETURN || scancode == SDL_SCANCODE_KP_ENTER || scancode == SDL_SCANCODE_SPACE) {
        adjustRow(id, 1, true);
        return true;
    }
    return false;
}

void SettingsPdaApp::onInput(const pda::Touch& touch) {
    int rowsPulled;
    const bool press = finger_.process(touch, kRowPitch, rowsPulled);
    if (rowsPulled) scroll(rowsPulled);
    if (!press) return;
    const pda::MenuFinger& t = finger_;
    if (captureRow_ >= 0) { captureRow_ = -1; notice_.clear(); }
    // Top category tabs
    const float tabW = (kPanelW - 24.f) / 4.f;
    if (t.y >= kTabY && t.y <= kTabY + kTabH) {
        for (int i = 0; i < 4; ++i) {
            const float tx = kPanelX + i * (tabW + 8.f);
            if (t.x >= tx && t.x <= tx + tabW) {
                setTab(i);
                TheSound().playHud(0x19d, 127);
                return;
            }
        }
    }
    const auto rows = buildRows();
    for (int vis = 0; vis < kVisibleRows; ++vis) {
        const int idx = scroll_ + vis;
        if (idx >= (int)rows.size()) break;
        const float y = kListY + vis * kRowPitch;
        if (t.x >= kPanelX && t.x <= kPanelX + kPanelW && t.y >= y && t.y <= y + kRowH) {
            selected_ = idx;
            const int dir = t.x < kPanelX + kPanelW * 0.72f ? -1 : 1;
            const bool isKeyOrAct = rows[(size_t)idx].kind == RowKind::Keybind || rows[(size_t)idx].kind == RowKind::Action;
            adjustRow(rows[(size_t)idx].id, dir, isKeyOrAct || t.x >= kPanelX + kPanelW * 0.5f);
            return;
        }
    }
}

void SettingsPdaApp::onRender(int /*w*/, int /*h*/) const {
    static const char* const kTabs[4] = {"Graphics", "Controls", "Controller", "Audio"};
    const float tabW = (kPanelW - 24.f) / 4.f;
    for (int i = 0; i < 4; ++i) {
        const float tx = kPanelX + i * (tabW + 8.f);
        const bool hot = (i == tab_);
        Hud_Rect(tx, kTabY, tabW, kTabH, hot ? 0xF2C230FFu : 0x161D28E8u);
        if (hot) Hud_Rect(tx, kTabY + kTabH - 3.f, tabW, 3.f, 0xC01820FFu);
        const float lw = Hud_TextWidth(kTabs[i], 1.15f);
        Hud_Text(tx + (tabW - lw) * 0.5f, kTabY + 11.f, 1.15f, hot ? 0x12161EFFu : 0xDCE2E8FFu, kTabs[i]);
    }

    const auto rows = buildRows();
    for (int vis = 0; vis < kVisibleRows; ++vis) {
        const int idx = scroll_ + vis;
        if (idx >= (int)rows.size()) break;
        const float y = kListY + vis * kRowPitch;
        const bool hot = idx == selected_ && Menu_FocusShown();
        const RowDesc& r = rows[(size_t)idx];
        Hud_Rect(kPanelX, y, kPanelW, kRowH, hot ? 0x2E2816ECu : 0x101620DCu);
        if (hot) {
            Hud_Rect(kPanelX, y, 5.f, kRowH, 0xF2C230FFu);
            Hud_Rect(kPanelX, y + kRowH - 2.f, kPanelW, 2.f, 0xF2C230FFu);
        }
        Hud_Text(kPanelX + 20.f, y + 16.f, 1.25f, hot ? 0xF2C230FFu : 0xFFFFFFFFu, r.label);
        const std::string v = r.kind == RowKind::Keybind || r.kind == RowKind::Action
                                  ? ("[" + r.value + "]")
                                  : ("< " + r.value + " >");
        const float vw = Hud_TextWidth(v, 1.2f);
        const uint32_t vcol = captureRow_ == r.id ? 0xFF5555FFu : (hot ? 0xF2C230FFu : 0xA4CCEFFFu);
        Hud_Text(kPanelX + kPanelW - 22.f - vw, y + 16.f, 1.2f, vcol, v);
    }

    Menu_TipBar(notice_.empty()
                    ? Menu_Tip("Up/Down: Select  -  Left/Right/Click: Change  -  Tab: Switch Tab  -  Esc: Back",
                               "Up/Down: Select  -  Left/Right or {A}: Change  -  {LB}/{RB}: Switch Tab  -  {B}: Back",
                               "Swipe: Scroll  -  Tap the left or right half: Change")
                    : notice_, !notice_.empty());
}

// ---------------------------------------------------------------------------
// LoadSavePdaApp
// ---------------------------------------------------------------------------
LoadSavePdaApp::LoadSavePdaApp(Game& game, int appId) : pda::PdaApp(appId), game_(game) {}

void LoadSavePdaApp::activate(int index) {
    selected_ = std::clamp(index, 0, 7);
    const bool needsConfirm = (selected_ == 4 || selected_ == 5 || selected_ == 6 || selected_ == 7);
    if (needsConfirm && confirmIdx_ != selected_) {
        confirmIdx_ = selected_;
        status_ = Menu_Tip("Press Enter or Click again to confirm.", "Press {A} again to confirm.", "Tap again to confirm.");
        TheSound().playHud(0x19d, 127);
        return;
    }
    confirmIdx_ = -1;
    switch (selected_) {
    case 0: case 1:   // (SaveSlot writes the scripts' state too: SaveCurrent's last argument is false)
        status_ = game_.saveGame.saveCurrent(game_, selected_, false, !game_.safehouses.saving())
                      ? ("Saved to Slot " + std::to_string(selected_ + 1) + ".")
                      : "Save failed (save_tables.bin missing or folder unwritable).";
        if (game_.safehouses.saving()) game_.safehouses.slotSaved(game_);
        TheSound().playHud(0x145, 127);
        break;
    case 2: case 3: {
        const int slot = selected_ - 2;
        const bool inSafehouse = game_.safehouses.saving();
        if (game_.saveGame.load(game_, slot)) {
            game_.actStructure.initialise(game_, true);
            game_.actStructure.loadSaveInfo(game_);
            game_.saveGame.loadComplete();
            if (inSafehouse) game_.safehouses.slotLoaded(game_);
            game_.closePda();
            return;
        }
        status_ = "Slot " + std::to_string(slot + 1) + " has no valid save file.";
        TheSound().playHud(0x19d, 127);
        break;
    }
    case 4: case 5: {
        const int slot = selected_ - 4;
        status_ = game_.saveGame.deleteSlot(slot)
                      ? ("Deleted Slot " + std::to_string(slot + 1) + ".")
                      : ("Slot " + std::to_string(slot + 1) + " is already empty.");
        TheSound().playHud(0x145, 127);
        break;
    }
    case 6:
        game_.closePda();
        if (game_.safehouses.saving()) game_.safehouses.leaveForNewGame(game_);
        game_.saveGame.clearCurrentSaveData(game_, true);
        game_.saveGame.loadComplete();
        game_.actStructure.initialise(game_, true);
        game_.startMission("kena01");
        break;
    case 7:
        game_.quitRequested = true;
        game_.closePda();
        break;
    }
}

bool LoadSavePdaApp::key(int scancode) {
    if (scancode == SDL_SCANCODE_UP || scancode == SDL_SCANCODE_W) {
        selected_ = (selected_ + 7) % 8;
        confirmIdx_ = -1;
        TheSound().playHud(0x19d, 127);
        return true;
    }
    if (scancode == SDL_SCANCODE_DOWN || scancode == SDL_SCANCODE_S) {
        selected_ = (selected_ + 1) % 8;
        confirmIdx_ = -1;
        TheSound().playHud(0x19d, 127);
        return true;
    }
    if (scancode == SDL_SCANCODE_RETURN || scancode == SDL_SCANCODE_KP_ENTER || scancode == SDL_SCANCODE_SPACE) {
        activate(selected_);
        return true;
    }
    return false;
}

void LoadSavePdaApp::onInput(const pda::Touch& t) {
    if (!t.pressed) return;
    for (int i = 0; i < 8; ++i) {
        const float y = 94.f + i * 70.f;
        if (t.x >= kPanelX && t.x <= kPanelX + kPanelW && t.y >= y && t.y <= y + 60.f) {
            activate(i);
            return;
        }
    }
}

void LoadSavePdaApp::onRender(int /*w*/, int /*h*/) const {
    const std::string s1 = slotSummary(game_, 0);
    const std::string s2 = slotSummary(game_, 1);
    const std::pair<std::string, std::string> rows[8] = {
        {"Save Slot 1", s1},
        {"Save Slot 2", s2},
        {"Load Slot 1", s1},
        {"Load Slot 2", s2},
        {"Delete Slot 1", s1},
        {"Delete Slot 2", s2},
        {"Start New Game", "Begin Story (KEN_A01)"},
        {"Quit to Desktop", "Exit Application"},
    };
    for (int i = 0; i < 8; ++i) {
        const float y = 94.f + i * 70.f;
        const bool hot = i == selected_ && Menu_FocusShown();
        const bool warn = (i == confirmIdx_);
        Hud_Rect(kPanelX, y, kPanelW, 60.f, warn ? 0x521818EEu : (hot ? 0x2E2816ECu : 0x101620DCu));
        if (hot) Hud_Rect(kPanelX, y + 58.f, kPanelW, 2.f, warn ? 0xFF5555FFu : 0xF2C230FFu);
        Hud_Text(kPanelX + 20.f, y + 18.f, 1.25f, hot ? 0xF2C230FFu : 0xFFFFFFFFu, rows[i].first);
        const float rw = Hud_TextWidth(rows[i].second, 1.05f);
        Hud_Text(kPanelX + kPanelW - 20.f - rw, y + 20.f, 1.05f, 0xBCC8D8FFu, rows[i].second);
    }
    Menu_TipBar(status_.empty() ? Menu_Tip("Up/Down: Select  -  Enter/Click: Confirm  -  Esc: Back",
                                           "Up/Down: Select  -  {A}: Confirm  -  {B}: Back", "Tap a row") : status_, !status_.empty());
}

// ---------------------------------------------------------------------------
// BriefPdaApp
// ---------------------------------------------------------------------------
BriefPdaApp::BriefPdaApp(const Game& game, int appId) : pda::PdaApp(appId), game_(game) {}

void BriefPdaApp::scroll(int delta) {
    const int n = (int)game_.hudText.briefHistory().size();
    scroll_ = std::clamp(scroll_ + delta, 0, std::max(0, n - 7));
}

bool BriefPdaApp::key(int scancode) {
    if (scancode == SDL_SCANCODE_UP || scancode == SDL_SCANCODE_W) { scroll(-1); return true; }
    if (scancode == SDL_SCANCODE_DOWN || scancode == SDL_SCANCODE_S) { scroll(1); return true; }
    return false;
}

void BriefPdaApp::onInput(const pda::Touch& t) {
    int rows;
    const bool press = finger_.process(t, 80.f, rows);
    if (rows) scroll(rows);
    if (press) scroll(finger_.y < 384.f ? -1 : 1);
}

void BriefPdaApp::onRender(int /*w*/, int /*h*/) const {
    const auto& hist = game_.hudText.briefHistory();
    if (hist.empty()) {
        Hud_Rect(kPanelX, 180.f, kPanelW, 180.f, 0x101620E0u);
        Hud_Rect(kPanelX, 180.f, kPanelW, 4.f, 0xC01820FFu);
        const char* msg = "No recent mission objectives or brief messages.";
        Hud_Text(512.f - Hud_TextWidth(msg, 1.25f) * 0.5f, 255.f, 1.25f, 0xDCE2E8FFu, msg);
    } else {
        for (int vis = 0; vis < 7; ++vis) {
            const int i = scroll_ + vis;
            if (i >= (int)hist.size()) break;
            const float y = 96.f + vis * 80.f;
            Hud_Rect(kPanelX, y, kPanelW, 68.f, 0x101620E0u);
            Hud_Rect(kPanelX, y, 4.f, 68.f, 0xF2C230FFu);
            std::string line = utf16ToUtf8(DeviceText::Shown(hist[(size_t)i]));
            if (line.size() > 68) line.resize(65), line += "...";
            Hud_Text(kPanelX + 20.f, y + 22.f, 1.1f, 0xF4F6FAFFu, line);
        }
    }
    Menu_TipBar(Menu_Tip("Up/Down or Wheel: Scroll  -  Esc: Back", "Up/Down: Scroll  -  {B}: Back", "Swipe: Scroll"));
}
