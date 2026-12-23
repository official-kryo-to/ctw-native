// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "pickups.h"
#include "game.h"
#include "random.h"
#include "sound.h"
#include "trails.h"
#include "lightning.h"
#include "particles.h"
#include "random.h"
#include "gfx/assets.h"
#include "world/worldrenderer.h"
#include <cstddef>
#include <glad/gl.h>
#include <algorithm>
#include <cmath>

namespace {
// cPickupManager::AddPickup's switch: the sprite (ePickupTexture) and colour of each pickup type it creates
struct TypeInfo { int8_t texture; uint16_t colour; };
TypeInfo typeInfo(int type) {
    switch (type) {
    case Pickups::Health: return {1, 0x2C0};
    case Pickups::Armour: return {2, 0x7C00};
    case Pickups::Bribe: return {3, 0x3FF};             // cPickupBribe::cPickupBribe
    case 4: return {0x12, 0x7FFF};   case 5: return {9, 0x7FFF};     case 6: return {0xE, 0x7FFF};
    case 7: return {4, 0x7FFF};      case 8: return {0x19, 0x7FFF};  case 9: return {0x1A, 0x7FFF};
    case 10: return {5, 0x7FFF};     case 11: return {0x1B, 0x7FFF}; case 12: return {6, 0x7FFF};
    case 13: return {0x1C, 0x7FFF};  case 14: return {0x1D, 0x7FFF}; case 15: return {7, 0x7FFF};
    case 16: return {0x1E, 0x7FFF};  case 17: return {8, 0x7FFF};    case 18: return {0x13, 0x7FFF};
    case 19: return {0xA, 0x7FFF};   case 20: return {0xB, 0x7FFF};  case 21: return {0xC, 0x7FFF};
    case 22: return {0x1F, 0x7FFF};  case 23: return {0x20, 0x7FFF}; case 24: return {0x10, 0x7FFF};
    case Pickups::NiteStick: return {0x10, 0x7FFF};
    case Pickups::Tazer: return {0x21, 0x7FFF};
    case Pickups::RandomStuff: return {0xF, 0x7FFF};    // cPickupRandomStuff::cPickupRandomStuff (AddPickup type 33)
    case Pickups::Generic: return {3, 0x440E};          // AddPickup type 35 / AddGenericPickup's default sprite
    // LuckLion (type 34) is handled by its own, unported class (prop, particles, ManagedRender); it is not created here.
    default: return {-1, 0};
    }
}
// the weapon each weapon pickup gives. In the original each weapon pickup is its own class whose 8-byte Collect
// tail-calls cBaseWeaponPickup::GiveStuff with a fixed eWeaponType; the port folds all of them into this table and
// the single GiveStuff reconstruction in collect() below.
constexpr int8_t kPickupWeapon[32] = {0, 0, 0, 0, 2, 3, 4, 5, 7, 6, 8, 9, 10, 11, 12, 13,
                                      14, 15, 16, 17, 20, 21, 22, 23, 18, 0, 0, 0, 0, 0, 1, 19};
int fastsin(int a) { return (int)(sinf((float)a * 9.587378e-05f) * 4096.f); }
// CMatrix43::MakeRotation(x, y, z) as the original builds it: on the diagonal the sum of two cosines
void makeRotation(int16_t m[9], int16_t x, int16_t y, int16_t z) {
    const int cx = fastsin(x + 0x4000), sx = fastsin(x), cy = fastsin(y + 0x4000), sy = fastsin(y);
    const int cz = fastsin(z + 0x4000), sz = fastsin(z);
    m[0] = (int16_t)(cz + cx); m[1] = (int16_t)-sz; m[2] = (int16_t)-sx;
    m[3] = (int16_t)sz; m[4] = (int16_t)(cz + cy); m[5] = (int16_t)-sy;
    m[6] = (int16_t)sx; m[7] = (int16_t)sy; m[8] = (int16_t)(cy + cx);
}
int cellKey(const int32_t pos[3]) {
    int cx, cy;
    Collision::cellOfPos(pos[0], pos[1], cx, cy);
    return cx * 100 + cy;
}
int atan2Turn(int32_t y, int32_t x) {   // ATan2(cFixed, cFixed): atan2f x 10430 (FCVTZS), clamped to a short
    const int v = (int)(atan2f((float)y, (float)x) * 10430.f);
    return std::max(std::min(v, 0x7FFF), -0x8000);
}
constexpr int kSearchHelp = 0x36E;               // the global text the dumpster's help box shows
constexpr int kMission3B3 = 39;   // mission 0x3B3's place (InitaliseMissionStructure adds it 40th)
constexpr uint32_t kPropOwner = 0x80000000u;     // the props' runtime collision shapes: kPropOwner | key
}

int Pickups::weaponFromType(int type) { return type >= 0 && type < 32 ? kPickupWeapon[type] : 0; }

int Pickups::typeFromWeapon(int weapon) {   // cPickupManager::AddDroppedWeapon's switch
    for (int t = 0; t < 32; ++t)
        if (weapon > 0 && kPickupWeapon[t] == weapon) return t;
    return -1;
}

Pickups::Pickups() {   // cPickupManager::cPickupManager
    reset();
}

void Pickups::reset() {   // cPickupManager::Reset (and the pickups of the old game going away)
    for (const Pickup& p : pickups_) destroyed(p);
    pickups_.clear();
    while (!props_.empty()) destroyProp(props_.back().key);   // (the old game's sectors go)
    cells_.clear();
    for (Collected& c : collected_) c = Collected{};
    allowMelee = allowMoney = true;   // +0x191
    dumpstersLocked = true;           // +0x190 (both bytes 1, one STRH)
    lionReset();
}

// cDynamicPropManager::CreateDynamicProp(model, player: the entity's +0x74, AssociateWithPlayer), and the callers'
// SetRotation(0, 0, heading) and SetPos(pos) through the prop's vtable: a prop of its definition at that heading (cPhysical::SetRotation's MakeRotationZ gives the
// forward row (sin, cos), as cPhysical::SetHeading does for the map's props, so it is drawn and collides as they are:
// its definition's shapes, fixed, the way the port keeps the map's props).
// Not ported: the rest of the cDynamicProp CreateDynamicProp makes (its cPhysical body, Damage, ProcessAlways,
// SetUpLights, SetupDynamimcPropData): the port makes no free-standing dynamic props. (cell: the port's sector the prop
// streams with.)
uint32_t Pickups::createProp(Game& g, int model, int cell, const int32_t pos[3], int16_t heading) {
    DumpsterProp d{nextProp_++, cell, {(uint16_t)model, 0, heading, 0, pos[0], pos[1], pos[2]}};
    // (+0x6E | 0x100: the player's sensor cone does not target it)
    Collision::RuntimeShapes shapes;
    g.props.shapes(d.prop, shapes.boxes, shapes.cyls, shapes.meshes);
    propCollision_ = &g.collision;
    g.collision.setRuntimeShapes(kPropOwner | d.key, std::move(shapes));
    props_.push_back(d);
    return d.key;
}

