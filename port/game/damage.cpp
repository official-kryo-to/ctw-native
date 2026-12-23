// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The damage dispatch (damage.h): cEntity::CanBeHit, cPed::CanBeHit, cVehicle::CanBeHit, cPlayer::Damage and
// cPed::Damage for the peds and the player; the vehicles follow in the same file.
#include "damage.h"
#include "fixedmath.h"
#include "game.h"
#include "plugins.h"
#include "random.h"
#include "sound.h"
#include "stats.h"
#include <algorithm>

namespace {

constexpr uint32_t kPlayerDamagePercent = 0x4B;   // gPlayerDamagePercent: initialised to 75, nothing writes it afterwards

// The source entity as the checks see it (a ClassId of 0x35 is a cPed, 0x36 the cPlayer, 0x28..0x34 a vehicle)
struct Source {
    bool present = false, player = false, ped = false, car = false;
    const Pedestrians::Ped* pedPtr = nullptr;
    const Vehicle* carPtr = nullptr;
    const int32_t* pos = nullptr;
    bool driverIsPlayer = false;   // a vehicle whose driver is the player (cSeats::Get(driver) has ClassId 0x36)
};

Source resolve(const Game& g, const DamageInfo& info) {
    Source s;
    switch (info.source) {
    case DamageInfo::LocalPlayer:
        s.present = s.player = true;
        s.pos = g.player.pos;
        break;
    case DamageInfo::PedSource:
        if (const Pedestrians::Ped* p = g.peds.find(info.sourceUid)) {
            s.present = s.ped = true;
            s.pedPtr = p;
            s.pos = p->body.pos;
        }
        break;
    case DamageInfo::CarSource:
        for (const Vehicle& c : g.cars)
            if (c.uid == info.sourceUid) {
                s.present = s.car = true;
                s.carPtr = &c;
                s.pos = c.pos;
                s.driverIsPlayer = c.playerDriving();
                break;
            }
        break;
    default: break;
    }
    return s;
}

// cEntity::CanBeHit: `flags` is the entity's +0x6E word.
// Not ported: cEntity::CanBeHit's first test, cAttachedManager::AttachedTo (the port's attached peds have no link to their vehicle)
bool entityCanBeHit(uint16_t flags, const DamageInfo& info, const Source& s) {
    bool blocked = false;
    switch (info.type) {
    case 0: case 11: case 12: blocked = flags & 0x2000; break;
    case 1: case 2: blocked = flags & 0x1; break;
    case 3: blocked = flags & 0x800; break;
    case 4: blocked = flags & 0x1000; break;
    case 5: blocked = flags & 0x8; break;
    case 6: case 7: case 10: blocked = flags & 0x2; break;
    case 8: case 9: blocked = flags & 0x400; break;
    case 14: blocked = flags & 0x40; break;
    default: break;
    }
    if (blocked) return false;
    if (!(flags & 0x30)) return true;
    if (!s.present) return false;
    if (s.player || (s.car && s.driverIsPlayer)) return !(flags & 0x20);   // only the player
    return !(flags & 0x10);                                                // only the player: everyone else is refused
}

// the vehicle a victim rides in (nullptr: on foot)
const Vehicle* victimCar(const Game& g, const Pedestrians::Ped* ped) {
    if (ped) {
        if (!ped->vehicle) return nullptr;
        for (const Vehicle& c : g.cars)
            if (c.uid == ped->vehicle) return &c;
        return nullptr;
    }
    return g.playerCar >= 0 && g.playerCar < (int)g.cars.size() ? &g.cars[g.playerCar] : nullptr;
}

bool inVehicle(const Game& g, const Pedestrians::Ped* ped) { return ped ? ped->vehicle != 0 : g.playerCar >= 0; }

bool pedCanBeHit(const Game& g, const Pedestrians::Ped* ped, const DamageInfo& info, const Source& s) {
    // a ped in a closed vehicle is only hit by type 14, by a hit with +0x28 set, or on a bike
    if (inVehicle(g, ped)) {
        const Vehicle* car = victimCar(g, ped);
        const bool openTop = car && car->openTop();
        if (!openTop && !(car && car->isBike()) && info.type != 14 && !info.flag28) return false;
    }
    // Not ported: cPed +0x369 (a result of cPed::Process that stops bullets, types 1 and 2); nothing in the port sets
    // it. The +0x6E flags are the ped's proofs (Entity::SetProofs); the player has none set in the port.
    return entityCanBeHit(ped ? ped->proofs : 0, info, s);
}

// cPed::IsFriendOf for the sources the port has. Not ported: cEntity::Collective (the port has no collectives) and the
// player's ePedType/ePedSubType, so the player is nobody's friend here.
bool isFriendOf(const Game& g, const Pedestrians::Ped& ped, const Source& s) {
    if (s.ped) return g.peds.isFriend(ped, s.pedPtr->type, s.pedPtr->subtype);
    if (!s.car) return false;
    if (ped.vehicle == s.carPtr->uid) return true;
    for (const Pedestrians::Ped& d : g.peds.peds)   // cVehicle::GetDriverPedType / GetDriverPedSubType
        if (d.vehicle == s.carPtr->uid && d.seat == 0 && s.carPtr->seatUser[0] == (int)d.uid)
            return g.peds.isFriend(ped, d.type, d.subtype);
    return false;
}

// cSimpleMover::GetAction for a victim that is a ped or the player
int getAction(const DamageInfo& info, const Source& s) {
    switch (info.type) {
    case 0: case 1: case 2: case 3: case 5: case 10: case 11: case 12: case 13: case 21: return 0;
    case 8: return s.present ? 2 : 5;
    case 9: return 5;
    case 14: return 6;
    case 15: return 7;
    case 17: return 4;
    case 18: return 8;
    default: return 3;   // 4, 6, 7, 16, 19, 20 and above 21
    }
}

// cPed::IsRunningOverClassedAsCrime for a ped the player runs over: a cop is only a crime with a wanted level and
// while he is not rolling out of the way (cRollOutOfVehicle)
bool runningOverIsCrime(const Game& g, const Pedestrians::Ped* ped) {
    if (!ped || ped->type != 10) return true;
    return g.wanted.level() != 0 && ped->rollFrames < 0;
}

struct Victim {
    Player* body;
    Pedestrians::Ped* ped;   // nullptr: the local player
};

// cPed::CutPedInHalf, for a kill whose +0x20 (the fatal eEffect) is set. Its ApplyDamageResponse is forced, and
// cSimpleMover::AddOrder's thread 2 order replaces (cAITaskThread::AddPending's replace) the fall cPed::SetDead ordered:
// the port's responses start at once, so the forced one takes over from the fall setHealth(0) began.
// The cut sets +0x338 bit 21 (Player::cut), which cPed::RenderDead reads (Pedestrians::spriteFades: the legs hidden
// and the body stopped once the limbs are off). Then the limbs (nLimbs::CreateLimbs, Limbs::create): the direction is
// sDamageInfo +0xC normalised, or the facing (+0x42) when it is zero, cut to cFixed<4,12>. On success the arms set
// +0x338 bit 22 (0x400000), all four bits 22 and 23 (0xC00000). With bits 20 and 22 both set (0x500000) after it, the
// ped bleeds (+0x338 |= 0x400) and the upper cPedSprite's +0x3A is 1.
// Not ported: sDamageInfo +0x29's branch (+0x338 |= 0x400, +0x348 bit 7, the upper cPedSprite's +0x3A cleared). Only
// cBaseExplosion +0xA5 sets +0x29, and +0xA5 is Explosion::AddExplosion's first bool: false from every caller but the
// projectiles' Destroy and OnCollision, which pass their cBaseProjectile +0x112. That is the launcher's sWeaponYoke
// +0x11 (cGrenadeLauncher / cMolotovLauncher / cRocketLauncher / cMineLauncher / cFlashBangLauncher::CreateBullet),
// which only a mission script's Ped::FireSecondary(..., true) sets (cPed::Act resets the yoke with +0x11 clear; the
// tank and WorldImpl::CreateRocket pass false): the missions are not ported, so it is never set.
void cutPedInHalf(Game& g, const Victim& v, const DamageInfo& info) {
    Player& body = *v.body;
    const int type = info.type;
    const bool blast = (type & 0xFFFFFFFE) == 6;   // types 6 and 7
    // the strength: 4 for a blast on the player (ClassId 0x36), 10 otherwise
    const int32_t dir[3] = {info.dir[0], info.dir[1], info.dir[2]};
    body.applyDamageResponse(info.fatalEffect, dir, true, blast && !v.ped ? 4 : 10);
    if (!v.ped || !body.cuttable) return;   // the player; +0x338 bit 20
    if (blast) {
        if (!(Rand16Critical(0) & 1)) return;   // one blast kill in two cuts
    } else if (type != 2 && type != 12) return;  // the minigun and the chainsaw always cut
    body.cut = true;
    int32_t way[3] = {info.dir[0], info.dir[1], info.dir[2]};
    if (way[0] || way[1] || way[2]) Normalise3(way);
    else for (int k = 0; k < 3; ++k) way[k] = body.fwd[k];
    const int16_t limbDir[3] = {(int16_t)way[0], (int16_t)way[1], (int16_t)way[2]};
    if (blast) {   // (type 15 would come here too; the gate above lets no type 15 through)
        // CCollision::GetGround under the ped: off the water (surface 2) the limbs' roll ("gibs randomScope", Printf),
        // Rand16Critical of max(0, 5 - (damage >> 6)) (5 for type 4, which does not come here): 3 throws all four
        const Collision::Ground ground = g.collision.ground(body.pos[0] / 4096.f, body.pos[1] / 4096.f, body.pos[2] / 4096.f);
        if (ground.surface != 2) {
            const int32_t scope = 5 - ((int32_t)info.damage >> 6);
            if ((Rand16Critical((uint32_t)std::max(scope, 0)) & 0xFFFF) == 3 &&
                g.peds.limbs.create(body, v.ped->uid, 3, body.pos, limbDir)) {
                body.armsOff = body.legsOff = true;
            }
        }
    } else if (type == 12) {
        if (!(Rand16Critical(0x1E) & 3) && g.peds.limbs.create(body, v.ped->uid, 1, body.pos, limbDir))
            body.armsOff = true;   // the arms
    }
    if (body.cuttable && body.armsOff) {   // (~+0x338 & 0x500000) == 0
        body.bleeding = true;
        body.upperParts = 1;
    }
}

// cPed::Damage
void damagePed(Game& g, const Victim& v, const DamageInfo& info) {
    Player& body = *v.body;
    Pedestrians::Ped* ped = v.ped;
    const int type = info.type;
    const Source src = resolve(g, info);
    const bool fromPlayer = src.player || (src.car && src.driverIsPlayer);
    const uint32_t uid = ped ? ped->uid : 0;

    const bool bullet = type == 1 || type == 2, melee = type == 0 || type == 11 || type == 12;
    if (ped && ped->puppet.on && (bullet || melee || type == 5)) {   // PC multiplayer: another player's character
        if (ped->vehicle || body.dead || type == 5) return;           // takes the damage in their own game
        if (fromPlayer) {
            if (bullet) g.stats.incBulletsThatHit();
            ped->puppet.damage += (int)info.damage;
            g.addBlood(body.pos, bullet ? 5 : 1);
        } else if (!ped->puppet.world && g.multiplayerWorld.role() == CTW_MULTIPLAYER_HOST && info.damage > 0) {
            ped->puppet.worldDamage += std::min((int)info.damage, 65535 - ped->puppet.worldDamage);
        }
        return;
    }

    if (!pedCanBeHit(g, ped, info, src)) return;   // vtable +0x138
    // Not ported: cPed::Damage for a ped on an open-top vehicle or a bike (CanBeHit lets it through): cSeats::GetSeat, cVehicle::KnockOffPedFromSeat, cPhysical::GetWorldCGPos, RandomFloat and cPhysical::SetToPhysics push the bike (needs the vehicle's seats)
    if (inVehicle(g, ped)) return;

    // the gates on the type and on the ped being alive (cEntity +0x77 bit 2, cleared by cEntity::SetDead). Not
    // ported: cPed +0x338 bit 16, which no routine of the port sets.
    const bool alive = !body.dead;
    if (type == 1) { if (!alive) return; }
    else if (!alive && type != 0x14) return;
    if (alive && (type == 1 || type == 2)) {
        if (src.player) g.stats.incBulletsThatHit();                   // cStatsManager::IncBulletsThatHit
        if (ped) TheSound().bulletHitPed(g, ped->uid);                 // cAudioManager::AddBulletHitPed
        // Not ported: AddBulletHitPed for the local player (the port's sound hook takes a ped's uid)
    }
    if (alive && type == 0x15) {                                       // cAudioManager::AddSoundEvent(0x82, 0x7F, ..., 200)
        if (ped) TheSound().objectEvent(0x40000000u | ped->uid, body.pos, 0x82, 0x7F, 200);
        else TheSound().playerEvent(0x82, 0x7F, 200);
    }

    // friendly fire: a source that is a friend of the ped (not himself, not fire, not +0x2A) does no damage.
    // Not ported: cPed::Damage's stumble towards a friend who shot a ped with no orders (Normalise, cTargetHarness, cTarget::Set, cGotoTargetOnFootStraightLine and cSimpleMover::AddOrder; the port has no cAITaskHub)
    const bool sameEntity = ped ? (src.ped && src.pedPtr == ped) : src.player;
    if (src.present && !sameEntity && ped && !info.flag2A && type != 5 && isFriendOf(g, *ped, src)) return;

    // cEntity::Damage: the damager (+0x88; itself: left as it was), the type (+0x75) and the WhenDamaged callbacks.
    // The hit counts as fire on the ped for two frames (+0x70 bit 6, +0x64 bits 4 and 5; Pedestrians::update counts).
    if (ped) {
        if (!sameEntity) ped->handles.damagedFrames = 2;
        if (!sameEntity)
            ped->handles.damagedBy = src.player ? Pedestrians::Target{Pedestrians::Target::OfPlayer, 0}
                                     : src.ped ? Pedestrians::Target{Pedestrians::Target::OfPed, src.pedPtr->uid}
                                     : src.car ? Pedestrians::Target{Pedestrians::Target::OfVehicle, src.carPtr->uid}
                                               : Pedestrians::Target{};
        ped->handles.damageType = (uint8_t)type;
        gEventManager().event(ped->handles.whenDamaged);
    }

    uint32_t amount;
    uint32_t flags2C = info.flags2C;
    if (type == 4) amount = body.fixDamageForArmour(0);                // a daze does no damage
    else if ((type & ~1) == 8) {                                       // run over: no armour, no scale
        amount = info.damage;
        if (fromPlayer && !runningOverIsCrime(g, ped)) flags2C = 0x10;
    } else amount = body.fixDamageForArmour(info.damage);              // vtable +0x360
    if (!ped && amount) {                                              // the player: gPlayerDamagePercent
        const uint32_t scaled = kPlayerDamagePercent * amount;
        amount = scaled >= 100 ? scaled / 100 : 1;
    }
    if (type == 12 && body.sawn) amount = 0;   // a ped the chainsaw holds (+0x33B bit 2) takes nothing from it
    const uint32_t health = (uint32_t)body.health;
    const bool lethal = (int32_t)(health - amount) < 1;
    if (lethal && (flags2C >> 4 & 1)) amount = health < 2 ? 0 : health - 1;   // leave one point
    body.setHealth(health < amount ? 0 : health - amount);             // vtable +0x2D8: SetHealth, SetDead at zero
    bool knockedDown = false;
    int effect = info.effect;
    if (body.health == 0) {
        // cPed::SetDead's death sound
        if (ped) TheSound().pedDeath(body.pos, ped->male, false);
        // Not ported: cPed::Damage's burnt body colours (+0x261, +0x2A9) for type 3, type 5 or a burning ped, and cSimpleMover::ClearCollideAgainstFlags with cFire::Extinguish (fire.cpp puts the fire out when the ped dies)
        // cPed::HandlePreDead: the effect of a kill is the weapon's, or 4 (the fall)
        if (!effect) effect = 4;
        if (!ped) {
            if (type == 14) g.stats.incFishesFed();
        } else {
            const Vehicle* playerCar = g.playerCar >= 0 && g.playerCar < (int)g.cars.size() ? &g.cars[g.playerCar] : nullptr;
            const Vehicle* sourceCar = src.car ? src.carPtr : nullptr;
            if (src.player || sourceCar == playerCar) Stats_PedKilledByPlayer(g, ped->type, ped->subtype);
        }
        if (ped) { ped->deadFrames = 0; ped->rollFrames = -1; Pedestrians::signalDeath(*ped); }
        knockedDown = true;
    }

    // the response to the hit: strength 0 for type 0x14 (forced), 3 for the taser's effect 1, 20 otherwise
    const int32_t dir[3] = {info.dir[0], info.dir[1], info.dir[2]};
    if (type == 0x14) {
        body.applyDamageResponse(effect, dir, true, 0);
        return;
    }
    if (effect != 0) {
        if (body.health == 0 && info.fatalEffect != 0) {
            // (the victim is on foot here, inVehicle above: cPed::Damage's vehicle tests, ClassId 0x2E and
            // cVehicle::IsOpenTop, which give an open-top passenger the plain response instead, are not reached)
            cutPedInHalf(g, v, info);
        } else if (body.applyDamageResponse(effect, dir, effect == 4, effect == 1 && type == 3 ? 3 : 0x14)) {
            if (ped) { ped->deadFrames = 0; ped->rollFrames = -1; }
            knockedDown = true;
        }
        // (effect 4 after a kill is the second order of the death the SetDead above already started: Not ported, see
        // Player::applyDamageResponse)
    }

    // the bleeding and the per-type tails
    switch (type) {
    case 0:
        // Not ported: cLocalAreaKnowledge::OnAIEvent(2, source, position, 10) (the port has no AI event queue)
        if (info.weaponType != 0x1D) {
            Rand16Critical(2);   // the hit animation roll (+0xEB: 2 / 16 or 102 / 116; the animation is not ported)
            g.addBlood(body.pos, 4);
        }
        break;
    case 1: if (amount >= 5) g.addBlood(body.pos, 15); break;
    case 2: g.addBlood(body.pos, 15); break;
    case 3: case 13: break;
    case 4:   // the Daze virtual (vtable +0x2E0) with the info's damage
        // cPlayer::Daze: for the local player, cScreenFade::FadeIn(min(damage, 127), white, from full)
        if (!ped) g.screenFade.in(info.damage < 0x7F ? (int)info.damage : 0x7F, false, true);
        else g.peds.daze(g, *ped, info.damage, false);   // cPed::Daze(damage, source, false): a cDazed of `damage` frames
        break;
    case 5:
        // the Daze virtual with (100, source, true) for a ped who is not the player (ClassId 0x36), not on
        // IsOn<cDazed>(thread 2, with the pending order), and whose upper palette (+0x2AA, Player::palUpper) is not 6 or 7
        if (ped && !Pedestrians::dazed(*ped) && (ped->body.palUpper & 0xFE) != 6) g.peds.daze(g, *ped, 100, true);
        break;
    case 12: {   // the direction normalised; the ped's blood spray (+0x388) throws a drop with the gib sound every
        // fourth frame (gGameFrameCounter & 3), or a new one starts two units above the ped
        int32_t d[3] = {info.dir[0], info.dir[1], info.dir[2]};
        Normalise3(d);
        const int16_t v[3] = {(int16_t)d[0], (int16_t)d[1], (int16_t)d[2]};
        if (body.bloodSpray && TheParticles().contains(body.bloodSpray)) {
            if ((g.frame & 3) == 0) {
                body.bloodSpray->addParticle(v);
                if (ped) TheSound().addGibSound(ped->uid, body.pos);
            }
        } else {
            const int32_t at[3] = {body.pos[0], body.pos[1], (int32_t)((uint32_t)body.pos[2] + 0x2000)};
            body.bloodSpray = TheParticles().add<BloodSprayEmitter>(at, v);
        }
        break;
    }
    default: g.addBlood(body.pos, 1); break;   // 6..11, 14 and above
    }

    // ReactToDamage (+0x366 is set for the port's ambient peds; cPlayer::cPlayer clears it, and so do WorldImpl::CreatePed and
    // cPed::OnReferenced for a mission ped, which therefore does not react); cops are left alone while the player has
    // a wanted level (cPlayer::WantedLevel). Not ported: cPed::HandleReaction's orders for a ped the hit killed (the port's
    // dead peds take no orders).
    if (ped && !Pedestrians::held(*ped) && body.health != 0 && !(ped->type == 10 && g.wanted.level() != 0) && src.present &&
        !isFriendOf(g, *ped, src)) {
        const int32_t from[3] = {src.pos[0], src.pos[1], src.pos[2]};
        g.peds.react(g, *ped, getAction(info, src), from, src.car ? src.carPtr->uid : 0, fromPlayer);
    }
    // cPed::HelperForRegisteringCrimesDoneToThisPed (the player is the owner of the source). Not ported: its
    // suppression of a repeated damager for types 3 and 12 (the port keeps no LastDamagedBy for peds).
    if (ped && fromPlayer) g.pedCrime(*ped, type);
    if (type == 0) Rand32Critical(100);
    if (src.player) Stats_PlayerDamage(g, body.health, type, info.weaponType);   // IncMeleeKills, UpdateWeaponKills
    if (ped && knockedDown) Plugins_EmitEvent(CTW_EVENT_PED_KNOCKED_DOWN, 0, -1, (int)uid);
}

}   // namespace

