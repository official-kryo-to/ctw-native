// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// What a mission's script asks of the game, under the original's names: WorldImpl, HUDImpl, CameraImpl and
// ScriptPlayer, the free StartCutscene and EndCutscene, and Marker. Positions and lengths are Q12.
//
//     script::HUD(g).AddBlip(pos, script::kMarker3D);
//     script::GetCamera(g).FadeToBlack(15, process.call([this] { faded(); }));
//     script::WhenEnters(g, script::EntityRef::player(), area, process.call([this] { arrived(); }));   // area.h
//
// Not ported: WorldImpl::SetAmbientTrucksEnabled, WorldImpl::SetAmbientAccidentEnabled and
// WorldImpl::SetEnableAmbientCriminal (the port has none of the three ambient systems they switch), Meter (cHudBar's
// layout, colour tables and drawing are not in the port) and
// cContextHelp::SuppressContextHelp (it only holds back the context hints, which the port does not show).
#pragma once
#include "script/area.h"
#include <initializer_list>
#include <string>

struct RadarBlip;

namespace script {

class Vehicle;

enum MarkerRepresentation {   // eMarkerRepresentation
    kPosition = 0, kMarker3D = 1, kRaceMarker = 2, kDoorMarker = 3, kRadarOnly = 4, kChevron = 5
};
enum BlipRange { kShortRange = 0, kLongRange = 1 };   // eBlipRange

// Marker: a Location whose iPosition also shows itself, as a RadarBlip of Game::blips. Copies share it, and it goes
// with the last of them (or Delete). Every setter does nothing on an empty one.
class Marker : public Location {
public:
    Marker() = default;
    // Marker::Marker(representation, where, radius); radius 0 leaves the representation's own
    Marker(Game& g, MarkerRepresentation rep, const int32_t pos[3], int32_t radius = 0);
    Marker(Game& g, MarkerRepresentation rep, EntityRef entity, int32_t radius = 0);
    void SetSprite(int id);              // the first sprite; above 0x80 it stays as it is
    void SetSpritePalette(int palette);  // above 0xE it stays as it is
    void SetSpriteScale(int32_t scale);
    void SetLongRange(bool on);
    void SetBlip(bool on);               // on the radar
    void SetRender(bool on);             // in the world
    void SetRenderTopScreen(bool on);
    void SetColour(int colour);
    void SetAngle(int degrees);
    void SetRadius(int32_t radius);
    void SetChevronType(int type);       // chevrons only
    void SetToPosition(const int32_t pos[3]);
    void SetToEntity(EntityRef entity);  // it follows the entity, and is at the origin once that is gone
    int blip() const;                    // its id among Game::blips, 0 for an empty one
private:
    struct MarkerPlace* marker() const;
    RadarBlip* shown() const;
};

struct ObjectiveParam {   // what DisplayObjectiveWithParam puts into its text: 0xFEFF takes text, 0xFEFE number
    std::u16string text;
    uint16_t number = 0;
    ObjectiveParam(std::u16string s) : text(std::move(s)), number(text.empty() ? (uint16_t)0 : (uint16_t)text[0]) {}
    ObjectiveParam(int n) : number((uint16_t)n) { if (number) text.assign(1, (char16_t)number); }
};

struct HUDImpl {
    Game& g;
    Marker AddBlip(const int32_t pos[3], MarkerRepresentation rep, BlipRange range = kLongRange) const;
    Marker AddBlip(EntityRef entity, MarkerRepresentation rep, BlipRange range = kLongRange) const;
    void SetBlipSprite(Marker& m, int sprite) const;
    void ChangeBlipRange(Marker& m, BlipRange range) const;
    // style 0 shown everywhere, 1 on the radar only, 2 in the world only, 3 nowhere; above 3 as it was
    void ChangeBlipStyle(Marker& m, int palette, int style, int32_t scale = 0x1000, bool plus = false) const;
    // a text id of e_main.gxt, or from 0x52F on one of the running mission's
    void DisplayObjective(unsigned id, unsigned frames = 0xD2, bool clear = true) const;
    void DisplayObjectiveWithParam(unsigned id, std::initializer_list<ObjectiveParam> params, unsigned frames = 0xD2,
                                   bool clear = true) const;
    void SetPrimaryObjective(unsigned id, bool clearObjectives = true) const;   // the brief's, not on screen
    bool IsObjectiveBeingDisplayed() const;
    void DeleteQueue() const;
    void DeleteCurrentObjective() const;
    void DeleteQueue(unsigned id) const;   // that text alone
    void ClearHelp() const;
    void PlotGPSRoute(const int32_t to[3], bool keepRoute, uint32_t text = 0x4D) const;
    void PlotGPSRoute(const int32_t to[3], bool keepRoute, uint32_t text, uint32_t palette, const Marker& marker) const;
    void RemoveAllGPSDestinations() const;   // the route shown stays
    void ClearAllGPSRoutes() const;          // the route shown goes, the destinations stay
    void RemoveGPSDestination(const int32_t at[3]) const;
    void ClearScriptedGPSRoute(bool removeDestinations) const;
};
inline HUDImpl HUD(Game& g) { return {g}; }

// The original draws two screens and fades each: the last flag is the first screen, the one the game shows.
struct CameraImpl {
    Game& g;
    bool IsScreenFaded(bool first, bool second) const;
    bool IsScreenFading(bool first, bool second) const;
    int GetScreenBrightNess() const;   // 0 black .. 16 clear
    // the callback comes frames + 1 frames on (TimerImpl::Wait), not from the fade's own end
    void FadeIn(int frames, bool second = false, bool first = true) const;
    void FadeIn(int frames, const CallBack& done, bool second = false, bool first = true) const;
    void FadeToBlack(int frames, bool second = false, bool first = true) const;
    void FadeToBlack(int frames, const CallBack& done, bool second = false, bool first = true) const;
    void Shake(int32_t amplitude, int32_t decay) const;   // amplitude 0 ends it
    void StartCutscene(bool bars, int display) const;     // the camera's own part of the free functions below
    void EndCutscene(int frames, bool restore) const;
};
inline CameraImpl GetCamera(Game& g) { return {g}; }

struct WorldImpl {
    Game& g;
    void SetPedDensity(int percent) const;
    void SetCarDensity(int percent) const;
    void SetGangDensity(int pedType, int peds, int vehicles) const;
    void SetCopDensity(int percent) const;
    void SetAmbientCopPercentageMultiplier(int percent) const;
    bool IsOnScreen(const int32_t pos[3], int32_t radius) const;
    void FreezeTime(bool on) const;
    void ForceWeather(int weather, bool now) const;
    void ReleaseWeather() const;
    void SetNearestSafehouseBlipped(bool on, bool secludedOnly) const;
    void SetGarageOpenForCutscene(const int32_t by[3], bool open) const;
    bool SetMissionGarageLocked(const int32_t by[3], bool locked) const;   // false: no mission garage there
    void SetAllMissionGaragesLocked() const;
    // For the garage while he is near it (false: he is not): `closing` once he is inside, `done` once `vehicle`, the only
    // one it then takes, stands in it and the door is shut (or held open by SetGarageOpenForCutscene)
    bool SetMissionGarageCallBack(const int32_t by[3], const CallBack& done, const Vehicle& vehicle, const CallBack& closing) const;
    void SetGaragesFree(bool respray, bool bomb) const;
    Marker CreateMarkerForMissionGarage(const int32_t by[3]) const;        // empty: there is none
    EntityRef CreatePickup(int type, const int32_t pos[3], int amount, int lifetime = -1) const;   // kNone: none made
    bool DisplayMissionHelp(int item) const;   // eHelpItems
};
inline WorldImpl World(Game& g) { return {g}; }

struct ScriptPlayer {
    Game& g;
    void MakeSafeForCutscene(bool on) const;
    void SetIgnoredBy(bool peds, bool police) const;   // nobody attacks him; the police neither chase nor arrest him
    int GetWantedLevel() const;
    int GetMoney() const;
    void SetWantedMultiplier(int percent) const;   // at most 100
    void SetWantedLevel(int level, bool onlyRaise, bool clearRating, bool failNoCrime) const;
    // his Ped's: the seat must be free and the vehicle have it (he leaves the one he is in); false otherwise
    bool WarpIntoVehicle(uint32_t vehicle, int seat) const;
    void WarpToPosition(const int32_t pos[3]) const;   // out of his vehicle, on the ground there
    uint32_t GetVehicle() const;                       // its uid, 0 on foot
    void WhenWantedLevelChanges(const CallBack& cb) const;
    void WhenWantedLevelFlashes(const CallBack& cb) const;       // every frame of a no-crime period
    void WhenNoCrimePeriodSucceeded(const CallBack& cb) const;   // ahead of the two above
    void WhenRadarGoesBlue(const CallBack& cb) const;
    void WhenCollectsPoliceBribe(const CallBack& cb) const;
    void SetEngineSabotageStart(const CallBack& done) const;   // the minigame (enginesabotage.h), in his vehicle
    void SetDisableExitCar(bool on) const;         // he cannot get out of his vehicle
};

void StartCutscene(Game& g, bool bars, int display = 0);   // eHudCutsceneDisplay
void EndCutscene(Game& g, int frames, bool restore);

}   // namespace script