void Pickups::destroyProp(uint32_t key) {   // cDynamicProp::Destroy: it leaves the world
    auto it = std::find_if(props_.begin(), props_.end(), [key](const DumpsterProp& d) { return d.key == key; });
    if (it == props_.end()) return;
    if (propCollision_) propCollision_->removeRuntimeShapes(kPropOwner | key);
    props_.erase(it);
}

// cBasePickup::SetAsDumpster(heading): +0xCA set, the prop (model 0xC8 for type 33, else 0x3F) for the pickup's +0x74
// (its player) and +0x98 weak to it, the heading at +0xC4, the prop's +0x6E | 0x100; for a script pickup (+0xC9) also
// +0x4F4 = 0x1F and +0x4E8 | 0x200 (the map's dumpsters are not script pickups); then SetRotation(0, 0, heading) and
// SetPos(the pickup's position).
void Pickups::setAsDumpster(Game& g, Pickup& p, int16_t heading) {
    p.dumpster = true;
    p.prop = createProp(g, p.type == Dumpster ? 0xC8 : 0x3F, p.cell, p.pos, heading);
    p.heading = (uint16_t)heading;
}

// cBasePickup::IsPlayerNearDumpster: gPlayers[0] (the player, cPlayer +0x50) within 4 units across (x unsigned, y and
// z by the vector compare against xmmword_468CA0: -0x4001 < dy < 0x4001, -0x8001 < dz < 0x8001) and in front of the
// dumpster: (heading + ATan2(player x - x, y - player y) - 0x4000) & 0xFFFF above 0x8000. Then the same for gPlayers[1],
// which the port does not have (one cPlayer), so it is 2: nobody.
int Pickups::nearDumpster(const Game& g, const Pickup& p) const {
    int32_t at[3];
    g.focus(at);
    const int32_t dx = (int32_t)((uint32_t)p.pos[0] - (uint32_t)at[0]);
    if ((uint32_t)dx + 0x4000u > 0x8000u) return 2;
    const int32_t dy = (int32_t)((uint32_t)p.pos[1] - (uint32_t)at[1]);
    const int32_t dz = (int32_t)((uint32_t)p.pos[2] - (uint32_t)at[2]);
    if (!(dy > -0x4001 && dz > -0x8001 && dy < 0x4001 && dz < 0x8001)) return 2;
    const int a = atan2Turn((int32_t)(0u - (uint32_t)dx), dy);
    if (((uint32_t)p.heading + (uint32_t)a - 0x4000u & 0xFFFFu) > 0x8000u) return 0;
    return 2;
}

// cBasePickup::Process in state 0 for a dumpster (+0xCA). Collected by the search (+0xCE, SetAsDumpsterCollected):
// +0xCE cleared and the pickup's Collect(+0xCC), counted as taken (+0x38) as a touch's is. Else nobody near
// (IsPlayerNearDumpster 2): a script pickup (+0xC9) not hidden (+0x38 clear) goes, +0xC0 = 4 (no fade: it is a
// dumpster). The player near: nothing while a search runs (gDumpsterManager +0) or the dumpsters are locked
// (gPickupManager +0x190). With the player (gPlayers[id]) neither arrested nor dead (+0x1108 bit 31), on foot
// (cPed::Vehicle), the dumpster's prop there (+0x98), no trip skip offered, no replay message and no taxi trip (the port
// has neither of these two) and not getting into a car (IsOn<cGetInVehiclePlayer> on thread 0): in control
// (cPlayer::IsInControl, +0x118B: EnableControls, off in a cutscene here) with the help box touched (HUDText::IsTextBoxBeingTouched), he turns
// to the dumpster (cPed::SetHeading(the prop's cEntity::Heading)), no touch is required any more
// (SetTextBoxTouchedRequired(false)) and the search starts (cDumpsterManager::LaunchDumpster for him, at the pickup);
// otherwise the help: the help showing is 0x36E (UnicodeStrcmp with the global text): ResetCurrentHelpTimer; else
// DisplayHelp(0x36E, font 0, 10 frames, shown now, the queue cleared; no callback, a cPersistentCallBack of no script)
// and its box must be touched (SetTextBoxTouchedRequired(true)). Not in front of it: the help 0x36E showing is deleted.
// (cPlayer::ControlWrapper is called and its result not used.)
// With the help shown, cIPhonePad::ActivateControllerInstructions(1, 5.0): the picture of the buttons that touch the box.
// Not ported: cEventManager::Event of the pickup's script listeners (+0x80) when Collect leaves it in a state other than
// 0 (no script in the port listens to a pickup).
void Pickups::dumpsterFrame(Game& g, Pickup& p) {
    if (p.collectNow) {
        p.collectNow = false;
        if (collect(g, p)) ++p.hidden;   // (vtable +0x280 Collect(+0xCC); +0x208 OnReferenced on the first)
        return;
    }
    if (nearDumpster(g, p) == 2) {
        if (p.scriptOwned && !p.hidden) p.state = 4;
        return;
    }
    if (g.dumpsters.launched || dumpstersLocked) return;
    const std::u16string text = g.mainText(kSearchHelp);
    auto showing = [&] {
        const std::u16string* help = g.hudText.currentHelp();
        return help && *help == text;
    };
    const bool gettingIn = g.task.op == Game::CarTask::GotoDoor || g.task.op == Game::CarTask::OpenDoor ||
                           g.task.op == Game::CarTask::SlideIn;
    if (g.player.dead || g.arrested() || g.playerCar >= 0 || !p.prop || gettingIn || g.tripSkip.displaying()) {
        if (showing()) g.hudText.deleteCurrentHelp();
        return;
    }
    if (!g.cutscene && g.hudText.isTextBoxBeingTouched()) {
        g.player.setHeading((int16_t)p.heading);
        g.hudText.setTextBoxTouchedRequired(false);
        int32_t at[3];
        g.focus(at);
        g.dumpsters.launch(*this, 0, p.uid, p.pos, at, g.frame);
        return;
    }
    if (showing()) {
        g.hudText.resetCurrentHelpTimer();
        return;
    }
    g.hudText.displayHelp(text, 0xA, true, true);
    g.controllerInstructions.activate(ControllerInstructions::SearchDumpster, 5.f, OS_TimeAccurate());
    g.hudText.setTextBoxTouchedRequired(true);
}

Pickups::Pickup* Pickups::find(uint32_t uid) {
    for (Pickup& p : pickups_)
        if (uid && p.uid == uid) return &p;
    return nullptr;
}

