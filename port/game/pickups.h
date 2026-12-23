// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Pickups: a port of cPickupManager, cBasePickup and the pickups the free-roaming game uses (cPickupMoney,
// cPickupHealth, cPickupArmour, cPickupBribe, cPickupRandomStuff, cPickupGeneric and the weapons'
// cBaseWeaponPickup::GiveStuff). cPickupRandomStuff and cPickupGeneric are only created by the mission script
// (not ported), so they are reached in free roam only as multiplayer replicas, but their logic is ported here.
//
// The map places pickups in every 50-unit sector (world.bin section +0x110, see world/collision.h). When a sector
// streams in, LoadPickupGridCell creates its pickups unless the cCollectedAmbientPickupStore remembers taking one of
// that type at that spot (25 entries, a respawn time counted down by two a frame). Dead peds drop their weapon, or
// otherwise their money (cPed::DropGoodiesWhenDead -> AddDroppedWeapon / AddDroppedMoney), as a pickup with a 1000
// lifetime (500 frames) that only appears while at least five of the 30 pickup slots are free.
//
// cBasePickup::Process: an active pickup is collected by the player standing within 2 units across and 4 up (twice
// that from a vehicle, for the pickups that allow it). Collecting money or a weapon makes it disappear; health,
// armour and bribes from the map hide and respawn after five minutes. A pickup that goes fades over 15 frames.
// ManagedRender draws it as a camera-facing sprite of the pickup sheet (gGameDir[12]) one unit above its position,
// pulsing between dark and light grey, white while it fades.
//
// Luck lions (type 34, the map's ids 1 to 20 in the amount): the lion whose id is the save game's code section +0xC1
// or +0xC2 is a statue to collect; the others draw a swirl while in view (cEntity +0x77 bits 1 and 2) and either save
// slot is not negative (a collected lion): three trails (cTrailManager, owned by the lion) and three sparkles (effect
// sprite 14) that turn round the lion two units up. A new game has 0 in both slots (ClearCurrentSaveData), so every
// lion swirls; SaveGameImpl::SetTimeToCompleteStoryMissions (from cActStructure::DoLevelLocks) picks two at random.
//
// The statue: the lion the save names gets a prop of model 0xCD at its position (scale 1) and an energy glow
// (particles.h's EnergyEmitter) there. Within 10 units of the player the glow adds a particle every eighth frame and
// the statue forces the storm as the next weather (ForceWeather(5, false)); further away it lets the weather change
// again (+0x1DD8 = 8). While collecting, the glow adds a particle each frame the delay is 16 or more. Touching it starts the collecting (bCollecting): gLionCollectDelay counts down from 30 once a
// frame per lion drawn, the statue shrinking to delay / 30 of its size; at 0 the lion is collected: its save slot is
// negated, the weather is forced to the lightning colours (7) with a strike started, sound 0x249 plays, the stats count
// it and the help text is 0x36F for the first lion, 0x370 for the second.
//
// Dumpsters: a map pickup with flag 0x80 (any type), or of type 33 (cPickupRandomStuff: Rand32NonCritical(10) picks what
// it holds, 9 only once mission 0x3B3 is passed), lies in a dumpster (SetAsDumpster): a dynamic prop (model 0xC8 for
// type 33, else 0x3F) turned by the placement's parameter x 0x38E, with the pickup's sprite not drawn and not
// collected by touch. One taken from the map (in the collected list) leaves an open dumpster (0xC9, else 0x50).
// While dumpsters are unlocked (cPickupManager +0x190: locked at Reset, unlocked by ResetWorldDefaults once mission
// 0x3B2 is passed) the player on foot in front of one (IsPlayerNearDumpster) gets the help text 0x36E.
//
// Touching that help box searches the dumpster (dumpsterapp.h): the app opens it (state 3: the open prop), gives what
// it holds (SetAsDumpsterCollected: Process collects it for the player, +0xCE) and closes it again (CloseDumpster).
// Other script pickup types are not ported; a weapon that would replace a different one in its slot waits for the
// phone's "touch to swap" box, which the port does not have, so it stays where it is.
#pragma once
#include <cstdint>
#include <functional>
#include "ctw_types.h"
#include "world/collision.h"
#include <set>
#include <vector>

class Game;
class EnergyEmitter;
struct WorldCamera;

