// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "script/world.h"
#include "camerafollow.h"
#include "fixedmath.h"
#include "game.h"
#include "sound.h"
#include <algorithm>
#include <cmath>

namespace script {

namespace {
int32_t fastsin(int a) { return (int32_t)(sinf((float)a * 9.587378e-05f) * 4096.f); }
}

// ---- Marker ----

struct MarkerPlace : Place {
    MarkerPlace(Game& game, int blip) : g(&game), life(game.script.life()), id(blip) {}
    ~MarkerPlace() override { if (!life.expired()) g->removeBlip(id); }
    RadarBlip* blip() const {
        if (life.expired()) return nullptr;
        for (RadarBlip& b : g->blips) if (b.id == id) return &b;
        return nullptr;
    }
    void centre(int32_t out[3]) const override {
        std::fill(out, out + 3, 0);
        const RadarBlip* b = blip();
        if (!b) return;
        if (b->onEntity) EntityRef{(EntityRef::Kind)b->onEntity, b->entity}.position(*g, out);
        else std::copy(b->pos, b->pos + 3, out);
    }
    // sPosPrimitive::Constrain: on to the sphere along the way from its centre
    bool constrain(int32_t p[3]) const override {
        const RadarBlip* b = blip();
        if (!b) return false;
        int32_t at[3], d[3];
        std::copy(b->pos, b->pos + 3, at);
        if (b->onEntity && !EntityRef{(EntityRef::Kind)b->onEntity, b->entity}.position(*g, at)) return false;
        const int32_t r = b->markerSize ? b->markerSize : ownRadius(b->marker);
        int64_t away = 0;
        for (int k = 0; k < 3; ++k) {
            d[k] = (int32_t)((uint32_t)p[k] - (uint32_t)at[k]);
            away += (int64_t)d[k] * d[k];
        }
        if (away < (int64_t)r * r) return false;
        Normalise3(d);
        for (int k = 0; k < 3; ++k)
            p[k] = (int32_t)((uint32_t)at[k] + (uint32_t)((uint64_t)((int64_t)d[k] * r) >> 12));
        return true;
    }
    // sPosPrimitive::IsInArea: a sphere, by the scale times the radius squared; never on an entity that is gone
    bool isInArea(const int32_t p[3], int32_t scale) const override {
        const RadarBlip* b = blip();
        if (!b) return false;
        int32_t at[3];
        std::copy(b->pos, b->pos + 3, at);
        if (b->onEntity && !EntityRef{(EntityRef::Kind)b->onEntity, b->entity}.position(*g, at)) return false;
        const int32_t r = b->markerSize ? b->markerSize : ownRadius(b->marker);
        const int32_t r2 = (int32_t)(uint32_t)((uint64_t)((int64_t)r * r) >> 12);
        int64_t d = 0;
        for (int k = 0; k < 3; ++k) {
            const int64_t v = (int32_t)((uint32_t)p[k] - (uint32_t)at[k]);
            d += v * v;
        }
        return (int64_t)r2 * scale >= d;
    }
    bool isFullyInArea(const int32_t p[3]) const override { return isInArea(p, 0x1000); }
    bool isFullyOutOfArea(const int32_t p[3]) const override { return !isInArea(p, 0x1000); }
    static int32_t ownRadius(int rep) {   // +0x70 as the representation's constructor leaves it
        return rep == kMarker3D ? 0x3000 : rep == kChevron ? 0x2000 : rep == kRadarOnly ? 0x1000 : 0x400;
    }
    Game* g;
    std::weak_ptr<const void> life;
    int id;
};

namespace {
void hide(RadarBlip& b) { b.spritesMade = b.radarShown = b.topShown = false; }   // iPosition::HideBlip
}

// Not ported: sRaceMarker and sDoorMarker (representations 2 and 3), whose models the port does not draw: such a
// marker is on the radar only.
Marker::Marker(Game& g, MarkerRepresentation rep, const int32_t pos[3], int32_t radius) {
    const int id = g.script.nextMarker();
    g.addBlip(pos, 0xFFFFFFFFu, id, rep);
    RadarBlip& b = g.blips.back();
    b.inWorld = rep != kRadarOnly;
    b.chevronType = rep == kChevron ? 1 : 0;
    b.markerSize = radius;
    b.longRange = false;
    place_ = std::make_shared<MarkerPlace>(g, id);
}

Marker::Marker(Game& g, MarkerRepresentation rep, EntityRef entity, int32_t radius) {
    int32_t at[3] = {0, 0, 0};
    entity.position(g, at);
    *this = Marker(g, rep, at, radius);
    SetToEntity(entity);
}

MarkerPlace* Marker::marker() const { return static_cast<MarkerPlace*>(place_.get()); }
RadarBlip* Marker::shown() const { return place_ ? marker()->blip() : nullptr; }
int Marker::blip() const { return place_ ? marker()->id : 0; }

void Marker::SetSprite(int id) {   // iPosition::SetSpriteId for the first sprite
    RadarBlip* b = shown();
    if (!b || (uint16_t)id > 0x80) return;
    hide(*b);
    b->sprite = (int16_t)(uint16_t)id;
    b->scaleTarget = 0x1000;
}
void Marker::SetSpritePalette(int palette) {
    RadarBlip* b = shown();
    if (!b || (uint32_t)palette > 0xE) return;
    hide(*b);
    b->palette = (uint8_t)palette;
}
void Marker::SetSpriteScale(int32_t scale) {
    if (RadarBlip* b = shown()) b->scaleTarget = b->spriteScale = b->spriteScaleTop = (int16_t)scale;
}
void Marker::SetLongRange(bool on) { if (RadarBlip* b = shown()) b->longRange = on; }
void Marker::SetBlip(bool on) {
    RadarBlip* b = shown();
    if (!b) return;
    b->onRadar = on;
    if (!on) hide(*b);
}
void Marker::SetRender(bool on) { if (RadarBlip* b = shown()) b->inWorld = on; }
void Marker::SetRenderTopScreen(bool on) { if (RadarBlip* b = shown()) b->topScreen = on; }
void Marker::SetColour(int colour) { if (RadarBlip* b = shown()) b->markerColour = (uint8_t)colour; }
void Marker::SetAngle(int degrees) { if (RadarBlip* b = shown()) b->markerAngle = (int16_t)(degrees * 0xB6); }
void Marker::SetRadius(int32_t radius) { if (RadarBlip* b = shown()) b->markerSize = radius; }
void Marker::SetChevronType(int type) {
    if (RadarBlip* b = shown()) if (b->marker == kChevron) b->chevronType = (uint8_t)type;
}
void Marker::SetToPosition(const int32_t pos[3]) {
    RadarBlip* b = shown();
    if (!b) return;
    b->onEntity = 0;
    std::copy(pos, pos + 3, b->pos);
}
void Marker::SetToEntity(EntityRef entity) {
    RadarBlip* b = shown();
    if (!b) return;
    b->onEntity = entity.kind;
    b->entity = entity.uid;
    if (!entity.position(*marker()->g, b->pos)) std::fill(b->pos, b->pos + 3, 0);
}

// ---- HUDImpl ----

namespace {
Marker dressed(Marker m, int palette, BlipRange range) {
    m.SetSpritePalette(palette);
    m.SetColour(palette == 7 ? 2 : palette - 5);
    m.SetRender(true);
    m.SetRenderTopScreen(true);
    m.SetLongRange(range == kLongRange);
    return m;
}
}

Marker HUDImpl::AddBlip(const int32_t pos[3], MarkerRepresentation rep, BlipRange range) const {
    return dressed(Marker(g, rep, pos), 7, range);
}
Marker HUDImpl::AddBlip(EntityRef entity, MarkerRepresentation rep, BlipRange range) const {
    return dressed(Marker(g, rep, entity), entity.kind == EntityRef::kPickup ? 0xB : 5, range);
}
void HUDImpl::SetBlipSprite(Marker& m, int sprite) const {
    m.SetSprite(sprite);
    m.SetSpriteScale(0x1000);
}
void HUDImpl::ChangeBlipRange(Marker& m, BlipRange range) const { m.SetLongRange(range == kLongRange); }
void HUDImpl::ChangeBlipStyle(Marker& m, int palette, int style, int32_t scale, bool plus) const {
    m.SetSpritePalette(palette + (plus ? 1 : 0));
    m.SetColour(palette + (plus ? -4 : -5));
    m.SetSpriteScale(scale);
    if ((uint32_t)style > 3) return;
    m.SetRender(!(style & 1));
    m.SetRenderTopScreen((3u >> style) & 1);
    m.SetBlip((3u >> style) & 1);
}

namespace {
std::u16string scriptText(const Game& g, unsigned id) {   // HUDText::GetString: the global strings, then the mission's
    if (id < 0x52F) return g.mainText((int)id);
    return g.mission ? g.mission->text((int)id) : std::u16string();
}
}

void HUDImpl::DisplayObjective(unsigned id, unsigned frames, bool clear) const {
    DisplayObjectiveWithParam(id, {}, frames, clear);
}
// cGXTFile::GetString with parameters: the two marks take the next parameter in turn, whichever they are
void HUDImpl::DisplayObjectiveWithParam(unsigned id, std::initializer_list<ObjectiveParam> params, unsigned frames,
                                        bool clear) const {
    std::u16string out;
    size_t next = 0;
    for (char16_t c : scriptText(g, id)) {
        if (c != 0xFEFE && c != 0xFEFF) { out += c; continue; }
        if (next >= params.size()) continue;
        const ObjectiveParam& p = params.begin()[next++];
        if (c == 0xFEFF) out += p.text;
        else for (char d : std::to_string(p.number)) out += (char16_t)d;
    }
    const bool inBorder = g.cutscene && (g.widescreen.dir > 0 || g.widescreen.amount == 1.f);
    g.hudText.displayObjective(out, frames, clear, inBorder, g.cutscene);
}
void HUDImpl::SetPrimaryObjective(unsigned id, bool clearObjectives) const {
    g.hudText.setPrimaryObjective(scriptText(g, id), clearObjectives);
}
bool HUDImpl::IsObjectiveBeingDisplayed() const { return g.hudText.isObjectiveBeingDisplayed(); }
void HUDImpl::DeleteQueue() const { g.hudText.deleteQueue(); }
void HUDImpl::DeleteCurrentObjective() const { g.hudText.deleteCurrentObjective(); }
void HUDImpl::DeleteQueue(unsigned id) const { g.hudText.deleteQueue(scriptText(g, id)); }
void HUDImpl::ClearHelp() const { g.hudText.clearHelp(); }
void HUDImpl::PlotGPSRoute(const int32_t to[3], bool keep, uint32_t text) const { g.gps.plot(g, to, keep, text); }
void HUDImpl::PlotGPSRoute(const int32_t to[3], bool keep, uint32_t text, uint32_t palette, const Marker& marker) const {
    int32_t at[3];
    marker.Position(at);
    g.gps.plot(g, to, keep, text, palette, at);
}
void HUDImpl::RemoveAllGPSDestinations() const { g.gps.removeAllScripted(); }
void HUDImpl::ClearAllGPSRoutes() const { g.gps.clearRoute(); }
void HUDImpl::RemoveGPSDestination(const int32_t at[3]) const { g.gps.removeScripted(at); }
void HUDImpl::ClearScriptedGPSRoute(bool all) const { g.gps.clearScripted(all); }

// ---- CameraImpl ----

bool CameraImpl::IsScreenFaded(bool first, bool second) const {
    return (first && g.screenFade.fullyFaded()) || (second && g.secondaryFade.fullyFaded());
}
bool CameraImpl::IsScreenFading(bool first, bool second) const {
    return (first && g.screenFade.fading()) || (second && g.secondaryFade.fading());
}
int CameraImpl::GetScreenBrightNess() const { return 16 - (g.screenFade.level() >> 12); }
void CameraImpl::FadeIn(int frames, bool second, bool first) const {
    if (first) g.screenFade.in(frames);
    if (second) g.secondaryFade.in(frames);
}
void CameraImpl::FadeIn(int frames, const CallBack& done, bool second, bool first) const {
    FadeIn(frames, second, first);
    gEventManager().wait(frames + 1, done);
}
void CameraImpl::FadeToBlack(int frames, bool second, bool first) const {
    if (first) g.screenFade.toBlack(frames);
    if (second) g.secondaryFade.toBlack(frames);
}
void CameraImpl::FadeToBlack(int frames, const CallBack& done, bool second, bool first) const {
    FadeToBlack(frames, second, first);
    gEventManager().wait(frames + 1, done);
}
// cCamera::Shake: the camera in use shakes
// Not ported: the shake of a sequence's camera and of the minigames' (the port's have none), and
// CameraImpl::EnableShake (nothing in the port turns the shaking off).
void CameraImpl::Shake(int32_t amplitude, int32_t decay) const {
    if (g.playerCar >= 0) g.carCam.shake(amplitude, decay);
    else g.camera.shake(amplitude, decay);
}
// Not ported: cMiniHud::OverideHudOffInCutscene (`display`: the port's HUD goes as a whole with Game::cutscene)
// Not ported: cCounter::ShowAllCounters and cHudBar::ShowAllHudBars (they go with the HUD)
// Not ported: cMiniHud::SetHealthState and cMiniHud::SetArmourState (the bars have no script-set state here)
void CameraImpl::StartCutscene(bool bars, int) const {
    if (g.playerCar >= 0) std::fill(g.cars[g.playerCar].vel, g.cars[g.playerCar].vel + 3, 0);
    g.widescreen.set(bars);
    g.cutscene = g.scriptCutscene = true;   // cPlayer::PadControl off, cPlayer::SetCutsceneRunning(true)
}
// Not ported: cCamera::RestoreCam's blend over `frames` from a sequence's camera (Game::restoreCam blends over one
// frame, and only from the minigames' camera; from any other the player's camera is back at once).
void CameraImpl::EndCutscene(int, bool restore) const {
    g.scriptCutscene = false;
    g.cutscene = g.sequence != nullptr;     // (a sequence still playing holds it until it stops)
    if (restore) g.restoreCam();
    g.widescreen.set(false);
}

// ---- WorldImpl ----

void WorldImpl::SetPedDensity(int percent) const { g.population.ped = (uint8_t)percent; }
void WorldImpl::SetCarDensity(int percent) const { g.population.car = (uint8_t)percent; }
void WorldImpl::SetGangDensity(int pedType, int peds, int vehicles) const {
    if ((unsigned)pedType >= 20) return;   // (the original writes past the table)
    g.population.type[pedType][1] = (uint8_t)peds;
    g.population.type[pedType][0] = (uint8_t)vehicles;
}
void WorldImpl::SetCopDensity(int percent) const {
    g.population.type[PopulationSettings::kCop][1] = g.population.type[PopulationSettings::kCop][0] = (uint8_t)percent;
}
void WorldImpl::SetAmbientCopPercentageMultiplier(int percent) const { g.population.ambientCop = (uint8_t)percent; }
bool WorldImpl::IsOnScreen(const int32_t pos[3], int32_t radius) const { return g.view.canSee(pos, radius); }
void WorldImpl::FreezeTime(bool on) const { g.script.timeFrozen = on; }
void WorldImpl::ForceWeather(int weather, bool now) const {
    if (now) g.weather.force(g, weather);
    else g.weather.forced = weather;
}
void WorldImpl::ReleaseWeather() const { g.weather.forced = 8; }
void WorldImpl::SetNearestSafehouseBlipped(bool on, bool secluded) const {
    g.safehouses.setNearestSafehouseBlipped(g, on, secluded);
}
void WorldImpl::SetGarageOpenForCutscene(const int32_t by[3], bool open) const {
    g.missionGarages.setOpenForCutscene(g, by, open);
}
bool WorldImpl::SetMissionGarageLocked(const int32_t by[3], bool locked) const {
    return g.missionGarages.setLocked(g, by, locked);
}
void WorldImpl::SetAllMissionGaragesLocked() const { g.missionGarages.lockAll(g); }
bool WorldImpl::SetMissionGarageCallBack(const int32_t by[3], const CallBack& done, const Vehicle& vehicle, const CallBack& closing) const {
    return g.missionGarages.setCallBack(g, by, done, vehicle, closing);
}
void WorldImpl::SetGaragesFree(bool respray, bool) const { g.scriptGarages.setFree(respray); }   // (see ScriptGarages::setFree)
// GarageManager::CreateMarkerForMissionGarage: a chevron three and a half units out from the door
Marker WorldImpl::CreateMarkerForMissionGarage(const int32_t by[3]) const {
    const int garage = g.scriptGarages.closestPhysical(by, 3);
    if (garage < 0) return {};
    // Garage::GetHeading: the heading in whole degrees; VectorForAngle takes them back to a 16-bit angle
    const int degrees = (int)((((uint32_t)(uint16_t)g.garages.heading(garage) >> 1) * 0x2D03u) >> 20);
    const int angle = (int16_t)(degrees * 0xB6);
    const int64_t dir[2] = {fastsin(angle), fastsin(angle + 0x4000)};
    int32_t at[3];
    g.garages.position(garage, at);   // (the front area's centre)
    for (int k = 0; k < 2; ++k)
        at[k] = (int32_t)((uint32_t)at[k] - (uint32_t)((uint64_t)(dir[k] * 0x3800) >> 12));
    Marker m = HUDImpl{g}.AddBlip(at, kChevron, kLongRange);
    m.SetAngle(degrees - 0xB4);
    m.SetRadius(0x5000);
    m.SetChevronType(0);
    return m;
}
EntityRef WorldImpl::CreatePickup(int type, const int32_t pos[3], int amount, int lifetime) const {
    Pickups::Pickup* p = g.pickups.add(type, pos, amount, (int16_t)lifetime);
    if (!p) return {};
    p->scriptOwned = true;
    return EntityRef::pickup(p->uid);
}
// cContextHelp::DisplayMissionHelp(item, true, true, 0xF0); item 5 has nothing to show
bool WorldImpl::DisplayMissionHelp(int item) const {
    int text = 0;
    switch (item) {
        case 4: text = 0x122; break;
        case 5: return true;
        case 6: text = 0x124; break;
        case 7: text = 0x131; break;
        case 0x13: text = 0x159; break;
        case 0x14: text = 0x15A; break;
        default: return false;
    }
    if (!g.contextHelp.displayMissionHelpKey(g, g.mainText(text), true, 0xF0, true)) return false;
    g.setHelpDisplayed(item, true);
    return true;
}

// ---- ScriptPlayer ----

// The player's own fire out and the clock stopped, and running again after it.
// Not ported: his proofs against damage and Ped::UseWeaponInSlot (his weapon put away and given back): no such state
// Not ported: cVehicle::Repair of his vehicle (the port has no repair levels)
// Not ported: ScriptPlayer::MakeAreaSafeForCutscene (fires, explosions and wrecks within 60 units; it repairs too)
void ScriptPlayer::MakeSafeForCutscene(bool on) const {
    if (on) g.fires.extinguish(Fires::Player, 0);
    WorldImpl{g}.FreezeTime(on);
}
int ScriptPlayer::GetWantedLevel() const { return g.wanted.level(); }
void ScriptPlayer::SetDisableExitCar(bool on) const { g.exitCarDisabled = on; }
int ScriptPlayer::GetMoney() const { return g.money; }
void ScriptPlayer::SetWantedMultiplier(int percent) const {
    g.wanted.setMultiplier((uint32_t)percent < 100u ? percent : 100);
}
void ScriptPlayer::SetWantedLevel(int level, bool onlyRaise, bool clearRating, bool failNoCrime) const {
    g.wanted.scriptSetLevel(level, onlyRaise, clearRating, failNoCrime);
}
uint32_t ScriptPlayer::GetVehicle() const {
    return g.playerCar >= 0 && g.playerCar < (int)g.cars.size() ? g.cars[g.playerCar].uid : 0;
}
bool ScriptPlayer::WarpIntoVehicle(uint32_t vehicle, int seat) const {   // cSeats::WarpInto
    for (::Vehicle& car : g.cars) {
        if (car.uid != vehicle) continue;
        if (seat < 0 || seat >= 4 || seat >= car.numSeats() || car.seatUser[seat] != -1) return false;
        if (g.playerCar >= 0)
            for (int& user : g.cars[g.playerCar].seatUser) if (user == -2) user = -1;
        g.task = {};
        g.task.seat = seat;
        g.finishEnter(car);
        g.task = {};
        return true;
    }
    return false;
}
void ScriptPlayer::WarpToPosition(const int32_t pos[3]) const {
    g.pullPlayerOutOfCar();
    std::copy(pos, pos + 3, g.player.pos);
    std::fill(g.player.vel, g.player.vel + 3, 0);
    g.player.placeOnGround(&g.collision);
}
void ScriptPlayer::WhenWantedLevelChanges(const CallBack& cb) const { g.playerListener.wantedChanges.add(cb); }
void ScriptPlayer::WhenWantedLevelFlashes(const CallBack& cb) const { g.playerListener.wantedFlashes.add(cb); }
void ScriptPlayer::WhenNoCrimePeriodSucceeded(const CallBack& cb) const {
    CallBack first = cb;
    first.priority = 1;
    g.playerListener.noCrimeSucceeded.add(first);
}
void ScriptPlayer::WhenRadarGoesBlue(const CallBack& cb) const { g.playerListener.radarBlue.add(cb); }
void ScriptPlayer::SetEngineSabotageStart(const CallBack& done) const { g.startEngineSabotage(done); }
void ScriptPlayer::WhenCollectsPoliceBribe(const CallBack& cb) const { g.playerListener.policeBribe.add(cb); }

void ScriptPlayer::SetIgnoredBy(bool peds, bool police) const { g.player.setIgnoredBy(peds, police); }

// ---- the cutscene ----

// Not ported: WorldImpl::SetTripTaxiAvailable (the port has no trip taxis)
// Not ported: SoundImpl::SfxIgnoreFade (the port's effects do not follow the screen's fade)
// Not ported: PDAImpl::SetControl and cPda::Enable (the PDA's keys stay live in the port's cutscenes)
// Not ported: WorldImpl::HideCurrentPlayerVehicle (EndCutscene shows it again; the port never hides it)
void StartCutscene(Game& g, bool bars, int display) {
    g.hudText.deleteQueue();
    if (bars) g.hudText.clearHelp();
    else g.hudText.switchGlobalAlignment(3, 2);
    ScriptPlayer{g}.MakeSafeForCutscene(true);
    ScriptPlayer{g}.SetIgnoredBy(true, true);
    TheSound().pedCommentsActive = false;
    GetCamera(g).StartCutscene(bars, display);
}

void EndCutscene(Game& g, int frames, bool restore) {
    ScriptPlayer{g}.MakeSafeForCutscene(false);
    ScriptPlayer{g}.SetIgnoredBy(false, false);
    TheSound().pedCommentsActive = true;
    if (!g.sequence) g.seqCamera.active = false;
    CameraFollowState::set(true);   // CameraFollowPlayer(true)
    GetCamera(g).EndCutscene(frames, restore);
    g.hudText.switchGlobalAlignment(0, 0);
}

}   // namespace script