const Pickups::Pickup* Pickups::find(uint32_t uid) const {
    return const_cast<Pickups*>(this)->find(uid);
}

void Pickups::clear(const std::function<bool(const int32_t pos[3])>& inside) {
    pickups_.erase(std::remove_if(pickups_.begin(), pickups_.end(), [&](const Pickup& p) {
        const bool gone = !p.scriptOwned && !p.hidden && inside(p.pos);
        if (gone) destroyed(p);
        return gone;
    }), pickups_.end());
}

// The old prop (its +0x4F4 = 0x1F and +0x4E8 bit 9 cleared, then Destroy(false, false) through vtable +0x48) goes and
// CreateDynamicProp(model, the pickup's +0x74 player) takes its place: +0x6E | 0x100, a script pickup's +0x4F4 0x1F and
// +0x4E8 | 0x200, then SetMatrix (vtable +0x88) to the old one's matrix (+0x3C..+0x5B): its position and heading.
void Pickups::swapDumpsterProp(Game& g, Pickup& p, int model) {
    auto it = std::find_if(props_.begin(), props_.end(), [&](const DumpsterProp& d) { return d.key == p.prop; });
    int32_t at[3] = {p.pos[0], p.pos[1], p.pos[2]};
    int16_t heading = (int16_t)p.heading;
    if (it != props_.end()) {
        at[0] = it->prop.x; at[1] = it->prop.y; at[2] = it->prop.z;
        heading = it->prop.heading;
        destroyProp(p.prop);
    }
    p.prop = createProp(g, model, p.cell, at, heading);
}

// cBasePickup::CloseDumpster: a dumpster's closed prop (0xC8 for type 33, else 0x3F) back in place of the open one; an
// opened pickup (state 3) with no respawn time (+0xC2 0 or less) is a pickup again (state 0)
void Pickups::closeDumpster(Game& g, Pickup& p) {
    if (!p.dumpster) return;
    swapDumpsterProp(g, p, p.type == Dumpster ? 0xC8 : 0x3F);
    if (p.timer <= 0 && p.state == 3) p.state = 0;
}

void Pickups::lionReset() {   // cPickupLuckLion::Reset: no trails, the swirl from the start, no lion collected
    lionCollectDelay_ = 0x1E;
    lionTrailIds_[0] = lionTrailIds_[1] = lionTrailIds_[2] = -1;
    lionSwirlAngle_ = 0;
    lionCollectedOne_ = 0xFF;   // (bCollecting is left as it is)
}

EnergyEmitter* Pickups::lionEmitter() const {   // gLionEmitter, a weak pointer: none once the emitter is gone
    return lionEmitter_ && TheParticles().contains(lionEmitter_) ? lionEmitter_ : nullptr;
}

void Pickups::releaseLionTrails() {   // ReleaseTrail of each of gLionTrailIDs (-1 is none), then 0xFF
    for (int8_t& id : lionTrailIds_) {
        TheTrails().release(id);
        id = -1;
    }
}

// The pickup's destructor. A luck lion's releases the lions' trails and sets gLionCollectDelay back to 0x1E;
// cBasePickup's then drops the weak pointers to it, so the trails it owns are free again. (The statue is an entity of
// the lion's sector, which goes with it.)
// Not ported: CWaterCannons::RemoveAnyAudioEntitys of the lion's audio id (+0x72): the port has no CWaterCannons pool
// (see collectingFrame).
void Pickups::destroyed(const Pickup& p) {
    if (p.dumpster && (p.scriptOwned || p.state != 4)) destroyProp(p.prop);   // cBasePickup::Destroy's, for a dumpster
    if (p.type != LuckLion) return;
    releaseLionTrails();
    lionCollectDelay_ = 0x1E;
    TheTrails().forgetEntity(p.uid);
}

// AddPickup's case 34, the lion's constructor: cBasePickup(pos, 0x22, colour 0x7FE0, texture 0xF), the id (+0xD1, the
// amount) and +0xD2 clear. The lion whose id is the save game's code section +0xC1 or +0xC2 (compared as signed bytes)
// gets the statue: CreateDynamicProp(model 0xCD, the lion's +0x74), its proof bit +0x6E | 0x100 (the player's sensor
// cone does not target it), the lion's weak pointer +0x98 to it, then through its vtable SetRotation(0, 0, 0), SetPos(the
// lion's position) and SetMatrix(MakeScale(0x1000) at the lion's position). Every lion releases the lions' trails, sets
// gLionCollectDelay to 0x1E and starts the swirl from 0.
// Not ported: the body cDynamicPropManager::CreateDynamicProp gives the statue (cPhysical collision, cDynamicProp::Damage,
// ProcessAlways, SetUpLights, cDynamicPropManager::SetupDynamimcPropData): the port makes no free-standing dynamic
// props; the statue is its model drawn at its matrix, as the port's script props are.
// Then a cParticleEmitterEnergy at the lion's position (0x110 bytes of the particle emitter pool, 6), which gLionEmitter
// points to.
Pickups::Pickup* Pickups::addLion(Game& g, const int32_t pos[3], int id) {
    const uint8_t* code = g.saveGame.codeSection();
    const bool statue = (int8_t)id == (int8_t)code[0xC1] || (int8_t)id == (int8_t)code[0xC2];
    Pickup* p = add(LuckLion, pos, id, -1);
    if (p) {
        p->lionId = (uint8_t)id;
        if (statue) {
            p->statue = p->statueShown = true;
            p->statueScale = 0x1000;
            lionEmitter_ = TheParticles().add<EnergyEmitter>(pos);
        }
    }
    releaseLionTrails();
    lionCollectDelay_ = 0x1E;
    lionSwirlAngle_ = 0;
    return p;
}

