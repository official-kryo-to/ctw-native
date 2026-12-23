// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Pedestrians: ports of cPopulationManager (peds), cWanderPath, cPed::SetPedType / SetMale and cPedInfoManager.
//
// Population (cPopulationManager::Update): at most min(16, 20 x zone ped density x 100 / 7500) random peds live
// around the player. A spawn attempt fires every 1..64 frames (sooner when the player moves fast), unless the vehicle
// schedule fired in the same frame. It rolls a ped type from the zone's PopulationProfile, like traffic, and places
// the ped where a pavement link crosses the circle 60 units out (cPositionConstraints::Reset(network 1)), out of
// sight and clear of others (cLocalAreaKnowledge::GetCreatePosition). Peds more than 85 units away and off screen
// are removed (cPed::ShouldBeDestroyed).
//
// Looks (pedinfo.bin, 32-byte records; cPedInfoManager::Init/GetInfo, cPed::SetPedType): civilians take a subtype
// from the zone's ped makeup (popinfo.bin), are male with probability 60% (cPed::cPed: Rand16Critical(100) > 40)
// unless the zone forces a gender; men use body set 1 and palettes Rand16Critical(5), women body set 0 and
// palettes 30 + Rand16Critical(5). Records with fixed palettes (gangs, special peds) use them, minus one. Cops use
// the SetPedType palettes for their subtype.
//
// Walking (cWanderPath): the pavement network of each world sector (Collision::PedPaths). The target is the next
// node plus up to +-0.75 units of random offset per axis (Rand16Critical(101)); within 1 unit the ped picks a
// random onward link, not going back unless it must. Bridge nodes on a sector edge continue in the neighbouring
// sector (cSectorNodeData::ResolveBridgeNodeId). The ped body is the ported on-foot controller (player.cpp) at
// walking speed.
//
// Speed (native wander processing): peds walk; joggers (civilian subtype 1) and everyone in rain (time cycle rain
// >= 0x800) run.
//
// Evasive rolls (cWanderPath::HandleEvasiveManeuvers): within 25 units of the player, a ped in the path of the
// player's car moving at 10 units/s or more rolls to a random side of it (cRollOutOfVehicle: cAnimation state 0xB,
// animations 0x3C / 0x3D, 20 units/s with the cAnimation::ApplyPhysics ground drag), then runs while the player's
// car stays within 25 units, and walks again after that. Nearby peds run even if no roll is needed: the
// handler skips the ordinary walk restriction, while Process's existing maximum of run cannot be raised.
// Lost node IDs rejoin the nearest cached pavement link before proceeding. A ped that requests movement but
// remains within one unit of its retained position for 46 ticks receives the native ten-unit, ten-tick goto
// detour. Eligible civilians pause at mooch nodes: a 75% roll every 150 ticks selects a 20..89-tick idle task
// with the original 172/173 animation pair. Talking and attractor tasks still need their world dependencies.
//
// Reactions (cPed::GetReactionHelper / HandleReaction): pedinfo.bin gives each ped type and subtype a list of
// {chance, reaction, action} records; the first record for the action (or for any action, 9) whose
// Rand32Critical(100) roll is within its chance decides. Women turn attacking and rolling into fleeing. On foot:
// 1 and 4 flee (cFleeOnFoot), 5 rolls away, 2 (attack) is not ported and flees, 3 needs a vehicle.
// Fleeing (cFleeOnFoot): sprint along the pavement network, at each node taking the link that leads most directly
// away from the threat (cSectorNodeData::sRandomNode::SetBestDir), reaching nodes within 2 units; off the network,
// straight away from it for 200 units. A ped flees until it is removed.
// Generic type-0/type-4 blasts apply distance-based damage and effect-2 knockdowns to on-foot peds;
// seated occupants are protected from direct blast damage and die through their vehicle instead.
//
// Not ported yet (approximations are marked in peds.cpp): attractors and doors, talking, road-link rejoin
// fallback, the roll's facing quadrants, target-blocked/contact detours and combat. Being run over knocks a ped
// down; central impacts above 25 units/s kill an NPC, while slower damaging hits allow recovery.
#pragma once
#include "cover.h"
#include "events.h"
#include "limbs.h"
#include "player.h"
#include "traffic.h"
#include "weapons.h"
#include <cstdint>
#include <string>
#include <vector>
#include <array>
#include <functional>
#include <memory>

class Game;
namespace script { struct Place; }
class PedSprites;
struct PedLight;

class Pedestrians {
public:
    bool init(const std::string& dataDir);   // pedinfo.bin
    bool ok() const { return !records_.empty(); }
    void update(Game& g);                     // once per game frame, after traffic
    // cars: the vehicles, for the frame of a ped drawn at a vehicle's door (a mod's 3D characters); camera: the active
    // camera's position (Player::render)
    void render(const PedSprites* sprites, const PedLight* light, float alpha = 1.f,
                const std::vector<Vehicle>* cars = nullptr, const int32_t* camera = nullptr) const;
    void clear() { peds.clear(); }