// cVehicle::CanBeHit: with Entity::SetPlayerDamageStatus(1) (+0x6E bit 4) only the player can hurt the vehicle, unless the
// player is driving it
bool carCanBeHit(const Vehicle& car, const DamageInfo& info, const Source& s) {
    return entityCanBeHit(car.hitFlags(), info, s);
}

// cVehicle::Damage. Type 8 (a collision) comes from Vehicle::DoOnCollisionWorking, which has no Game: it is not taken here.
// cVehicle::Damage's hit on a parked car sets its alarm off: cVehicle::TryToTriggerAlarm(false) inlined at the start
// (before CanBeHit, so a hit it then refuses still sets it off): not with +0x94C bit 1, not with the engine running
// (vtable +0x420), only with a hotwire class (+0x944 & 0x3000) on a generated car (bit 11) that is alive (+0x77 bit 2):
// +0x96C = 0xFF and cEventManager::Event of the listener's alarm list (+0x5E). The port's collisions (type 8) do not
// come through here (see below): Vehicle::onCollision's inlined type-8 Damage sets the alarm off itself.
// Not ported: cVehicle::IsFriendOf (the player's ePedType)
// Type 8's scales (a cop car rammed by the player: 0x3B33; the +0x948 collision multiplier) are Vehicle::onCollision's.
// Not ported: cVehicle::GetDriverPedType. (The type-0 knock-off of a bike's rider is ported: see damageCar.)
// cVehicle::Damage's takedown bookkeeping (cTakeDownProperties::TakedownDamage, the +0x9A1 sums with their 0xFFFFFFB0
// and 0xFFFFFFE2 floors, the +0x970 timer 0x1E0, cVehicle::SignalPossibleTakeDown) is Vehicle::takeDownHealthDamage.
// Not ported: cVehicle::Damage's lethal-hit work (cEntity::LastDamagedBy, the four Rand16Critical rolls of cVehicle::CreateDebris
// at 0xA000, the 0x20000000008080 flags, Explosion::AddExplosion, cVehicle::OnCriticallyDamaged, cVehicle::SetHealth's
// SetDead, cStatsManager::IncNumberOfCarsAndBikesDestroyed and IncNumberOfBoatsDestroyed by the info's type, records of
// 0x138: Vehicle::loseHealth and Game::processVehicleDeaths do the wreck)
// cVehicle::Damage's air ram (sDamageInfo +0x2C bits 0-1: CanPerformTrickShot, PerformAirRam at 0x6000 + 0x90000, +0x972 =
// 0x640000 | 0x10) is not reached: nothing in the port sets those bits. The damage percent's / 100 is 0x51EB851F >> 0x25.
// cVehicle::Damage's hit effects, for types 0, 1, 2, 11 and 12 (mask 0x1807): from the car towards the source, one unit
// off when the source is at least 0x29 away on x + y (Normalise), else at the source itself; a spark along a fifth of
// that, and a shrapnel flake in the car's shrapnel colour (+0x9AA, or GetShrapnelColour's palette colour if 0xFFFF).
// These types always carry a source in the original (it reads the source's position unchecked).
void hitEffects(Game& g, const Vehicle& car, int type, const Source& src) {
    if ((unsigned)type > 12 || !(1u << type & 0x1807) || !src.pos) return;
    int32_t d[3];
    for (int k = 0; k < 3; ++k) d[k] = (int32_t)((uint32_t)src.pos[k] - (uint32_t)car.pos[k]);
    const int32_t ax = d[0] < 0 ? (int32_t)(0u - (uint32_t)d[0]) : d[0], ay = d[1] < 0 ? (int32_t)(0u - (uint32_t)d[1]) : d[1];
    if ((int32_t)((uint32_t)ax + (uint32_t)ay) >= 0x29) Normalise3(d);
    int16_t dir[3];
    for (int k = 0; k < 3; ++k) dir[k] = (int16_t)((uint32_t)d[k] * 0x333u >> 12);
    int32_t at[3];
    for (int k = 0; k < 3; ++k) at[k] = (int32_t)((uint32_t)d[k] + (uint32_t)car.pos[k]);
    g.addSpark(at, dir, 0x10, false, 0, true, 0x11F, 0x2E0, 0x1000);
    g.addVehicleShrapnel(at, dir, car.shrapnelColour == 0xFFFF ? g.shrapnelColour(car) : car.shrapnelColour);
}