// cPickupManager::AddPickup: allocate the pickup and run its cBasePickup / subclass constructor
Pickups::Pickup* Pickups::add(int type, const int32_t pos[3], int amount, int16_t lifetime, bool mission0x3B3Passed) {
    if (freeSlots() <= 4) forceFree();   // (it goes once it has faded; the port never exceeds the pool)
    if (freeSlots() <= 0) return nullptr;
    // without melee pickups (AllowMeleePickups(false)) the second jump table leaves out the four melee weapons
    if (!allowMelee && (type == 4 || type == 5 || type == 6 || type == NiteStick)) return nullptr;
    Pickup p;
    if (type == Money) {   // cPickupMoney::cPickupMoney: the blue dollar for more than $99
        p.texture = amount > 99 ? 0x22 : 0;
        p.colour = 0x3E0;
    } else if (type == LuckLion) {   // (addLion's)
        p.texture = 0xF;
        p.colour = 0x7FE0;
    } else if (type == Dumpster) {
        // cPickupRandomStuff::cPickupRandomStuff(pos, player): cBasePickup(pos, 0x21, colour 0x7FFF, texture 0xF) with no
        // amount or lifetime; +0xD4 = Rand32NonCritical(10), drawn again while it is 9 and mission 0x3B3 is not passed
        p.texture = 0xF;
        p.colour = 0x7FFF;
        amount = 0;
        lifetime = -1;
        do p.randomStuff = Rand32NonCritical(0xA);
        while (p.randomStuff == 9 && !TheGame().saveGame.isMissionPassed(kMission3B3));
        p.randomType = (int)p.randomStuff;   // MERGE: our fork's randomType is the same +0xD4 value as upstream's randomStuff
    } else {
        const TypeInfo info = typeInfo(type);
        if (info.texture < 0) return nullptr;
        p.texture = info.texture;
        p.colour = info.colour;
        // only cPickupBribe's constructor sets +0xCD; RandomStuff and Generic keep cBasePickup's default (false)
        p.inVehicle = type == Bribe;
    }
    p.uid = nextUid_++;
    p.type = type;
    std::copy(pos, pos + 3, p.pos);
    p.amount = amount;
    p.timer = (type == Bribe || type == RandomStuff || type == Generic) ? -1 : lifetime;
    p.cell = cellKey(pos);
    // MERGE-FLAG: our fork re-rolled randomType here using the mission0x3B3Passed argument; upstream's Dumpster branch
    // above already draws the value (checking the live save) and we mirror it into randomType, so this argument is now
    // vestigial. Kept in the signature for API compatibility with any caller that still passes it.
    (void)mission0x3B3Passed;
    pickups_.push_back(p);
    return &pickups_.back();
}

Pickups::Pickup* Pickups::addGeneric(const int32_t pos[3], uint16_t colour, int texture, int amount) {   // cPickupManager::AddGenericPickup
    if (freeSlots() <= 0) return nullptr;
    Pickup p;
    p.uid = nextUid_++;
    p.type = Generic;   // cBasePickup::cBasePickup(pos, 0x23, colour, texture, amount): no +0xCD, so inVehicle stays false
    p.texture = texture;
    p.colour = colour;
    std::copy(pos, pos + 3, p.pos);
    p.amount = amount;
    p.timer = -1;
    p.cell = cellKey(pos);
    pickups_.push_back(p);
    return &pickups_.back();
}

Pickups::Pickup* Pickups::addDroppedMoney(int amount, const int32_t pos[3]) {   // cPickupManager::AddDroppedMoney
    if (isRunningLow()) return nullptr;   // cPickupManager::IsRunningLowOnPickups
    const int32_t at[3] = {pos[0], pos[1], pos[2] + 0x1800};
    return add(Money, at, amount, 0x3E8);
}

// The script's generic-pickup factory: base type 0x23, requested texture/colour, no lifetime, script-owned.
// Not ported: the shared game-pool allocation/exhaustion path (the port uses native pickup storage).
Pickups::Pickup* Pickups::addGeneric(const int32_t pos[3], int texture, uint16_t colour) {
    if (freeSlots() <= 0) return nullptr;
    Pickup p;
    p.uid = nextUid_++; p.type = Generic; p.texture = texture; p.colour = colour;
    p.scriptOwned = true; p.cell = cellKey(pos);
    std::copy(pos, pos+3, p.pos);
    pickups_.push_back(p);
    return &pickups_.back();
}

Pickups::Pickup* Pickups::addDroppedWeapon(int weapon, const int32_t pos[3]) {   // cPickupManager::AddDroppedWeapon
    if (isRunningLow()) return nullptr;   // cPickupManager::IsRunningLowOnPickups
    const int type = typeFromWeapon(weapon);
    if (type < 0 || (!allowMelee && weapon >= 1 && weapon <= 4)) return nullptr;
    const int32_t at[3] = {pos[0], pos[1], pos[2] + 0x1000};
    return add(type, at, std::max(Weapons_Ok() ? Weapons_Info(weapon).pickupAmmo : 0, 0), 0x3E8);
}

bool Pickups::forceFree() {   // cPickupManager::ForceFreePickup: the active dropped pickup with the least time left
    Pickup* best = nullptr;
    for (Pickup& p : pickups_)
        if (p.state == 0 && p.timer != -1 && (!best || p.timer < best->timer)) best = &p;
    if (!best) return false;
    setState(*best, 4);
    return true;
}

void Pickups::setState(Pickup& p, uint8_t state) {   // cBasePickup::SetState
    p.state = state;
    if (p.dumpster) return;   // (+0xCA: a dumpster does not fade)
    if ((state == 4 || state == 1) && !p.fade) p.fade = 1;
}

// cPickupManager::AddToAmbientCollectedList -> cCollectedAmbientPickupStore::AddToList
bool Pickups::addToCollected(const Pickup& p) {
    Collected* slot = nullptr;
    for (Collected& c : collected_) if (!c.active) { slot = &c; break; }
    if (!slot) {   // full: the entry with the least time left makes way
        for (Collected& c : collected_) if (!slot || c.timer < slot->timer) slot = &c;
        if (!slot) return false;
    }
    *slot = {p.pos[0], p.pos[1], (uint8_t)p.type, true, p.timer};
    return true;
}

// cPickupManager::LoadPickupGridCell: each placement of the sector. One with flag 0x40 needs the story flags (the save
// game's script section, GetScriptSectionOfSaveGame, +0x64 & 0x3000; clear in a new game). One the collected list holds (the same x, y and type)
// is not made again; in a dumpster (flag 0x80) it leaves the open dumpster, CreateDynamicProp(0xC9 for type 33, else
// 0x50) with +0x6E | 0x100, SetRotation(0, 0, parameter x 0x38E) and SetPos. Otherwise AddPickup(type, the position, the
// amount, no lifetime, the player), and one of type 33 or with flag 0x80 SetAsDumpster(parameter x 0x38E).
void Pickups::loadCell(Game& g, int cx, int cy) {
    const auto* placements = g.collision.pickups(cx, cy);
    if (!placements) return;
    const uint8_t* script = g.saveGame.data() + SaveGame::kScript;
    const uint32_t story = (uint32_t)script[0x64] | (uint32_t)script[0x65] << 8 | (uint32_t)script[0x66] << 16 |
                           (uint32_t)script[0x67] << 24;
    for (const Collision::PickupPlacement& d : *placements) loadPlacement(g, d, cx * 100 + cy, story & 0x3000);
}