    struct NodeRef {
        int16_t cx = -1, cy = -1;
        uint16_t index = 0;
        uint8_t network = 1; // 0: global road node; 1: a sector's pavement node
        bool valid() const { return cx >= 0; }
        bool operator==(const NodeRef& o) const { return network == o.network && cx == o.cx && cy == o.cy && index == o.index; }
    };
    // an entity a task or a script names: a cEntity pointer there, a stable uid here
    struct Target {
        enum Kind : uint8_t { None, OfPed, OfVehicle, OfPlayer } kind = None;
        uint32_t uid = 0;
        bool operator==(const Target& o) const { return kind == o.kind && uid == o.uid; }
    };
    struct Ped {
        Player body;
        uint32_t uid = 0;
        int type = 1, subtype = 0;
        bool male = true;
        uint32_t vehicle = 0;       // stable vehicle uid, never a cars[] index
        int seat = -1;
        bool exiting = false;
        int32_t seatPosition[3]{}, exitTarget[3]{};
        int16_t exitVelocity[3]{};
        NodeRef cur, prev;           // walking from prev towards cur
        int32_t target[2] = {0, 0};  // cWanderPath's cTarget
        int deadFrames = -1;         // >= 0: knocked down
        uint16_t deadTimer = 0x258;  // cPed +0x34A, the dead body's frames left (cPed::Reset: 0x258)
        // The process manager's movement-intent flag and sStuckRecord, retained across AI subtasks.
        bool wantsMovement = false;
        struct Stuck {
            bool tracked = false, stuck = false;
            uint16_t frames = 0;
            int32_t origin[2]{};
        } stuck;
        struct Wander {
            enum Phase { Rejoin, Walk, Mooch } phase = Walk;
            bool initialized = false, joining = false, idleAnimation = false;
            uint16_t socialStart = 0;
            uint32_t idleFrames = 0;
            int32_t joinTarget[2]{};
        } wander;
        struct Goto {             // cGotoTargetOnFootStraightLine's temporary avoidance target
            uint8_t detourFrames = 0;
            int32_t target[2]{};
        } go;
        bool evading = false;        // cWanderPath +0x6A: already rolled away from the nearby player's car
        int rollFrames = -1;         // >= 0 while rolling (cRollOutOfVehicle)
        int32_t rollVel[2] = {0, 0}; // units/s
        bool movementPrepared = false;
        struct Flee {                // cFleeOnFoot
            bool on = false, straight = false;
            int32_t from[3] = {0, 0, 0};   // the threat
            uint32_t fromCar = 0;          // follows this vehicle while it exists (0: a fixed point)
            int32_t to[2] = {0, 0};        // straight-line target
        } flee;
        struct ExitFlee {            // the threat to flee from once out of the vehicle (fleeFromVehicle)
            bool set = false;
            int32_t from[3] = {0, 0, 0};
            uint32_t fromCar = 0;
        } exitFlee;
        // cPed::SetPedType: the weapon pedinfo assigns (0 none), cPed::AssociateWithPlayer: the money carried (+0x35E
        // bits 6-7: none, $10, $30 or $60); cPed::Reset sets dropping the weapon or the money (+0x338 bits 7 and 8),
        // cPed::SetDead asks for it (bit 28) and cPed::DropGoodiesWhenDead does it once the body has settled
        // PC (multiplayer mods): another player's character, moved by a mod (CtwPuppetState) instead of the AI
        struct Puppet {
            bool on = false;
            bool world = false;          // host-owned ambient NPC, excluded from player puppets
            int32_t target[3]{}, velocity[3]{};
            int16_t heading = 0;
            int move = 0;              // 0 standing .. 3 sprinting
            bool dead = false;
            uint32_t vehicle = 0;      // the vehicle it drives
            int seat = 0;
            int damage = 0;            // what the player did to it since the mod last asked
            int worldDamage = 0;       // host NPC damage awaiting delivery to the remote player
            int weapon = 0;            // the weapon it holds
            bool firing = false;       // its gun shoots (Weapons_CosmeticShot, at the weapon's fire rate)
            int cooldown = 0;          // frames to the next cosmetic shot
        } puppet;
        // A mission ped (Ped::Create / WorldImpl::CreatePed) under script orders instead of the wander path: cAITaskHub's
        // thread 0 holds one running order and one pending order (cAITaskThread::AddPending, replacing: a later order
        // before the next process drops the pending one), cIdle when there is none.
        struct Script {
            bool on = false;
            std::shared_ptr<script::Place> constraint;   // cPed +0x2F0: the area its gotos keep it in
            bool reactiveAttack = false;   // ambient cPed::HandleReaction(Attack) cKill order
            uint8_t moveRate = 0;      // cPed +0x35B (Ped::SetWalking: 2)
            // cNewGetInVehicle (getinvehicle.cpp): +0x18 its state, +0x20 the seat it is about and +0x1C the one it is for,
            // +0x38 the vehicle and +0x40 the one the ped was in, +0x60 the plan and +0x68 the step of it, +0x69 it booked a
            // seat, +0x6D by the vehicle, +0x6E a seat in use will do, +0x6F the player's too, +0x73 by the doors at the back
            struct GetIn {
                bool on = false;
                int state = 0, seat = 4, wanted = 4, step = 0;
                uint32_t vehicle = 0, from = 0;
                int32_t ops[4]{};
                bool booked = false, near = false, jack = false, overPlayer = false, rear = false;
                bool sub = false;        // +0x10: its goto or its animation runs
                int32_t off[3]{};        // where the vehicle holds him, his heading in it and his way a frame
                int16_t heading = 0, vel[3]{};
            };
            // cIdle: +0x24 its kind (ePedIdle; 0xF stands), +0x1C the frames left (0: no end), +0x20 the frames to the
            // next animation, +0x18 the heading it keeps, +0x28 the pair's pose this frame; its sub-task a
            // cOneShotAnimationTask or a cIdle (the next of Order::idle)
            struct IdleTask {
                enum Sub { NoSub, Shot, Nested } sub = NoSub;
                int kind = 0xF;
                uint32_t time = 0, wait = 0;
                int16_t heading = 0;
                bool turn = false, paired = false;
                bool begun = false, flip = false;   // the one-shot's
                int upper = 0, legs = 0;
            };
            struct Order {
                enum Kind { None, GoTo, ExitVehicle, Kill, Idle, Flee, EnterVehicle, LookAround, Crouch } kind = None;
                Target who;            // cTarget::Set(entity): what a GoTo follows (None: the point), what a Flee is from
                uint32_t target = 0;   // cKill's cTarget::Set(entity): the ped to kill
                uint32_t flags = 0;    // cKill's task flags (iAITask +0xC)
                bool strafe = false;   // cKill's constructor for Ped::SetKillStrafe: it goes to `point` first
                int32_t point[3]{};    // cTarget::Set(point)
                int delayFrames = 0;     // cExitCar +0x38, rolled by its constructor
                bool closeDoor = false;  // cExitCar +0x4D
                GetIn getIn;             // cNewGetInVehicle as its constructor made it
                std::array<IdleTask, 2> idle;   // cIdle, and cCrouch's heading
                // cLookAround: +0x20 its state (0 turning left, 1 right, 2 back), +0x24 the frames in it, +0x26 the frames
                // it lasts (not counted for the flag 0x40000000), +0x28 the heading,
                // +0x2A how far off it, +0x2C the frames of a state and +0x2D when they are not random
                struct Look {
                    int state = 0;
                    uint16_t timer = 0, range = 0;
                    int16_t heading = 0, offset = 0;
                    uint8_t frames = 0, time = 0;
                } look;
            } cur, pending;
            bool ending = false;         // the running cIdle or cCrouch has its last frame (the stop request)
            GetIn getIn;                 // ... and as it runs
            // cExitCar as the order's task, or as ClearedVehicle's sub-task of a goto: state 1 counts the delay down,
            // then the ped gets out (exitOccupant) and the task ends once it is out
            struct Exit {
                bool on = false, closeDoor = false, started = false;
                int delayFrames = 0, seat = -1;
                uint32_t vehicle = 0;
            } exit;
            // cGotoTargetOnFootStraightLine as a sub-task with its own target: +0x18 its point (`at`, when it is one) and
            // radius, +0x20 the detour's point, +0x40 the facing it stops with, +0x42 the detour's frames, +0x44 it begins with one
            struct OnFootGoto {
                uint32_t flags = 0;
                int32_t radius = 0, at[3]{}, to[3]{};
                int16_t facing = 0;
                uint8_t detour = 0;
                bool begin = false;
            };
            OnFootGoto go;               // a GoTo with one of the flags 0x40C00000
            // cKill as the order's task: +0x38 its state (Pedestrians::killStep), +0x3C the frames before it goes round
            // something again, and its sub-task
            struct KillTask {
                enum Sub { NoSub, Goto, TakeCover, Stand } sub = NoSub;
                int state = 2;
                uint16_t blockedTimer = 0;
                OnFootGoto go;
                struct Cover {   // cFindCover, and its sub-task cCoverFireQueue, cCrouchAndFire or cCrouch
                    enum Sub { NoSub, Walk, Queue, Crouch, CrouchFire } sub = NoSub;
                    enum Turn { NoTurn, Go, Stand } turn = NoTurn;   // the queue's own sub-task (Go: cCrouchAndFire's cCrouch)
                    int state = 0;                       // +0x40: 0 looking, 1 going there, 2 there, 3 none
                    std::shared_ptr<CoverPlace> place;
                    OnFootGoto go;
                    int op = 0;                          // cCoverFireQueue +0x32
                    bool change = false, standing = true;
                    int16_t heading = 0;
                    uint16_t since = 0;                  // cLongFrameSchedule: the frame of the last turn
                } cover;
            } kill;
            // cFleeOnFoot as the order's task: +0x88 its state (0 none, 1 rejoining the network, 2 node to node, 3 straight
            // away), its sub-task (1 made; for state 1 also cRejoinNetworkOnFoot's own: 2 its goto made, 3 done), +0x60 and
            // +0x64 the ends of the link it joins at, +0x18 the target (a node or a point, its radius with it)
            struct FleeTask {
                int state = 0, sub = 0;
                NodeRef first, second, node;
                int32_t target[3]{}, radius = 0;
            } flee;
            // Ped::SetDive's cRollOutOfVehicle on the hub's thread 1: pending until the hub's next process, which lets
            // thread 0's task have that frame and then puts it to sleep; begun on the one after; then rolling. Thread 0
            // (and its pending order) waits for it.
            struct Dive {
                enum State { None, Pending, Begun, Rolling } state = None;
                bool onFoot = false;         // Ped::SetDive on foot: the cAnimation alone, its way and quadrant already chosen
                int32_t way[2] = {0, 0};
                uint8_t rotation = 0;
            } dive;
            std::shared_ptr<WeaponManager> weapons;   // cPed +0x160: a mission ped's own weapon manager
            PedFire fire;                             // cPed +0x200 (sWeaponYoke), +0x356, +0x363, +0x364
            uint8_t rangeOverride = 0;                // cPed +0x367 (Ped::SetWeaponRangeOverride; 0: 40 units)
        } script;
        // What the script's handles (Entity, Ped: script/ped.h) keep on the cEntity
        struct Handles {
            int references = 0;            // +0x38
            bool random = true;            // +0x70 bit 0: the population's, not the script's own
            uint8_t targetPriority = 2;    // +0x76 (cEntity::cEntity: 2)
            uint8_t damageType = 0;        // +0x75
            Target damagedBy;              // +0x88
            uint8_t damagedFrames = 0;     // +0x64 bits 4 and 5 (+0x70 bit 6 while it counts): frames left since a hit
            bool deathEvent = false;       // cEntity::TriggerDeathEvent's lists have been queued
            CallBackList whenDead, whenDamaged;   // +0x80: +0xC, +8
            CallBackList whenEntersVehicle;       // ... +0x66
            CallBackList whenOutOfAmmo;           // ... +0x52
            CallBackList whenSetOnFire, whenStanding;                    // ... +0x76, +0x8E
            CallBackList whenCollisionImminent, whenExplosionImminent;   // ... +0x92, +0x96
            bool standing = true;          // cPed +0x348 bit 5: no cAnimation had the ped in its last process
        } handles;
        bool ownThreats = false;           // the lists below are the ped's own (false: still its record's)
        std::array<uint8_t, 7> enemies{}, friends{};   // cPed +0x1F2, +0x1F9 (cThreats)
        int weapon = 0;
        uint16_t proofs = 0;   // cEntity +0x6E: what cEntity::CanBeHit refuses (Entity::SetProofs)
        // cDazed (cPed::Daze) on cAITaskHub's thread 2, which goes before the ped's own task (thread 0): pending until the
        // hub's next process, which gives the running task that frame; processed from the frame after.
        struct Dazed {
            enum Sub { None, Animation, Run };
            struct Task {
                int16_t heading = 0;      // +0x1C: the run's way, turned by up to 0x2000 each reaction
                uint16_t timer = 0;       // +0x1E: frames left (the daze's damage)
                bool started = false;     // +0x20: the first animation (eEffect 9) has been made
                bool burning = false;     // +0x21: the ped was on fire (cPed::IsOnFire)
                Sub sub = None;           // +0x10: the sub-task
                bool subBegun = false;    // it has been processed once
                int effect = 0;           // Animation: the cAnimation's eEffect, direction and +0x2C (flip)
                int32_t dir[3]{};
                bool flip = false;
                int32_t target[2]{};      // Run: the cTarget
            } cur, next;
            bool on = false, pending = false;
            bool overReaction = false;    // pending over a cAnimation thread 2 was running when it was ordered
        } dazed;
        // Ped::SetPlayAnim's cOneShotAnimationTask, also on thread 2 (pedposes.cpp)
        struct PlayAnim {
            struct Task {
                int upper = 0, legs = 0;              // +0x18, +0x1C
                bool hold = false, stop = false;      // +0x52, +0x54
                bool begun = false;                   // +0x50, +0x51
            } cur, next;
            bool on = false, pending = false;
            bool overReaction = false;    // ordered while a damage response's cAnimation was running
        } playAnim;
        uint8_t moneyTier = 0;
        bool dropWeapon = true, dropMoney = true, dropPending = false, deathSeen = false;
        uint32_t socialFriend = 0;
        bool socialFriendVehicle = false;
        uint16_t talkingCooldown = 0;
        bool ambientDisabled = false;
        struct Talk {
            enum Role { None, Initiator, Responder } role = None;
            int state = 0; // native states: 1 waiting, 10 speaking, 11 listening, 12 finished, 20 approach, 21 ready
            uint32_t partner = 0;
            uint16_t timer = 0, idleTimer = 0;
            uint8_t exchanges = 0, limit = 0;
            int16_t heading = 0;
            int gesture = 0;
            bool approachStarted = false, idle = false, animation = false;
        } talk;
        struct Enforcer {
            bool pursuing = false, leavingVehicle = false;
            // Native arrest task: 0 combat, 1 guard, 2 step aside, 3 approach, 4 car door, 5 countdown.
            int state = 0;
            uint16_t arrestTimer = 20;
            int64_t grabDistance = 0;   // the squared distance the arrest began at (it holds within it)
            bool animation = false;
            Weapon weapon{0};
        } enforcer;
    };
    std::vector<Ped> peds;
    std::shared_ptr<CoverNodes> cover = std::make_shared<CoverNodes>();   // gAI's cDynamicNodeData
    Limbs limbs;                     // cSegregatedLimb: the arms and legs cPed::CutPedInHalf throws off
    int maxPeds = 0;
    float densityScale = 1.f;        // PC mod API: scales the target population; 1 = the original