void damageCar(Game& g, Vehicle& car, const DamageInfo& info) {
    const int type = info.type;
    if (car.dead()) return;                                   // +0x77 bit 2
    car.tryToTriggerAlarm(false);
    if (type == 8) return;
    const Source src = resolve(g, info);
    if (type != 15 && !carCanBeHit(car, info, src)) return;   // vtable +0x138
    const bool ownerIsPlayer = src.player || (src.car && src.driverIsPlayer);
    const uint32_t sourceCar = src.car ? src.carPtr->uid : 0;
    // cVehicle::HandlePlayerCrime, then cEntity::Damage's LastDamagedBy
    if (ownerIsPlayer) g.copCarCrime(car, type, (int)info.damage, sourceCar);
    else car.lastDamagedBy = sourceCar;
    car.lastDamageType = (uint8_t)type;
    gEventManager().event(car.damagedCallbacks);   // cEntity::Damage: the listener's +8
    if ((type == 1 || type == 2) && src.player) g.stats.incBulletsThatHit();
    uint32_t amount = type == 4 ? 0 : info.damage;
    if (type == 1 || type == 2) amount >>= 2;
    if (amount) {
        amount = amount * car.damagePercent / 100;            // +0x9A2 (Vehicle::SetDamageTakenMultiplier)
        if (car.playerDriving()) amount = kPlayerDamagePercent * amount / 100;   // gPlayerDamagePercent
        amount = std::max<uint32_t>(amount, 1);
    }
    // cVehicle::Damage's knock-off of a bike's rider: a type-0 hit (a punch) on a bike (ClassId 0x2E) with a driver
    // (+0x8E0 & 0x110) is cVehicle::KnockOffDriver(source, the hit's direction) inlined: cSeats::Get(seat 0),
    // cSeats::HelperWarpOutOf(seat 0, at the bike, 1, 1, 0, 0, 1), then the rider's Damage (vtable +0x130) with one
    // point and xmmword_466610's type 21, effects 1 and 1, weapon 0x1D. (A bike has no doors: DamageDoors, which comes
    // first in the listing, changes nothing for it.) Not ported: the hit's source as the rider's attacker (the port's
    // KnockOffDriver carries none).
    if (type == 0 && car.isBike() && car.seatUser[0] != -1) {
        const int32_t dir[3] = {info.dir[0], info.dir[1], info.dir[2]};
        g.knockOffDriver(car, dir);
    }
    // DamageDoors, then SetHealth (the player's car only catches fire); a stamped car's takedown bookkeeping. The hit
    // counts for a takedown when the player did it (the source's ResolvedForPed is the cPlayer: the player, or a car
    // he drives), unless it is the player's own weapon (the source the cPlayer itself and the type in 0x1C87: 0, 1, 2,
    // 7, 10, 11 and 12), which instead is not held. (Another source counts for a blast of a projectile, ClassId
    // 0x23..0x27: the port's explosions carry no source.)
    const bool direct = src.player && type <= 12 && ((0x1C87u >> type) & 1);
    if (car.damageForTakeDown(amount, ownerIsPlayer && !direct, direct, type)) g.signalPossibleTakeDown(car, false);
    if (type == 14 && car.dead()) car.diedInWater = true;   // cVehicle::Damage: type 14 skips debris and explosion
    hitEffects(g, car, type, src);
    // the driver's reaction (GetReaction), for the sources the port's reaction code knows: the player and vehicles
    if (src.player || src.car) g.vehicleReaction(car, type, (int)info.damage, sourceCar, src.pos);
    // cSimpleMover::UpdateWeaponKills: the player's kill (or any taser hit) by the weapon in effect
    if (src.player && (car.health() == 0 || type == 3) && info.weaponType != 0x1D && info.weaponType < 24)
        g.stats.incWeaponKills(info.weaponType);
}

