// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Plugin host: loads the DLLs placed directly in the mods folder (e.g. the mod menu from the mod kit) and gives
// them the CtwHostApi (ctw_plugin.h). The game ships without any plugin; nothing here is needed to play.
#pragma once
#include <string>
#include <vector>
#include "ctw_plugin.h"

void Plugins_Init(const std::string& modsDir);
void Plugins_Shutdown();
void Plugins_BeginFrameInput();          // snapshot the keyboard for key_pressed
void Plugins_Tick();                     // one 30 fps game frame
void Plugins_BeginFrame(int width, int height);   // a rendered frame starts: collect input, run on_frame_begin hooks
void Plugins_DrawHud(int width, int height);   // inside Hud_Begin/End
bool Plugins_Key(int scancode);          // true = a plugin swallowed the key
bool Plugins_GameInput();                // false while a plugin has taken the keyboard (a menu) or the controls
bool Plugins_KeyboardTaken();            // a plugin's UI is typed into (set_game_input(0))
// claim_mouse_rect for the game's own panels; Plugins_MouseOnUi: the button's current press began on a claimed
// rectangle (a mod window, the dev menu), so it is not gunfire
void Plugins_ClaimMouseRect(float x, float y, float w, float h);
bool Plugins_MouseOnUi(int button);
void Plugins_RefreshMouseCapture();      // native paused UI owns the cursor, even when a mod requests mouse look
void Plugins_Log(const std::string& line);
const CtwHostApi& Plugins_HostApi();     // same public table used when loading DLLs
void Plugins_EmitEvent(uint32_t type, CtwVehicle vehicle, int modelId, int value = 0);
bool Plugins_RenderCharacter(const CtwCharacterPose& pose);
struct PauseButton { std::string label; CtwCallback fn; void* user; bool visible; };
const std::vector<PauseButton>& Plugins_PauseButtons();   // the plugins' pause-screen buttons (add_pause_button)