    int alive() const;
    static bool vehicleAbove(const Game& g, const Player& body); // cAnimation::NextState's radius-0.75 query

    // Record of pedinfo.bin for a type and subtype (nullptr if there is none).
    struct Reaction { uint8_t chance, reaction, action; };
    struct Record {
        uint8_t type, subtype, maleOnly, femaleOnly, legsPalette, upperPalette;
        std::vector<Reaction> reactions;
        std::array<uint8_t,7> enemies{}, friends{}; // cThreats: masks of native pedinfo record indices
        uint8_t weapons[2] = {0xFF, 0xFF}, chances[2] = {0, 0};   // sPedSubTypeInfo +0x20 / +0x22 (file +0x14 / +0x16)
        bool dropWeapon = true;                                  // +0x29 (file +0x1D)
        uint8_t burst = 1;         // +0x24 (file +0x18): cPed::SetPedType's burst length (cPed +0x363)
        uint8_t fireChance = 100;  // +0x2A (file +0x1E): cPed::SetPedType's fire chance (cPed +0x356)
        // The gang flag: GetInfo's record +0x25 (file +0x19, the byte maleOnly reads). cPed::HandlePreDead counts a gang
        // kill when it is set, and cPed::SetMale reads the same byte as male only. Init loads it; nothing here changes it.
        bool gangFlag() const { return maleOnly; }
    };
    const Record* record(int type, int subtype) const;
    // cPed::cPed + SetPedType + SetMale (looks only); betweenTypeAndSex runs where CreateRandomPed's own work ends,
    // before the zone's sex makeup is applied
    void dress(Ped& p, int zoneSex, const std::function<void()>& betweenTypeAndSex = {}) const;
    // sPedSubTypeInfo::GetAssignedWeapon (cPedInfoManager): one of the record's two weapons by their chances (0x1C:
    // none)
    static int assignedWeapon(const Record& r);
    // cPed::AssociateWithPlayer: the money a new ped carries in a zone of this affluence (it rolls whatever the
    // affluence; other affluences keep `current`)
    static uint8_t moneyTier(int affluence, uint8_t current);
    void dropGoodies(Game& g, Ped& p);   // cPed::DropGoodiesWhenDead
    void spriteFades(Game& g);           // the frame's sprite fade counters, after the frame's camera (Game::updateView)
    // PC multiplayer: puppets (see Ped::Puppet). spawnPuppet returns the ped's uid (0: failed).
    uint32_t spawnPuppet(Game& g, const int32_t pos[3], int16_t heading, int body, int upper, int legs);
    bool removePuppet(Game& g, uint32_t uid);
    Ped* find(uint32_t uid);
    const Ped* find(uint32_t uid) const;
    // The script's Ped (kena01 and the other missions): WorldImpl::CreatePed(type, player), Ped::SetMale / SetColour,
    // Ped::WarpIntoVehicle, Ped::SetExitVehicle, Ped::SetGoTo and Ped::SetWalking. uid 0: no ped.
    uint32_t createMissionPed(Game& g, int type, const int32_t pos[3], int subtype = 0);
    // cRoadBlocks::CreateCop: spawns a type-10 subtype-0 cop at pos facing heading, armed with a pistol (5, -1)
    uint32_t spawnRoadBlockCop(Game& g, const int32_t pos[3], int16_t heading);
    void setMale(Ped& p, bool male);                        // cPed::SetMale
    void setColour(Ped& p, int upper, int legs);            // cPed::SetColour(ePedPal, ePedPal, true)
    bool warpIntoVehicle(Game& g, Ped& p, Vehicle& car, int seat);   // Ped::WarpIntoVehicle(vehicle, seat, false)
    void takeSeat(Game& g, Ped& p, Vehicle& car, int seat);          // out of the seat he has, into this one
    bool setEnterVehicle(Game& g, Ped& p, Vehicle& car, int seat, bool run, bool a, bool jack, bool overPlayer);   // Ped::SetEnterVehicle
    uint32_t seatHolder(const Game& g, const Vehicle& car, int seat) const;   // in it or on the way to it; 0: it is free
    bool seatBlocked(const Game& g, const Vehicle& car, int seat) const;      // in it or sliding into it
    bool setExitVehicle(Ped& p, bool delay, bool closeDoor);   // Ped::SetExitVehicle(delay, false, closeDoor)
    void setGoTo(Ped& p, const int32_t point[3]);           // Ped::SetGoTo(point, 0)
    void setWalking(Ped& p, bool walking);                  // Ped::SetWalking
    void setGoTo(Ped& p, const Target& who);                // Ped::SetGoTo(entity, 0)
    void setIdle(Ped& p, bool stop);                        // Ped::SetIdle(flags, stop)
    void setIdle(Ped& p, int kind, int frames);             // Ped::SetIdle(ePedIdle, int)
    void setCrouching(Ped& p, bool crouching);              // Ped::SetCrouching
    bool setPlayAnim(Ped& p, int legs, int upper, bool hold);   // Ped::SetPlayAnim
    void setStopAnim(Ped& p);                               // Ped::SetStopAnim
    static void giveOrder(Ped& p, const Ped::Script::Order& o);   // a script's order for thread 0
    void setFlee(Game& g, Ped& p, const Target& from, uint32_t flags);   // Ped::SetFlee(entity, flags)
    bool clearAllOrders(Ped& p);                            // Ped::ClearAllOrders
    bool setLookAround(Ped& p, int range, uint32_t flags, int time);   // Ped::SetLookAround
    bool hasSpotted(const Game& g, const Ped& p, const Target& who) const;   // Ped::HasSpottedEntity
    void antagonise(Ped& p, int type) const;                // cPed::SetAllEnemy
    bool targetPos(const Game& g, const Target& t, int32_t out[3]) const;   // cTarget::GetWorldPos of an entity; false: gone
    // cEntity::OnReferenced / OnDereferenced: a script's handle on the ped comes or goes. The last one gone, a random ped
    // is the population's again and any other is destroyed.
    void reference(Ped& p);
    void dereference(Game& g, uint32_t uid);
    void leaveVehicle(Game& g, Ped& p);                     // cVehicle::RemovePed: out of its seat, where it is
    // cEntity::SetDead's cEventManager::Event of the WhenDead callbacks, once
    static void signalDeath(Ped& p);
    static bool held(const Ped& p) { return p.script.on || p.handles.references > 0; }   // cEntity +0x77 bit 0
    // a script's order runs or waits: the ped's own ways (the wander path) do not
    static bool underOrders(const Ped& p) {
        return p.script.on || p.script.cur.kind != Ped::Script::Order::None ||
               p.script.pending.kind != Ped::Script::Order::None || p.script.dive.state != Ped::Script::Dive::None;
    }
    // cThreats::IsSet on the ped's own lists: +0x1F9 the friends, +0x1F2 the enemies
    bool isFriend(const Ped& p, int type, int subtype) const;
    bool isEnemy(const Ped& p, int type, int subtype) const;
    void ownThreats(Ped& p) const;   // the lists become the ped's own, as cPed::SetPedType copied them from the record
    void befriend(Ped& p, int type, int subtype) const;   // cThreats::Set / SetAll (subtype -1) on +0x1F9
    bool removeMissionPed(Game& g, uint32_t uid);           // the script's Ped let go with the scene
    bool giveWeapon(Ped& p, int type, int ammo, bool replace);   // Ped::GiveWeapon
    void setFireChance(Ped& p, unsigned chance);                 // Ped::SetFireChance
    // Entity::SetProofs's nine flags, in its order: bullets, run over, blasts, fire, +0x6E bit 6, bit 8, melee, taser, bit 15
    void setProofs(Ped& p, bool a1, bool a2, bool a3, bool a4, bool a5, bool a6, bool a7, bool a8, bool a9);
    // Whether the port's cKill can carry out an order with these task flags: the one gate of every Ped::SetKill
    static bool takesKill(const Ped& p, uint32_t flags);
    // Ped::SetKill(target, flags): a cKill order. False when the order is not taken.
    static constexpr uint32_t kPlayerTarget = 0xFFFFFFFFu;   // cKill targeting the local cPlayer
    bool setKill(Ped& p, uint32_t target, uint32_t flags);
    // Ped::SetKill(cPlayer, flags): the same scripted cKill order on the local player. The unprovoked order the gang
    // family and scripted enemies give; the provoked reactive attack (react) keeps its own path and guards.
    bool setKillPlayer(Ped& p, uint32_t flags);
    // Ped::SetKillStrafe: the same with a run to `point` first, firing at the target (a ped's uid or kPlayerTarget)
    bool setKillStrafe(Ped& p, uint32_t target, const int32_t point[3], uint32_t flags);
    // cPed::HandleReaction's Attack path, forced: a cKill order on the local player. setKill cannot target the
    // player (find() has no player ped), so a mission can call this to make a ranged-armed ped engage the player.
    void attackPlayer(Ped& p);
    // Ped::SetDive(direction, flags, no entity) for a ped in a vehicle: it jumps out and rolls. False when not taken.
    bool setDive(Ped& p, uint32_t flags);
    void setDive(Ped& p, const int32_t direction[3]);       // Ped::SetDive on foot
    enum ReactionKind { None = 0, Flee = 1, Attack = 2, VehicleReaction = 3, FleeOrGetIn = 4, Roll = 5, Idle = 6 };
    // cPed::GetReactionHelper: the first record for the action (or any action, 9) whose Rand32Critical(100) roll is
    // within its chance; then AdjustPedInVehicleReaction (a vehicle reaction makes a driver drive away, a passenger
    // do nothing and someone on foot attack (records with +0x19 set) or flee; a ped in a vehicle ignores fleeing from
    // actions 0 and 5 unless Rand16Critical(100) <= 10); AdjustCopAgainstPlayerReaction (cops do not react to the
    // player's actions 0 and 4: the wanted level deals with it); ValidateFemaleReaction (women flee instead of
    // attacking, getting away or rolling). The flag that turns attacks off (the reactor's +0x64 bit 1) is taken as
    // clear.
    int reactionFor(const Ped& p, int action, bool fromPlayer = true) const;
    // cPed::Daze for a ped: a cDazed of `damage` frames ordered on thread 2 (replace: over a pending order, which is
    // otherwise kept and the new one refused). True when taken.
    bool daze(Game& g, Ped& p, uint32_t damage, bool replace);
    // IsOn<cDazed>(hub, thread 2, true): a cDazed running or pending on thread 2
    static bool dazed(const Ped& p) { return p.dazed.on || p.dazed.pending; }
    // cPed::HandleReaction on foot: the threat is a point, or follows a vehicle (fromCar != 0)
    void react(Game& g, Ped& p, int action, const int32_t from[3], uint32_t fromCar, bool fromPlayer = true);
    void explosion(Game& g, const struct ExplosionBlast& blast);
    // cPed::Damage for the chainsaw and the sword (types 12 and 11), which damage.h's Damage does not take yet
    // (cChainsaw::GetDamageEffect is not ported): the health and death, the hit
    // animation roll (Rand16Critical(2): +0xEB) and ReactToDamage (action 0).
    // Blood: type 0 bleeds four drops unless the weapon's effect is 0x1D, other types one (the chainsaw's
    // type-12 cParticleEmitterBloodSpray is not ported).
    void meleeHit(Game& g, Ped& p, int damage, int type, const int32_t from[3], int effect = 0, bool fromPlayer = true);
    // cPopulationManager::GenerateRandomPed (from Game::updatePopulation): roll a type from the zone's profile and
    // create the ped at the next cLocalAreaKnowledge pavement crossing of the 60-unit circle
    void generate(Game& g, const Traffic::ZoneInfo& z);
    void collect(Game& g);   // cWorld::GarbageCollection: peds in unloaded sectors are deleted
    bool createDriver(Game& g, Vehicle& car, int type, const Traffic::ZoneInfo& zone, int subtype = -1);
    bool exitOccupant(Game& g, Vehicle& car, int seat, bool forgetTraffic = true); // true when the seat is free
    // cPed::HandleReaction in a vehicle for fleeing (cFleeOnFoot from the threat): out of the vehicle, then flee
    // from `from` (following fromCar while it exists)
    void fleeFromVehicle(Game& g, Ped& p, Vehicle& car, const int32_t from[3], uint32_t fromCar);
    void releaseOccupants(Game& g, Vehicle& car, bool killed);
    // cVehicle::KnockOffDriver for a pedestrian at the wheel: cSeats::HelperWarpOutOf, then cPed::Damage type 21
    void knockOffDriver(Game& g, Vehicle& car, const int32_t dir[3]);
    void discardOccupants(Vehicle& car); // removal of an offscreen generated car

private:
    std::vector<Record> records_;
    std::vector<uint16_t> firstRecord_;      // per ped type
    uint32_t nextUid_ = 1;

