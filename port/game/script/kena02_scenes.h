// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// KEN_A02's cutscenes (namespace kena02), as the mission's members; it calls each one's tick once a frame.
//
// Not ported: cScriptSequenceBase::PlaySequence's title (the port's sequence screen has none), ScriptPlayer::SetIgnoredBy
// Not ported: PDAImpl::SetControl and ScriptPlayer::SetAllowFiringInCutscenes (the port has none of the states they set)
// Not ported: Ped::SetPlayAnim and Ped::SetStopAnim (the guns raised at each other, the player kneeling by Ling)
#pragma once
#include "doors.h"
#include "script/kena10_scenes.h"
#include <functional>

namespace kena02 {

class Scene : public kena10::Scene {   // cScriptSequence, with what these scenes have the player do
public:
    std::function<void()> done;
    void tick(Game& g) { g_ = &g; poll(); door_.tick(g); }
    void cancel(Game& g) { g_ = &g; door_.release(g); abandon(); }
    using kena10::Scene::turnPlayerTo;
protected:
    script::SimpleMover playerMover() const { return script::SimpleMover::OfPlayer(*g_); }
    void walkPlayer(const int32_t to[3], bool walking) const;   // Ped::SetGoTo and SetWalking
    void stopPlayer() const;                                    // Ped::ClearAllOrders
    void placePlayer(const int32_t at[3], int heading) const;
    void turnPlayer(int heading) const;
    void playerAnim(int legs, int upper) const;                 // Ped::SetPlayAnim, which holds its last frame
    void playerStopAnim() const;                                // Ped::SetStopAnim
    void finish(bool restoreCamera = false);                    // EndCutscene, then the mission goes on
    DoorHandler door_;
};

class Intro : public Scene {   // cKenA02Intro: out of the restaurant
public:
    void begin(Game& g);
};

class WeaponIntro : public Scene {   // cWeaponIntro: Ling comes in
public:
    std::function<void()> setCamera;   // +0x360
    void begin(Game& g, const script::Ped& ling);
private:
    script::Ped ling_;                 // +0x338
};

class Flirt : public Scene {   // cFlirt: she puts a pistol down
public:
    std::function<void()> setup, faceLing, makePistol;   // +0x338, +0x348, +0x358
    void begin(Game& g);
};

class WeaponOutro : public Scene {   // cWeaponOutro: Kenny looks in
public:
    std::function<void()> setup;       // +0x4A8
    void begin(Game& g, const script::Ped& ling);
    void cancel(Game& g) { Scene::cancel(g); huang_.Delete(false); }
private:
    void introSetup();
    script::Ped ling_, huang_;         // +0x470, +0x480
};

class DumpsterScene : public Scene {   // cDumpsterScene
public:
    std::function<void()> walkIn;      // +0x330
    void begin(Game& g);
};

class LingShot : public Scene {   // cLingShot, before the restaurant
public:
    std::function<void()> removeOtherLing;   // +0x378
    void begin(Game& g, const script::Ped& ling);
    void cancel(Game& g);
private:
    void introSetup(); void introEndSetup(); void lingShot(); void skipped();
    script::Ped ling_, waiter_, thug_;   // +0x328, +0x338, +0x388
    script::Area area_;                // +0x348
    int ammo_ = 0;                     // +0x35C
};

class Outro : public Scene {   // cOutro, on the roof
public:
    std::function<void()> deleteLing, setup;   // +0x388, +0x398
    void begin(Game& g, const script::VehicleType& ambulance);
    void cancel(Game& g) { Scene::cancel(g); clear(); }
private:
    void managerRunOff(); void clear();
    script::Ped paramedic_, manager_;  // +0x328, +0x338
    script::Vehicle vehicle_;          // +0x348
    script::VehicleType type_;         // +0x358
    script::Area area_;                // +0x360
};

}   // namespace kena02