bool Damage_CanBeHit(const Game& g, const DamageTarget& target, const DamageInfo& info) {
    const Source s = resolve(g, info);
    if (target.car) return carCanBeHit(*target.car, info, s);
    if (target.ped || target.player) return pedCanBeHit(g, target.ped, info, s);
    return false;
}

bool Damage_FlagsCanBeHit(const Game& g, uint16_t flags, const DamageInfo& info) {
    return entityCanBeHit(flags, info, resolve(g, info));
}

void Damage(Game& g, const DamageTarget& target, const DamageInfo& info) {
    if (target.car) {
        damageCar(g, *target.car, info);
        return;
    }
    if (target.ped) {
        damagePed(g, Victim{&target.ped->body, target.ped}, info);
        return;
    }
    if (!target.player) return;
    // cPlayer::Damage. Not ported: the invincibility switch (cPlayer::MakeInvincible, +0x1189) that ignores every type
    // below 14; nothing in the port turns it on.
    const int type = info.type;
    if (type == 14) return;
    if (type == 4 || type == 6 || type == 15 || !info.damage) {
        damagePed(g, Victim{&g.player, nullptr}, info);
        return;
    }
    DamageInfo scaled = info;   // a quarter of a punch, half of anything else; at least 1; the flags are cleared
    scaled.damage = std::max<uint32_t>(info.damage >> (type == 0 ? 2 : 1), 1);
    scaled.fatalEffect = info.effect;
    scaled.flag28 = scaled.flag2A = false;
    scaled.flags2C = 0;
    damagePed(g, Victim{&g.player, nullptr}, scaled);
}