void Pickups::loadPlacement(Game& g, const Collision::PickupPlacement& d, int cell, uint32_t story) {
    if (d.flags & 0x40 && !story) return;
    const int type = d.flags & 0x3F;
    const int16_t heading = (int16_t)(d.param * 0x38E);   // (MUL, then a short)
    bool taken = false;
    for (const Collected& c : collected_)
        taken |= c.active && c.x == d.x && c.y == d.y && c.type == type;
    const int32_t at[3] = {d.x, d.y, d.z};
    if (taken) {
        if (d.flags & 0x80) createProp(g, type == Dumpster ? 0xC9 : 0x50, cell, at, heading);
        return;
    }
    Pickup* p = type == LuckLion ? addLion(g, at, d.amount) : add(type, at, d.amount, -1);
    if (!p) return;
    p->ambient = true;
    if (type == Dumpster || d.flags & 0x80) setAsDumpster(g, *p, heading);
}

int Pickups::touching(const Game& g, const Pickup& p) const {   // cBasePickup::IsTouchingPlayer
    if (g.player.dead || g.arrested()) return 2;
    const bool inVehicle = g.playerCar >= 0;
    if (inVehicle && !p.inVehicle) return 2;
    int32_t at[3];
    g.focus(at);
    // on foot: 2 units across and 4 up (xmmword_466F70); from a vehicle twice that (xmmword_468CA0)
    const int32_t reach = inVehicle ? 0x4000 : 0x2000, height = inVehicle ? 0x8001 : 0x4001;
    const int32_t dx = at[0] - p.pos[0], dy = at[1] - p.pos[1], dz = at[2] - p.pos[2];
    if ((uint32_t)(dx + reach) > (uint32_t)(2 * reach)) return 2;
    if (dy <= -reach - 1 || dy >= reach + 1 || dz <= -height || dz >= height) return 2;
    return 0;
}

bool Pickups::collect(Game& g, Pickup& p) {   // cBasePickup::Collect
    auto chime = [] { TheSound().playResident(0x26B, 0x7F); };
    switch (p.type) {
    case Dumpster:   // cPickupRandomStuff::Collect: SetState(1), respawning after GetPickupRespawnTime(4)
        setState(p, 1);
        p.timer = 0x4650;
        return true;
    case LuckLion:   // cPickupLuckLion::Collect: with a statue (+0x98) the collecting starts; the lion stays
        if (p.statue) lionCollecting_ = true;   // (and cBasePickup::Collect's +0xCC: the collector, player 0)
        return false;
    case Generic:   // cPickupGeneric::Collect
        setState(p, 1); p.timer = 0;
        return true;
    case Money:   // cPickupMoney::Collect
        g.giveMoney((uint32_t)p.amount);
        setState(p, 4);
        chime();
        g.stats.addFoundOnTheStreet((uint32_t)p.amount);
        return false;
    case Health:   // cPickupHealth::Collect
    case Armour: {  // cPickupArmour::Collect
        const int had = p.type == Health ? g.player.health : g.player.armour;
        if (had > 126) return false;
        if (p.type == Health) g.player.health = 127;
        else g.player.giveArmour(127);
        setState(p, 1);
        p.timer = 0x4650;   // cPickupManager::GetPickupRespawnTime(1 / 2): five minutes
        chime();
        return true;
    }
    case Bribe: {   // cPickupBribe::Collect
        if (!g.wanted.level()) return false;
        g.wanted.forceDropWantedLevel(true);
        gEventManager().event(g.playerListener.policeBribe);
        chime();
        setState(p, 1);
        p.timer = 0x4650;   // GetPickupRespawnTime(0)
        return true;
    }
    // (type 33 is handled by `case Dumpster` and type 35 by the earlier `case Generic` above; both are the same
    //  enum values our fork called RandomStuff / Generic, so no separate cases are needed here.)
    default: break;
    }
    // cBaseWeaponPickup::GiveStuff
    const int weapon = weaponFromType(p.type);
    if (!weapon) return false;
    auto taken = [&] {
        chime();
        if (p.timer == -1) {   // a map pickup comes back after GetPickupRespawnTime(3)
            p.timer = 0x4650;
            setState(p, 1);
            return true;
        }
        setState(p, 4);
        return false;
    };
    if (g.giveWeapon(weapon, p.amount, false)) return taken();
    const WeaponManager& w = g.playerWeapons;
    for (int s = 0; s < WeaponManager::kSlots; ++s)   // cWeaponManager::HasWeapon: nothing to take
        if (w.inSlot(s) && w.inSlot(s)->type == weapon) return false;
    // cWeaponManager::ShouldWeAutoPickupThisWeapon: a better weapon of the same kind (slots 2 to 5) replaces the one carried
    const int slot = Weapons_Info(weapon).slot;
    const Weapon* carried = w.inSlot(slot);
    if ((unsigned)(slot - 2) <= 3 && carried && carried->type < weapon) {
        g.giveWeapon(weapon, p.amount, true);
        return taken();
    }
    return false;   // (the phone's swap box)
}

bool Pickups::eligible(const Game& g, const Pickup& p) const {
    if (p.type == Generic) return true;
    if (p.type == LuckLion) return false;
    if (p.type == Money) return p.amount > 0;
    if (p.type == Health) return g.player.health <= 126;
    if (p.type == Armour) return g.player.armour <= 126;
    if (p.type == Bribe) return g.wanted.level() != 0;
    if (p.type == RandomStuff || p.type == Generic) return true;
    const int weapon = weaponFromType(p.type);
    if (!weapon || !Weapons_Ok()) return false;
    const WeaponManager& w = g.playerWeapons;
    const int slot = Weapons_Info(weapon).slot;
    const Weapon* carried = w.inSlot(slot);
    if (!carried || !carried->ammoCount()) return true;
    if (carried->type == weapon) return carried->ammoCount() != Weapons_Info(weapon).maxAmmo;
    return (unsigned)(slot - 2) <= 3;
}

int Pickups::getWorld(int index, CtwWorldPickup* out) const {
    if (!out || out->size < sizeof(*out) || index < 0) return 0;
    for (const Pickup& p : pickups_) {
        if (p.state != 0 || p.dumpster) continue;   // (what a dumpster holds is not a pickup on the ground)
        if (index-- != 0) continue;
        *out = {}; out->size = sizeof(*out); out->id = p.uid; out->type = p.type;
        out->amount = p.amount; std::copy(p.pos, p.pos + 3, out->position); out->in_vehicle = p.inVehicle;
        return 1;
    }
    return 0;
}

int Pickups::setWorld(Game& g, const CtwWorldPickup* s) {
    if (!g.multiplayerWorld.client() || !s || s->size < sizeof(*s) || !s->id || s->amount < 0 ||
        s->in_vehicle > 1 || (s->type != Money && typeInfo(s->type).texture < 0)) return 0;
    for (Pickup& p : pickups_) if (p.uid == s->id) return 1;
    if (freeSlots() <= 0) return 0;
    Pickup item;
    item.uid = s->id; item.type = s->type; item.amount = s->amount;
    std::copy(s->position, s->position + 3, item.pos); item.inVehicle = s->in_vehicle != 0;
    item.cell = cellKey(item.pos);
    if (item.type == Money) { item.texture = item.amount > 99 ? 0x22 : 0; item.colour = 0x3E0; }
    else { const TypeInfo info = typeInfo(item.type); item.texture = info.texture; item.colour = info.colour; }
    pickups_.push_back(item);
    return 1;
}