class Pickups {
public:
    // cPickupManager::AddPickup's types (verified against the switch at 0x8967d0): type 33 is RandomStuff (a map
    // placement of it becomes a dumpster), 34 LuckLion, 35 Generic (also AddGenericPickup).
    enum Type { Money = 0, Health = 1, Armour = 2, Bribe = 3, Bat = 4, Pistol = 7, NiteStick = 30, Tazer = 31,
                // type 33 is cPickupRandomStuff; our fork named it RandomStuff, upstream Dumpster. Both names, one value.
                RandomStuff = 33, Dumpster = 33, LuckLion = 34, Generic = 35 };
    struct Pickup {
        uint32_t uid = 0;
        int type = 0;                 // +0xCB
        int texture = 0;              // +0xC8 (ePickupTexture)
        uint16_t colour = 0x7FFF;     // +0xC6
        int32_t pos[3]{};
        int16_t timer = -1;           // +0xC2: lifetime, or the respawn countdown; -1 = none
        int amount = 0;               // +0xD2: ammo or money
        int randomType = 0;           // +0xD4: cPickupRandomStuff::GetRandomPickupType (0..9)
        uint8_t state = 0;            // +0xC0: 0 active, 1 collected (respawning), 4 gone
        int8_t fade = 0;              // +0xCF: 1..31 while fading out, -1 = done
        uint8_t hidden = 0;           // +0x38
        bool inVehicle = false;       // +0xCD: can be collected from a vehicle
        bool ambient = false;         // placed by the map (LoadPickupGridCell)
        int cell = -1;                // the 50-unit sector it belongs to (x * 100 + y)
        bool scriptOwned = false;     // +0xC9: a script keeps it independently of streaming
        uint8_t lionId = 0;           // a luck lion's +0xD1
        bool lionSwirling = false;    // +0xD2: its trails have been taken
        bool sparkles = false;        // the last lion frame drew its three sparkles, at:
        int32_t sparkle[3][3]{};
        bool statue = false;          // +0x98: the lion's statue, a dynamic prop of model 0xCD
        bool statueShown = false;     // the statue is in the world (cEntity::Destroy takes it out)
        int32_t statueScale = 0x1000; // its matrix: MakeScale(statueScale) at the lion's position
        bool dumpster = false;        // +0xCA: in a dumpster (SetAsDumpster)
        uint16_t heading = 0;         // +0xC4: the dumpster's heading
        uint32_t prop = 0;            // +0x98: the dumpster's dynamic prop (its key in dumpsterProps(); 0 none)
        uint32_t randomStuff = 0;     // cPickupRandomStuff +0xD4: what the dumpster holds
        uint8_t collector = 0;        // +0xCC: the player it is collected for
        bool collectNow = false;      // +0xCE: a dumpster's pickup to collect (SetAsDumpsterCollected)
    };
    static constexpr int kLionStatueModel = 0xCD;   // the statue's ePropModel
    // a dynamic prop the pickups make (cDynamicPropManager::CreateDynamicProp): a dumpster, an entity of its sector
    struct DumpsterProp { uint32_t key; int cell; Collision::Prop prop; };
    const std::vector<DumpsterProp>& dumpsterProps() const { return props_; }
    bool dumpstersLocked = true;                     // +0x190 (WorldImpl::LockAllPickupDumpsters)

