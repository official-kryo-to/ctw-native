// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Police road blocks: ports of cRoadBlocks::AddRoadBlock, cRoadBlocks::IsAreaClearForRoadBlock,
// cRoadBlocks::CreateCopCar and cRoadBlocks::CreateCop.
//
// Triggered by cWantedManager::Process every 128 frames while driving at wanted level 3..7 (Rand32Critical(100) <
// level.roadBlock). Places one police car (vehicle 0x12) per road lane across the road (8 units apart, facing
// perpendicular to the road) with two armed pistol cops on foot behind each car (2 units behind, +-1 unit laterally,
// facing oncoming traffic).
#pragma once
#include <cstdint>

class Game;

// cRoadBlocks::IsAreaClearForRoadBlock: not over water (surface 2), and no referenced vehicle or police car (0x12)
// within `radius` (squared distance masked to & ~0xFFF).
bool RoadBlocks_IsAreaClear(Game& g, const int32_t pos[3], int32_t radius);

// cRoadBlocks::AddRoadBlock placement core: places `lanes` cop cars across `centre` perpendicular to normalised `dir`,
// each backed by two pistol cops facing `dir`. Returns true when placed.
bool RoadBlocks_Place(Game& g, const int32_t centre[3], const int32_t dir[3], int lanes);

// cRoadBlocks::AddRoadBlock(cPlayer *): picks a road link crossing the 20-unit (0x14000) circle around the player,
// checks clearance (0x8000), and spawns the roadblock.
bool RoadBlocks_Add(Game& g);
