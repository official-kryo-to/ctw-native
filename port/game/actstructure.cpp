// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "actstructure.h"
#include "game.h"
#include "script/world.h"

// From cActStructure::Reset: nothing is running (+1, +0x2E10 and the halo count beside it cleared) and the cap is
// four stars, handed to the player at once (ScriptPlayer::SetMaxWantedLevel(4)).
// Not ported: the rest of cActStructure::Reset (the 99 missions' cMission::Reset, the contacts' positions, the
// requested mission at +0x4768 and the buy-in counters: the port keeps no mission table)
void ActStructure::reset(Game& game) {
    onMission_ = false;
    state_ = 0;
    maxWantedLevel_ = 4;
    game.wanted.setMaxLevel(maxWantedLevel_);
}

// From cActStructure::SetOnMission, and the same lines in LaunchMission: the flag at +1; going on a mission the
// safehouses are told (WorldImpl::SetSafehouseOnMission(true)) and the contact halos are switched off, which leaves
// +0x2E10 at 1, so the defaults are given again when the mission is over.
// Not ported: the rest of cActStructure::SetOnMission (the utility garages' and nearest safehouse's blips, the
// ambient car and foot missions suspended, the ambient trucks, the trip taxi, the halos themselves in
// SwitchContactHalos and the routes to the mission markers: the port has none of them)
void ActStructure::setOnMission(Game& game, bool on) {
    onMission_ = on;
    if (!on) return;
    game.safehouses.setOnMission(game, true);
    state_ = 1;
}

// From cActStructure::Update: with no mission active (WorldImpl::IsMissionActive: a mission script loaded, or the
// flag at +1) and the state at 1 or below, ResetWorldDefaults.
// Not ported: the rest of cActStructure::Update (the end game, the requested mission's launch and the first mission
// forced on a new game, which Game::newGameOrLoad starts; states 2 to 4: the odd-job rewards, UpdateSaveInfo, the
// autosave and the environment overlay). ResetWorldDefaults leaves state 1 for 2 only when SwitchContactHalos says
// the halos are all placed, and the port has no halos: it stays at 1 and the defaults are given every frame no
// mission runs, as the original gives them every frame until the halos are placed.
void ActStructure::update(Game& game) {
    if (game.mission || onMission_) return;
    if (state_ > 1) return;
    resetWorldDefaults(game);
}

// From cActStructure::ResetWorldDefaults (state 1 or below): the safehouses are off the mission; the cap is six stars
// with mission 0x3C7 passed (status 3), else five with mission 0x3B5 passed, else what it was, and the player gets it
// (ScriptPlayer::SetMaxWantedLevel); crimes are worth their full points again (ScriptPlayer::SetWantedMultiplier(100))
// and the hotwire's time limit is no longer held back (ScriptPlayer::SuppressHotwireTimelimit(false)). The map's
// dumpsters are locked until mission 0x3B2 is passed (WorldImpl::LockAllPickupDumpsters(1 & ~IsMissionPassed(0x3B2))).
// Not ported: the rest of cActStructure::ResetWorldDefaults (cops arresting at every level, the ambient car and
// foot missions, the context help released once mission 0x3BA has no prerequisites left, the emergency services,
// ambient criminals, trucks and accidents, the trip taxi, the mission and utility garages (locked by missions 0x3BA
// and 0x3DC), DisableSafehouses(false), the gates, the death and arrest override dropped with mission 0x3B1 passed,
// the exit-car and hotwire locks, SetIgnoredBy, the sinking-car minigame's
// auto start, the GPS routes, the trip skip, the stock market, dealers, molotovs, toll booths, the building swap of
// group 13, the petrol station's blip after 0x3B4, the Ammu-Nation app
// before 0x3BF, the GPS lock by missions 0x3B3 and 0x3B1, the PDA tutorial by email 0x537 and mission 0x3BC, the
// Social Club unlocks and SwitchContactHalos: each needs its own system in the port, or its own check against
// the listing; this is the wanted cap)
void ActStructure::resetWorldDefaults(Game& game) {
    game.safehouses.setOnMission(game, false);
    if (game.saveGame.isMissionPassed(kMission3C7)) maxWantedLevel_ = 6;
    else if (game.saveGame.isMissionPassed(kMission3B5)) maxWantedLevel_ = 5;
    game.wanted.setMaxLevel(maxWantedLevel_);
    game.wanted.setMultiplier(0x64);
    const script::WorldImpl world = script::World(game);
    world.SetCopDensity(100);
    world.SetAmbientCopPercentageMultiplier(100);
    world.SetPedDensity(100);
    world.SetCarDensity(100);
    for (int type : {0, 3, 5, 7, 8, 0xB, 0xC, 0xF, 0x12, 0x13}) world.SetGangDensity(type, 100, 100);
    game.suppressHotwireTimer = false;
    game.allowSinkingCarAutoStart = true;
    game.pickups.dumpstersLocked = !game.saveGame.isMissionPassed(kMission3B2);
}