int Pickups::removeWorld(uint32_t id) {
    auto it = std::find_if(pickups_.begin(), pickups_.end(), [id](const Pickup& p) { return p.uid == id; });
    if (it == pickups_.end()) return 0;
    destroyed(*it);
    pickups_.erase(it); return 1;
}

uint32_t Pickups::takeWorldClaim(const Game& g) const {
    if (!g.multiplayerWorld.client()) return 0;
    for (const Pickup& p : pickups_)
        if (p.state == 0 && touching(g, p) == 0 && eligible(g, p)) return p.uid;
    return 0;
}

int Pickups::claimWorld(Game& g, uint32_t id, const int32_t pos[3], int inVehicle, CtwWorldPickup* out) {
    if (g.multiplayerWorld.role() != CTW_MULTIPLAYER_HOST || !pos || !out || out->size < sizeof(*out)) return 0;
    for (Pickup& p : pickups_) {
        if (p.uid != id || p.state != 0 || p.dumpster || (inVehicle && !p.inVehicle)) continue;
        const int64_t reach = inVehicle ? 0x4000 : 0x2000, height = inVehicle ? 0x8000 : 0x4000;
        if (std::abs((int64_t)pos[0] - p.pos[0]) > reach || std::abs((int64_t)pos[1] - p.pos[1]) > reach ||
            std::abs((int64_t)pos[2] - p.pos[2]) > height) return 0;
        *out = {}; out->size = sizeof(*out); out->id = p.uid; out->type = p.type; out->amount = p.amount;
        std::copy(p.pos, p.pos + 3, out->position); out->in_vehicle = p.inVehicle;
        if (p.type != Money && (p.ambient || p.type == Health || p.type == Armour || p.type == Bribe)) {
            p.timer = 0x4650; setState(p, 1); ++p.hidden;
        } else setState(p, 4);
        return 1;
    }
    return 0;
}

int Pickups::grantWorld(Game& g, const CtwWorldPickup* s) {
    if (!g.multiplayerWorld.client() || !s || s->size < sizeof(*s) || !s->id || s->amount < 0 ||
        (s->type != Money && typeInfo(s->type).texture < 0)) return 0;
    Pickup p; p.uid = s->id; p.type = s->type; p.amount = s->amount;
    // The host has already accepted the claim. The grant changes only the recipient's inventory.
    collect(g, p); return 1;
}

void Pickups::process(Game& g, Pickup& p) {   // cBasePickup::Process
    switch (p.state) {
    case 0: {
        if (p.dumpster) {
            dumpsterFrame(g, p);
            break;
        }
        p.fade = 0;
        if (touching(g, p) == 2) {
            if (p.timer >= 1) {   // a dropped pickup's lifetime
                p.timer = (int16_t)(p.timer - 2);
                if (p.timer <= 0) { p.timer = -1; setState(p, 4); }
            }
        } else if (collect(g, p)) {
            ++p.hidden;
        }
        break;
    }
    case 1:   // taken from the map: the collected list remembers it until it respawns
        if (p.timer >= 1 && addToCollected(p)) {
            if (p.hidden) --p.hidden;
            setState(p, 4);
        }
        break;
    case 3:   // the dumpster opened (the app's SetState(3)): the open prop (0xC9 for type 33, else 0x50), then state 0
        swapDumpsterProp(g, p, p.type == Dumpster ? 0xC9 : 0x50);
        // Not ported: gDumpsterManager's +0x18 callback (cBasePickup::WhenOpened's, called with its id & 0x3FFFFFFF
        // through vtable +0x10, then cleared): no script in the port sets it
        p.state = 0;
        break;
    case 4:
        break;
    default:
        break;
    }
    if (p.fade >= 1) p.fade = (int8_t)(p.fade + 2 > 30 ? -1 : p.fade + 2);
}

void Pickups::update(Game& g) {
    if (g.multiplayerWorld.client()) return; // clients render only host-created replicas
    // cWorld streaming: the sectors around the player; a sector coming in loads its pickups, one going away takes
    // its pickups with it (the entities of a sector are deleted with it)
    int32_t at[3];
    g.focus(at);
    int cx, cy;
    Collision::cellOfPos(at[0], at[1], cx, cy);
    std::set<int> now;
    for (const auto& center : g.multiplayerWorld.interestCenters(g)) {
        Collision::cellOfPos(center[0], center[1], cx, cy);
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy) now.insert((cx + dx) * 100 + (cy + dy));
    }
    pickups_.erase(std::remove_if(pickups_.begin(), pickups_.end(),
                                  [&](const Pickup& p) {
                                      const bool gone = !p.scriptOwned && !now.count(p.cell);
                                      if (gone) destroyed(p);
                                      return gone;
                                  }), pickups_.end());
    for (size_t i = props_.size(); i-- > 0;)   // the sector's dumpsters with it
        if (!now.count(props_[i].cell) &&
            std::none_of(pickups_.begin(), pickups_.end(), [&](const Pickup& p) { return p.scriptOwned && p.prop == props_[i].key; }))
            destroyProp(props_[i].key);
    for (int k : now)
        if (!cells_.count(k)) loadCell(g, k / 100, k % 100);
    cells_ = std::move(now);
    // cPickupManager::Process: the collected list counts down
    for (Collected& c : collected_)
        if (c.active && (c.timer = (int16_t)(c.timer - 2)) < 0) c.active = false;
    for (size_t i = 0; i < pickups_.size(); ++i) process(g, pickups_[i]);   // (collecting can add none)
    pickups_.erase(std::remove_if(pickups_.begin(), pickups_.end(),
                                  [&](const Pickup& p) {
                                      const bool gone = p.state == 4 && p.fade == -1;
                                      if (gone) destroyed(p);
                                      return gone;
                                  }), pickups_.end());
}