    void spawn(Game& g, int type, const Traffic::ZoneInfo& z);
    bool appearance(Game& g, Ped& p, int type, const Traffic::ZoneInfo& z, int subtype = -1);
    void updateOccupant(Game& g, Ped& p);
    void wander(Game& g, Ped& p);
    // the dynamic body spheres touch this tick (contacts' swept test, either way round)
    static bool touching(const Player& a, const Player& b);
    bool policeStep(Game& g, Ped& p);   // supported on-foot enforcer/arrest task branches (police.cpp)
    void scriptOrders(Game& g, Ped& p);   // cAITaskHub::Process for a mission ped: the pending order, the exit from a car
    void scriptStep(Game& g, Ped& p);     // the order's on-foot half: cGotoTargetOnFootStraightLine, cKill, cIdle
    bool getInStep(Game& g, Ped& p);      // cNewGetInVehicle's process (getinvehicle.cpp)
    void getInOver(Game& g, Ped& p);
    void getInReset(Game& g, Ped& p);
    void getInSleep(Game& g, Ped& p);
    void scriptWeapons(Game& g, Ped& p, bool fire);   // cPed::HandleWeapons for a ped with its own weapon manager
    bool playAnimThread(Game& g, Ped& p, bool& begin);
    bool playAnimStep(Game& g, Ped& p);
    static bool oneShot(Game& g, Ped& p, bool& begun, int upper, int legs, bool flip);
    static bool idleStep(Game& g, Ped& p, Ped::Script::IdleTask* t, Player::Input& in);
    static void scriptSleep(Ped& p);      // cAITaskThread::OnSleep for thread 0: thread 2's cDazed takes the hub
    bool heldGoto(Game& g, Ped& p);       // a GoTo by onFootGoto; true: it is done
    void lookStep(Game& g, Ped& p);       // cLookAround::Process
    void signals(Game& g, Ped& p);        // the end of cPed::Process: standing again, a car about to hit him
    bool scriptGoto(Game& g, Ped& p, const int32_t to[3], int32_t radius, int least, int most, const Target& ignore);
    bool scriptFlee(Game& g, Ped& p);     // cFleeOnFoot::Process on foot; true: a goto had the frame
    bool killOver(const Game& g, const Ped& p) const;    // cKill::Process's first tests: the target is gone or dead
    bool killStep(Game& g, Ped& p);       // cKill::Process on foot and the ped's aim; true: the fire is held
    static bool targetBlocked(const Ped& p, uint32_t flags);
    bool onFootGoto(Game& g, Ped& p, Ped::Script::OnFootGoto& t, const int32_t target[3], const Target& entity,
                    struct PedYoke& y);   // true: it is there
    static void standAndFire(const Ped& p, const int32_t target[3], struct PedYoke& y);   // cStandStillAndFire
    // cKill's cFindCover (cover.cpp); true: it is done
    bool coverStep(Game& g, Ped& p, const int32_t target[3], struct PedYoke& y);
    bool coverGood(const Game& g, const Ped& p, const int32_t target[3], int32_t scale, int node, bool previous) const;
    void findCover(const Game& g, Ped& p, const int32_t target[3]);
    void coverQueue(Game& g, Ped& p, const int32_t target[3], const CoverNodes::Side& row, struct PedYoke& y);
    static void crouchStep(Ped& p, const int32_t target[3], bool andFire, struct PedYoke& y);
    // thread 2 with a cDazed: true when it took the frame; begin: the ped's own task has this frame, then the cDazed begins
    bool dazedThread(Game& g, Ped& p, bool& begin);
    bool dazedStep(Game& g, Ped& p, bool stop);   // cDazed::Process; true when it is done
    void chooseDazedReaction(Game& g, Ped& p);    // cDazed::ChoosePedReaction
    bool dazedRun(Game& g, Ped& p);               // its run: true when the target is reached
    void puppetStep(Game& g, Ped& p);   // a puppet walks to its target, sits in its vehicle, dies and lives again
    bool rejoin(Game& g, Ped& p);
    bool idle(Game& g, Ped& p);
    void updateSocialSensor(Game& g, Ped& p);
    bool canTalk(const Ped& p) const;
    void startTalk(Ped& p);
    void finishTalk(Ped& p);
    bool talk(Game& g, Ped& p);
    void talkIdle(Game& g, Ped& p);
    void gotoTarget(Game& g, Ped& p, const int32_t target[2], int maxLevel, bool sprint = false);
    static void updateStuck(Ped& p, const int32_t before[3]);
    bool advance(Game& g, Ped& p);
    void setTarget(Game& g, Ped& p);
    void runOver(Game& g, Ped& p);
    void contacts(Game& g); // dynamic sphere contacts, after Act and before Integrate
    bool evade(Game& g, Ped& p);   // true while the ped evades the player's car
    void startRoll(Ped& p, const int32_t dir[2]);   // dir: unit vector (Q12)
    static uint8_t aimRoll(Ped& p, const int32_t dir[2], int32_t way[2]);   // its quadrant: turns the ped, the sprite's rotation
    static void beginRoll(Ped& p, const int32_t way[2], uint8_t rotation, int strength);
    // the on-foot goto's way round an obstacle (ignore: the goto's own target entity)
    void pedAvoidance(Game& g, const Ped& p, int32_t target[3], const Target& ignore);
    static bool keptInArea(Ped& p);   // it was outside, and is put back
    static void linkPoint(const int32_t a[3], const int32_t b[3], int32_t ratio, int32_t out[2]);   // cTarget's point on a link
    bool handleCarJump(Game& g, Ped& p, int32_t dir[2]);   // cRollOutOfVehicle::HandleCarJump
    bool roll(Game& g, Ped& p);                     // true while rolling
    void fleeStep(Game& g, Ped& p);
    // the node at p.cur (resolving a bridge into the neighbouring sector) and the nodes linked to it
    static bool nodeAt(Game& g, const NodeRef& n, int32_t out[3]);
    bool resolveBridge(Game& g, const NodeRef& bridge, NodeRef& out) const;   // cSectorNodeData::ResolveBridgeNode
    // cSectorNodeData::GetRandomNode: best = a Q12 direction to follow (nullptr: random)
    bool nextNode(Game& g, const NodeRef& cur, const int32_t from[2], const int32_t* best, NodeRef& out) const;
    friend struct PedsTestAccess;
    friend class LocalArea;   // AddPathingNodes resolves bridge nodes
};