    Pickups();                                      // cPickupManager::cPickupManager
    void setShared(bool shared) { shared_ = shared; }
    void reset();                                   // cPickupManager::Reset
    void update(Game& g);                           // streaming, cPickupManager::Process and each pickup's Process
    // cBasePickup::ManagedRender, and the lions' frame (lionFrame) once per game frame
    void render(Game& g, const WorldCamera& cam);
    void renderModels(Game& g) const;   // the lions' statues and the dumpsters, with the other props
    // the luck lions' ManagedRender for a frame: the swirl of each lion without a statue (it runs while drawing, after
    // cTrailManager::Render, as cEffectManager::Render has it)
    void lionFrame(Game& g);
    const int8_t* lionTrailIds() const { return lionTrailIds_; }
    uint32_t lionSwirlAngle() const { return lionSwirlAngle_; }
    int8_t lionCollectDelay() const { return lionCollectDelay_; }
    bool lionCollecting() const { return lionCollecting_; }
    uint8_t lionCollectedOne() const { return lionCollectedOne_; }
    EnergyEmitter* lionEmitter() const;              // gLionEmitter (nullptr: none, or gone)
    // cPickupManager::AddPickup (lifetime -1: none). nullptr when there is no such pickup or it is not ported.
    Pickup* add(int type, const int32_t pos[3], int amount, int16_t lifetime, bool mission0x3B3Passed = true);
    // cPickupManager::AddGenericPickup (our fork's: colour, sprite, amount). The default on amount is dropped so a
    // three-argument call resolves unambiguously to the script factory overload below.
    Pickup* addGeneric(const int32_t pos[3], uint16_t colour, int texture, int amount);
    // The script's generic-pickup factory (upstream): script-owned, sprite then colour.
    Pickup* addGeneric(const int32_t pos[3], int texture, uint16_t colour);
    Pickup* addDroppedMoney(int amount, const int32_t pos[3]);       // AddDroppedMoney
    Pickup* addDroppedWeapon(int weaponType, const int32_t pos[3]);  // AddDroppedWeapon
    bool isRunningLow() const { return freeSlots() < 5; }            // cPickupManager::IsRunningLowOnPickups
    static int randomPickupType(const Pickup& p) { return p.randomType; }   // cPickupRandomStuff::GetRandomPickupType
    static int moneyAmmo(const Pickup& p) { return (uint16_t)p.amount; }    // cPickupMoney::Ammo
    // cPickupManager::GetWeaponFromPickUpType: the weapon a pickup type gives (0: none)
    static int weaponFromType(int type);
    static int typeFromWeapon(int weapon);           // AddDroppedWeapon's switch (-1: none)
    const std::vector<Pickup>& list() const { return pickups_; }
    Pickup* find(uint32_t uid);                      // a weak pointer's pickup (nullptr: gone)
    void clear(const std::function<bool(const int32_t pos[3])>& inside);   // Area::ClearEntities' third flag: the ones no script holds
    const Pickup* find(uint32_t uid) const;
    static void setAsDumpsterCollected(Pickup& p, uint8_t player) { p.collector = player; p.collectNow = true; }   // cBasePickup::SetAsDumpsterCollected
    void setState(Pickup& p, uint8_t state);         // cBasePickup::SetState
    // cBasePickup::SetAsDumpster: make a (script) pickup a searchable dumpster, creating its prop. Public so a
    // mission can place one; the map's own dumpsters set this up internally during pickup load.
    void setAsDumpster(Game& g, Pickup& p, int16_t heading);
    void closeDumpster(Game& g, Pickup& p);          // cBasePickup::CloseDumpster
    int getWorld(int index, CtwWorldPickup* out) const;
    int setWorld(Game& g, const CtwWorldPickup* state);
    int removeWorld(uint32_t id);
    uint32_t takeWorldClaim(const Game& g) const;
    int claimWorld(Game& g, uint32_t id, const int32_t position[3], int inVehicle, CtwWorldPickup* out);
    int grantWorld(Game& g, const CtwWorldPickup* state);
    bool allowMelee = true;                          // AllowMeleePickups (+0x191)
    bool allowMoney = true;                          // cPlayer +0x3F9 (the script's AllowMoneyPickups): dead peds' money
    static constexpr int kPoolSize = 30;             // cGamePoolManager's "Pickup" pool

private:
    bool shared_ = false;
    std::vector<Pickup> pickups_;
    uint32_t nextUid_ = 1;
    struct Collected { int32_t x = 0, y = 0; uint8_t type = 0; bool active = false; int16_t timer = 0; };
    Collected collected_[25];                        // cCollectedAmbientPickupStore
    std::set<int> cells_;                            // the streamed-in sectors (x * 100 + y)
    int8_t lionTrailIds_[3] = {-1, -1, -1};          // gLionTrailIDs
    uint32_t lionSwirlAngle_ = 0;                    // gLionSwirlAngle
    uint8_t lionCollectedOne_ = 0xFF;                // collectedOne: the id of the lion collected
    uint32_t lionFrame_ = 0xFFFFFFFF;                // the game frame the lions' frame last ran in
    int8_t lionCollectDelay_ = 0x1E;                 // gLionCollectDelay
    bool lionCollecting_ = false;                    // bCollecting
    EnergyEmitter* lionEmitter_ = nullptr;           // gLionEmitter (in TheParticles())
    void releaseLionTrails();                        // the three gLionTrailIDs released and cleared
    void lionReset();                                // cPickupLuckLion::Reset (from cPickupManager::Reset)
    void collectingFrame(Game& g, Pickup& p);        // ManagedRender's collecting, for a lion past its early outs
    Pickup* addLion(Game& g, const int32_t pos[3], int id);   // AddPickup's case 34
    void destroyed(const Pickup& p);                 // what a pickup's destructor does with the shared state
    void loadCell(Game& g, int cx, int cy);          // LoadPickupGridCell
    // LoadPickupGridCell's loop body (story: the save's script section +0x64 & 0x3000)
    void loadPlacement(Game& g, const Collision::PickupPlacement& d, int cell, uint32_t story);
    // CreateDynamicProp(model, cell), then through its vtable SetRotation(0, 0, heading) and SetPos(pos): the key
    uint32_t createProp(Game& g, int model, int cell, const int32_t pos[3], int16_t heading);
    void destroyProp(uint32_t key);                  // cDynamicProp::Destroy (through the prop's vtable)
    int nearDumpster(const Game& g, const Pickup& p) const;    // IsPlayerNearDumpster: 0 the player, 2 nobody
    void dumpsterFrame(Game& g, Pickup& p);          // cBasePickup::Process, state 0, for a dumpster
    std::vector<DumpsterProp> props_;
    uint32_t nextProp_ = 1;
    Collision* propCollision_ = nullptr;             // the collision the props' shapes are in
    bool addToCollected(const Pickup& p);            // AddToAmbientCollectedList
    bool forceFree();                                // ForceFreePickup
    int touching(const Game& g, const Pickup& p) const;   // IsTouchingPlayer: 0 the player, 2 nobody
    bool eligible(const Game& g, const Pickup& p) const;
    bool collect(Game& g, Pickup& p);                // the pickup's Collect: true to keep counting it as taken
    // the dumpster's prop (+0x98) destroyed and one of model made in its place (CreateDynamicProp, SetMatrix of the
    // old one's matrix)
    void swapDumpsterProp(Game& g, Pickup& p, int model);
    void process(Game& g, Pickup& p);                // cBasePickup::Process
    friend struct PickupsTestAccess;
    int freeSlots() const { return (shared_ ? 256 : kPoolSize) - (int)pickups_.size(); }
};