// The lions' ManagedRender. Nothing while both save slots are negative (both lions collected) or for the lion collected
// (collectedOne). In view (+0x77 bits 1 and 2: alive, as a pickup always is, and seen by cBaseCam::CanSee the frame
// before, the sphere 0x800 round the point 0x400 above it, cEntity +0x5C / +0x5E as the cEntity constructor sets them;
// the port tests the camera as it is) a lion without a statue swirls: three points 1.5 units along the rows of
// MakeRotation(a << 6, a << 7, a << 8) (a: gLionSwirlAngle), two units above the lion. The first frame (+0xD2 clear)
// takes a trail for each (GetFreeTrail(lion), InitTrail(colour 0x7E94, width 0x4CC, across the camera's right row,
// tapering, 12 points)); every frame adds the point to its trail and draws a sparkle there; the angle steps by 0x16 and
// past 0x400 starts again; +0xD2 is set. Out of view the lions' trails are released, +0xD2 cleared and gLionCollectDelay
// set back to 0x1E.
// A lion in view with a statue: the player (cPlayer +0x50) within 10 units (the root of the squared distance as an
// unsigned 64-bit sum, cut to 32 bits and compared signed, as the original's FCVTZU / B.GE) forces the storm as the next
// weather, ForceWeather(5, false), after gLionEmitter's AddParticle(false) every eighth frame (frame & 7 clear) while
// the lion is not gone (+0xC0 != 4) and the emitter is there; further away cTimeCycle +0x1DD8 = 8. +0xD2 is set.
// Then, while a flash is on (cTimeCycle +0x1E09 == 1) and frame bit 1 is clear, cLightningMngr::CreateLightning(the
// lion's address cut to 32 bits, from its position with z + 0x1E000 down to it).
// Then every lion past the early outs runs the collecting (collectingFrame).
void Pickups::lionFrame(Game& g) {
    const uint8_t* code = g.saveGame.codeSection();
    for (Pickup& p : pickups_) {
        if (p.type != LuckLion) continue;
        p.sparkles = false;
        if ((int8_t)code[0xC1] < 0 && (int8_t)code[0xC2] < 0) continue;
        if (lionCollectedOne_ == p.lionId) continue;
        const int32_t centre[3] = {p.pos[0], p.pos[1], (int32_t)((uint32_t)p.pos[2] + 0x400)};
        if (!g.view.canSee(centre, 0x800) && !g.multiplayerWorld.seenByOthers(g, centre, 0x800)) {
            p.lionSwirling = false;
            releaseLionTrails();
            lionCollectDelay_ = 0x1E;
            collectingFrame(g, p);
            continue;
        }
        if (p.statue) {
            int32_t at[3];
            g.focus(at);
            const int64_t dx = (int32_t)((uint32_t)at[0] - (uint32_t)p.pos[0]);
            const int64_t dy = (int32_t)((uint32_t)at[1] - (uint32_t)p.pos[1]);
            const int64_t dz = (int32_t)((uint32_t)at[2] - (uint32_t)p.pos[2]);
            const uint64_t squared = (uint64_t)(dx * dx) + (uint64_t)(dy * dy) + (uint64_t)(dz * dz);
            const double root = std::sqrt((double)squared);
            const uint32_t distance = root >= 4294967296.0 ? 0xFFFFFFFFu : (uint32_t)root;
            if ((int32_t)distance >= 0xA000) {
                g.weather.forced = 8;
            } else {
                if (p.state != 4 && !(g.frame & 7))
                    if (EnergyEmitter* e = lionEmitter()) e->addParticle(false);
                if (g.weather.flashing() && !(g.frame & 2)) {
                    const int32_t from[3] = {p.pos[0], p.pos[1], (int32_t)((uint32_t)p.pos[2] + 0x1E000u)};
                    TheLightning().create((uint32_t)(uintptr_t)&p, from, p.pos);
                }
                g.weather.forced = 5;   // ForceWeather(5, false): the next weather only
            }
            p.lionSwirling = true;
            collectingFrame(g, p);
            continue;
        }
        int16_t m[9];
        const uint32_t a = lionSwirlAngle_ & 0xFFFF;
        makeRotation(m, (int16_t)(a << 6), (int16_t)(a << 7), (int16_t)(a << 8));
        const int32_t right[3] = {g.view.m[0], g.view.m[1], g.view.m[2]};   // the camera's +0x94 row
        for (int i = 0; i < 3; ++i) {
            int32_t at[3];   // TransformCoords of 0x1800 along axis i, then the lion's position two units up
            for (int k = 0; k < 3; ++k) {
                const int32_t v = (int32_t)(((int64_t)m[3 * i + k] * 0x1800) >> 12);
                at[k] = (int32_t)((uint32_t)p.pos[k] + (k == 2 ? 0x2000u : 0u) + (uint32_t)v);
            }
            if (!p.lionSwirling) {
                lionTrailIds_[i] = (int8_t)TheTrails().getFree(p.uid, p.pos);
                TheTrails().init(lionTrailIds_[i], at, right, 0x7E94, 0x4CC, true, true, false, 1, 0xC, false);
            }
            TheTrails().addPoint(lionTrailIds_[i], at);
            std::copy(at, at + 3, p.sparkle[i]);
        }
        p.sparkles = true;
        lionSwirlAngle_ += 0x16;
        if (lionSwirlAngle_ > 0x400) lionSwirlAngle_ = 0;
        p.lionSwirling = true;
        collectingFrame(g, p);
    }
}

// ManagedRender's collecting, while bCollecting: gLionCollectDelay (a signed byte) at 0 or below collects the lion:
// +0xC0 = 4 (stored, not SetState), bCollecting clear, collectedOne = its id, the statue's Destroy(false, false) through
// its vtable (it leaves the world), each save slot holding the id negated, ForceWeather(7, true), cTimeCycle +0x1DE4 = 1
// and +0x1E09 = 1 (a strike from the start, flashing), PlaySfx(0x249, 0x7F, channel 8, loop 2, 0, false; the port's
// resident sounds have no channels), +0x1DD8 = 8, IncLionsCollected and DisplayHelp(GetLionsCollected <= 1 ? 0x36F :
// 0x370 from the global text, font 0, 0xFA frames, shown now, the queue cleared; the callback none, a cPersistentCallBack
// of no script). Then the statue (while the weak pointer holds it) gets
// SetMatrix(MakeScale(delay * 0x1000 / 30) at the lion's position), and the delay steps down by one.
// With the delay at 0x10 or more first gLionEmitter's AddParticle(true) when the emitter is there.
// Not ported: then the water beam, CWaterCannons::UpdateOne(the lion, its position, 1 unit a frame up, +0x72, false),
// Not ported: with the cannon's +0x1A4 = 0 and CWaterCannon::GetCurrentPoint: the port's cannons belong to the
// fountains and the fire truck (no CWaterCannons pool).
// Not ported: after the second lion cScriptEmailManager::SendMissionEmails(0): the missions' list of emails (its Init) is not extracted.
void Pickups::collectingFrame(Game& g, Pickup& p) {
    if (!lionCollecting_) return;
    if (lionCollectDelay_ >= 0x10)
        if (EnergyEmitter* e = lionEmitter()) e->addParticle(true);
    if (lionCollectDelay_ < 1) {   // (with 0x10 or more the delay is read again after the water beam: still above 0)
        // (Printf "Lion pickup collected!": a debug line)
        p.state = 4;
        lionCollecting_ = false;
        lionCollectedOne_ = p.lionId;
        p.statueShown = false;   // (the original calls Destroy through +0x98 untested: a collecting lion has its statue)
        uint8_t* code = g.saveGame.codeSection();
        if (code[0xC1] == p.lionId) code[0xC1] = (uint8_t)-code[0xC1];
        if (code[0xC2] == p.lionId) code[0xC2] = (uint8_t)-p.lionId;
        g.weather.force(g, 7);
        g.weather.lionStrike();
        TheSound().playResident(0x249, 0x7F);
        g.weather.forced = 8;
        g.stats.incLionsCollected();
        const bool first = (g.stats.lionsCollected() & 0xFFFF) <= 1;
        g.hudText.displayHelp(g.mainText(first ? 0x36F : 0x370), 0xFA, true, true);
    }
    const int8_t delay = lionCollectDelay_;
    if (p.statue) p.statueScale = (int16_t)((int32_t)((uint32_t)(int32_t)delay << 12) / 30);   // (MakeScale's STRH)
    lionCollectDelay_ = (int8_t)((uint8_t)delay - 1);
}

void Pickups::renderModels(Game& g) const {
    // the statues: the prop's model at the matrix SetMatrix gave it, the rotation part MakeScale's diagonal
    for (const Pickup& p : pickups_) {
        if (!p.statue || !p.statueShown) continue;
        const Model* m = g.props.model(kLionStatueModel);
        if (!m) continue;
        const float s = p.statueScale / 4096.f;
        const float M[16] = {s, 0, 0, 0, 0, s, 0, 0, 0, 0, s, 0, p.pos[0] / 4096.f, p.pos[1] / 4096.f, p.pos[2] / 4096.f, 1};
        PropLibrary::drawModel(*m, M);
    }
    for (const DumpsterProp& d : props_) g.props.draw(d.prop);   // the dumpsters (cPhysical::Render)
}

void Pickups::render(Game& g, const WorldCamera& cam) {   // cBasePickup::ManagedRender
    if (g.frame != lionFrame_) {   // (once a game frame, drawn after the trails as the original's effect list)
        lionFrame_ = g.frame;
        lionFrame(g);
    }
    int texture = 0;
    uint16_t rect[4];
    if (!Assets_PickupSprite(0, texture, rect)) return;
    const unsigned tex = Assets_Texture(texture);
    int tw = 256, th = 256;
    Assets_TextureSize(texture, &tw, &th);
    if (!tex || tw <= 0 || th <= 0) return;
    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT | GL_TEXTURE_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glBegin(GL_QUADS);
    for (const Pickup& p : pickups_) {
        if (p.state != 0 && p.fade < 1) continue;
        if (p.type == LuckLion) continue;   // (the lion's Render draws nothing, its ManagedRender the sparkles below)
        if (p.dumpster) continue;           // (ManagedRender draws nothing for a dumpster, +0xCA)
        if (!Assets_PickupSprite(p.texture, texture, rect) || !rect[3]) continue;
        uint16_t colour;
        uint32_t alpha = 255;
        if (p.fade) {   // fading out: white, alpha (31 - fade) / 31 (0x8000000 at 31)
            colour = 0x7FFF;
            const uint32_t f = (uint32_t)(((uint64_t)((0x1F000 - (p.fade << 12)) & 0xFFFF000) * 0x10842109u) >> 33);
            alpha = p.fade == 0x1F ? 8 : ((f << 20) - (f << 12)) >> 24;
        } else {   // a grey that pulses up and down every 32 frames
            const uint32_t t = g.frame & 0x1F, v = g.frame & 0x10 ? 0x2E - t : t + 0xF;
            colour = (uint16_t)(v << 10 | v << 5 | v);
        }
        glColor4ub((GLubyte)((colour >> 10 & 0x1F) << 3), (GLubyte)((colour >> 5 & 0x1F) << 3),
                   (GLubyte)((colour & 0x1F) << 3), (GLubyte)alpha);
        // RenderWorldScaleCamAligned: centred one unit up, 1.5 units each way up (1 for the pistol) and as far across
        // as the sprite's aspect says
        const float h = p.type == Pistol ? 1.f : 1.5f, w = h * rect[2] / rect[3];
        const float c[3] = {p.pos[0] / 4096.f, p.pos[1] / 4096.f, p.pos[2] / 4096.f + 1.f};
        const float u0 = rect[0] / (float)tw, v0 = rect[1] / (float)th;
        const float u1 = (rect[0] + rect[2]) / (float)tw, v1 = (rect[1] + rect[3]) / (float)th;
        auto vertex = [&](float sx, float sy, float u, float v) {
            glTexCoord2f(u, v);
            glVertex3f(c[0] + sx * w * cam.right[0] + sy * h * cam.up[0], c[1] + sx * w * cam.right[1] + sy * h * cam.up[1],
                       c[2] + sx * w * cam.right[2] + sy * h * cam.up[2]);
        };
        vertex(-1, 1, u0, v0);
        vertex(-1, -1, u0, v1);
        vertex(1, -1, u1, v1);
        vertex(1, 1, u1, v0);
    }
    glEnd();
    // the lions' sparkles: RenderWorldScaleCamAligned(effect sprite 14, colour bytes A0 A0 F8 A4, 0xCCD each way)
    unsigned etex = 0;
    if (Assets_EffectSprite(14, texture, rect) && rect[3]) {
        etex = Assets_Texture(texture);
        Assets_TextureSize(texture, &tw, &th);
    }
    if (etex && tw > 0 && th > 0) {
        glBindTexture(GL_TEXTURE_2D, etex);
        glColor4ub(0xA0, 0xA0, 0xF8, 0xA4);
        const float s = 0xCCD / 4096.f;
        const float u0 = rect[0] / (float)tw, v0 = rect[1] / (float)th;
        const float u1 = (rect[0] + rect[2]) / (float)tw, v1 = (rect[1] + rect[3]) / (float)th;
        glBegin(GL_QUADS);
        for (const Pickup& p : pickups_) {
            if (!p.sparkles) continue;
            for (const int32_t* at : p.sparkle) {
                const float c[3] = {at[0] / 4096.f, at[1] / 4096.f, at[2] / 4096.f};
                auto vertex = [&](float sx, float sy, float u, float v) {
                    glTexCoord2f(u, v);
                    glVertex3f(c[0] + s * (sx * cam.right[0] + sy * cam.up[0]), c[1] + s * (sx * cam.right[1] + sy * cam.up[1]),
                               c[2] + s * (sx * cam.right[2] + sy * cam.up[2]));
                };
                vertex(-1, 1, u0, v0);
                vertex(-1, -1, u0, v1);
                vertex(1, -1, u1, v1);
                vertex(1, 1, u1, v0);
            }
        }
        glEnd();
    }
    glPopAttrib();
}
