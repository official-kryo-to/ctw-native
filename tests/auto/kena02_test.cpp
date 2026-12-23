// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// KEN_A02 (port/game/kena02.cpp) from its start to passed and to each way it fails, in an empty world with synthetic
// tables: no map, no sequences, no strings of the game. People are put where they would have walked.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "script/ped.h"
#include "script/prop.h"
#include "weapons.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
std::unique_ptr<Mission> KenA02_Create();
static std::string failures;   // on one line at the end: what runs the tests keeps only the last ones
static void check(bool ok, const char* why) { if (!ok) failures += std::string(" [") + why + "]"; }
struct GameTestAccess {
    static void text(Game& g, int id, const std::u16string& s) {
        if ((int)g.mainText_.size() <= id) g.mainText_.resize((size_t)id + 1);
        g.mainText_[(size_t)id] = s;
    }
};
struct PedsTestAccess {
    static void records(Pedestrians& peds) {   // the types 1, 6 and 8, nine sub-types of each
        peds.records_.assign(27, {});
        peds.firstRecord_ = {0, 0, 0, 0, 0, 0, 9, 9, 18};
        for (int i = 0; i < 27; ++i) { peds.records_[i].type = (uint8_t)(i < 9 ? 1 : i < 18 ? 6 : 8); peds.records_[i].subtype = (uint8_t)(i % 9); }
    }
};
struct PropTestAccess {
    static void dummy(PropLibrary& lib) {   // the prop 112, of the kinds 8 and 9
        lib.defs_.resize(113);
        lib.defs_[112].kind = 9;
        lib.defs_[112].shapes = {{1, {0, 0, 0, 4096, 4096, 8192}}};
        PropLibrary::Kind kind{};
        kind.health = 15; kind.bulletDamage = kind.meleeDamage = true;
        lib.kinds_.assign(10, kind);
    }
};
namespace {
using Order = Pedestrians::Ped::Script::Order;
std::string dir;
struct Run {
    std::unique_ptr<Game> game = std::make_unique<Game>();
    Game& g = *game;
    Run() {
        PedsTestAccess::records(g.peds); PropTestAccess::dummy(g.props);
        g.vehicleInfos.assign(0x29, {}); g.dataDir = dir;
        g.hudText.brief.setTitle(u"name"); g.mission = KenA02_Create(); g.mission->start(g);
        frames(2);
    }
    void frames(int n) {
        while (n-- > 0) {
            ++g.frame; ++gEventManager().frameCounter; gEventManager().process();
            g.mission->tick(g); g.script.process(g); g.cutsceneBookend.tick(); g.globalFader.tick(); g.screenFade.tick(); g.secondaryFade.tick();
        }
    }
    void scene() { for (int i = 0; i < 1200 && g.cutscene; ++i) frames(1); check(!g.cutscene, "the scene ends"); frames(2); }
    void put(int32_t x, int32_t y, int32_t z = 0) { g.player.pos[0] = x; g.player.pos[1] = y; g.player.pos[2] = z; }
    bool says(int id) { return g.hudText.objective().findInQueue(g.mission->text(id)) != nullptr; }
    bool brief(int id) {
        for (const BriefNode* n = g.hudText.brief.tree().head(); n; n = n->getNext(true)) if (n->text == g.mission->text(id) && n->child) return true;
        return false;
    }
    bool helps(int id) { return g.hudText.currentHelp() && *g.hudText.currentHelp() == g.mission->text(id); }
    script::Ped who(int type, int sub = -1, int n = 0) {
        for (const auto& p : g.peds.peds) if (p.type == type && (sub < 0 || p.subtype == sub) && !p.body.dead && n-- == 0) return script::Ped::Of(g, p.uid);
        return {};
    }
    void hurt(const script::Ped& ped, int damage) {
        DamageTarget at; at.ped = ped.AsPed();
        if (at.ped) Damage(g, at, DamageInfo::from(DamageInfo::LocalPlayer, 0, (uint32_t)damage, 1));
    }
    void killAll(int type) { for (int i = 0; i < 40 && who(type).IsValid(); ++i) hurt(who(type), 200); frames(3); }
    void hit(int n, int type, script::PlayerHit how = script::kPunch) {
        for (; n > 0 && !g.script.props.empty(); --n) {
            DamageProp(g, *g.script.props.back(), DamageInfo::from(DamageInfo::LocalPlayer, 0, 20, type), how); frames(2);
        }
    }
    void pickup(uint8_t state) { for (const auto& p : g.pickups.list()) const_cast<Pickups::Pickup&>(p).state = state; frames(12); }
    void toDojo() {
        const int32_t mark[3] = {0x15B6E1, -0x6675C, 0};   // (where the scene walks her)
        scene(); put(0x15D47A, -0x5BFD7); frames(3); who(6, 8).SetPosition(mark, true); scene();
    }
    void toPistol() {
        hit(8, 0); frames(195); hit(6, 0, script::kRoundhouse); frames(195); hit(5, 0, script::kKick); frames(230); scene();
    }
    void toDumpster() {
        toPistol(); g.giveWeapon(5, -1, false); frames(65); pickup(1); frames(40);
        g.playerWeapons.cur = 2; frames(120); hit(8, 1); frames(3); scene(); frames(36);
    }
    void toThugs() {
        toDumpster(); put(0x188A66, -0x56B5C); frames(3); scene(); pickup(3); pickup(1); put(0x1D1199, -0x38DC2); frames(14); scene();
    }
    void toRoof() {
        toThugs(); put(0x1DA947, -0x6923D); frames(3); check(helps(1337), "by the lookout he is told how to aim");
        put(0x1C3DC2, -0x68EE1); frames(5); put(0x1C5B47, -0x551D6); frames(14);
    }
};

void passes() {
    Run r; Game& g = r.g;
    check(g.cutscene && std::abs(g.player.pos[1] + 0x3D0CC) < 0x2000, "it opens with the player at the restaurant's door");
    r.scene();
    check(r.says(1352) && g.script.props.size() == 1 && g.wanted.maxLevel() == 0, "then he is sent to the dojo, where the dummy stands");
    r.toDojo();
    check(r.who(6, 8).IsValid() && r.helps(1327), "Ling comes, and the first lesson is to punch");
    check(g.seqCamera.active && g.fovOverride > 0, "under the dojo's own camera");
    r.hit(8, 0);
    check(r.helps(1327) && g.script.props[0]->health == 127, "eight punches in no time are not enough yet, and the dummy is as new");
    r.put(0, 0); r.frames(3);
    check(r.says(1374) && !g.seqCamera.active && !g.hudText.currentHelp(), "outside he is called back, and has his camera again");
    r.put(0x15B6E1, -0x6675C); r.frames(4);
    check(r.helps(1327) && g.seqCamera.active, "and goes on when he is");
    r.frames(195); check(r.helps(1329), "after five seconds it is the roundhouse kick");
    r.hit(5, 0, script::kRoundhouse); r.frames(195); check(r.helps(1329), "of which five are too few");
    r.hit(1, 0, script::kRoundhouse); r.frames(35); check(r.helps(1330), "six will do");
    r.hit(4, 0, script::kKick); r.frames(155); r.hit(1, 0, script::kKick);
    { const auto& a = r.who(6, 8).AsPed()->playAnim; check((a.pending ? a.next : a.cur).upper == 0xF6, "Ling claps"); }
    r.frames(75); r.scene();
    check(g.pickups.list().size() == 1 && r.helps(1331), "after five flying kicks Ling puts a pistol down");
    g.giveWeapon(5, -1, false); r.frames(65); r.pickup(1); r.frames(40);
    check(g.playerWeapons.noSwitchPrimary && r.helps(1328), "he has it, but not in his hand");
    g.playerWeapons.cur = 2; r.frames(120); check(r.helps(1334), "in his hand, he is to shoot");
    r.hit(3, 0); r.hit(7, 1);
    check(!g.cutscene && g.script.props[0]->smashable, "punches do not count, and after seven shots the dummy is done for");
    r.hit(1, 1); r.frames(3); check(g.cutscene && r.who(6, 6).IsValid() && g.script.props[0]->smashed, "the eighth breaks it, and Kenny looks in");
    r.scene();
    check(r.says(1360) && !g.playerWeapons.inSlot(2) && g.fovOverride == 0 && !r.who(6, 6).IsValid(), "the pistol stays there; Ling leads the way");
    r.frames(36); check(!g.pickups.dumpstersLocked && g.pickups.list().back().amount == 34, "to a pistol in a dumpster");
    r.put(0x188A66, -0x56B5C); r.frames(3); r.scene(); check(r.says(1361), "which he is to search");
    r.pickup(3); r.pickup(1); check(r.says(1389), "with it he goes to the restaurant");
    g.giveWeapon(5, 34, false); r.put(0x1D1199, -0x38DC2); r.frames(14);
    check(g.cutscene && !r.says(1363), "there somebody shoots Ling"); r.scene();
    const Weapon* gun = g.playerWeapons.inSlot(2);
    check(r.says(1363) && gun && gun->ammoCount() == 34, "after that he has the rounds he had");
    check(r.who(8, -1, 2).IsValid() && !r.who(8, -1, 3).IsValid() && !r.who(8, -1, 1).IsTargetable(), "a lookout and two more wait, not aimed at yet");
    r.put(0x1DA947, -0x6923D); r.frames(3); r.put(0x1C3DC2, -0x68EE1); r.frames(3);
    check(r.who(8, -1, 1).IsTargetable(), "then they are");
    int32_t aim[3] = {0, 0, 0};
    for (const auto& p : g.peds.peds) if (p.type == 8 && p.script.pending.point[0] == 1857822) std::copy(p.script.pending.point, p.script.pending.point + 3, aim);   // (nobody is ticked: it waits)
    check(aim[0] == 1857822, "and one makes for his cover");
    r.killAll(8); r.frames(12); check(r.says(1366) && r.who(6).IsValid() && r.who(8).IsValid(), "all dead, one is on the roof beating the owner");
    check((bool)r.who(8).AsPed()->script.constraint, "which he does not leave");
    bool swings = false;
    for (int i = 0; i < 100 && !swings; ++i) { r.frames(1); const auto& a = r.who(8).AsPed()->playAnim; swings = a.pending && a.next.upper == 0xE8; }
    check(swings, "he swings his bat at him");
    r.put(0x1C7DEB, -0x4671E, 0xC000); r.frames(14);
    check(r.who(8).GetWeapon(2) == 5 && r.who(8).IsTargetable(), "who turns on the player with a gun when he comes up");
    r.killAll(8); r.put(0x1C7DEB, -0x4671E, 0); r.frames(33); check(r.says(1371), "with him dead he is to see to the owner");
    r.put(0x1D69C2, -0x42AE1, 0); r.frames(4); check(!g.cutscene, "not from the street below");
    r.put(0x1D69C2, -0x42AE1, 0xC000); r.frames(6); check(g.cutscene, "but on the roof"); r.scene();
    r.frames(50); check(g.mission->outcome() == Mission::kRunning, "that is not yet the end");
    for (int id = 1346; id <= 1351; ++id) check(r.brief(id), "the brief has each of its main objectives");
    r.frames(20); check(g.mission->outcome() == Mission::kPassed && !g.playerWeapons.noSwitchSecondary, "two seconds later it is passed");
}

void skips() {   // the way through the dojo, on a second try
    Run r; Game& g = r.g;
    GameTestAccess::text(g, 0x166, u"Touch here to skip");
    r.scene(); r.frames(3);
    check(g.tripSkip.count() == 1 && r.brief(1346), "one place to skip to; the brief has the way to the dojo");
    g.tripSkip.setCurrent(0);
    g.tripSkip.displayingMessage(g, true);
    for (int i = 0; i < 60; ++i) { g.hudText.update(false); r.frames(1); }
    for (int y = 0; y < 768 && g.tripSkip.displaying(); y += 8)
        for (int x = 0; x < 1024 && g.tripSkip.displaying(); x += 8) { const int touch[2] = {x, y}; g.hudText.update(false, touch); }
    check(!g.tripSkip.displaying(), "the offer is taken");
    r.frames(25);
    check(g.player.pos[0] == 1916108 && g.player.pos[1] == -236707, "he is outside the restaurant");
    check(g.script.props.empty(), "and the dummy is gone");
    r.scene();
    const Weapon* gun = g.playerWeapons.inSlot(2);
    check(gun && gun->type == 5 && gun->ammoCount() == 17, "with the dumpster's pistol");
    for (int i = 0; i < 60; ++i) { g.hudText.update(false); r.frames(1); }
    check(r.says(1363) && r.brief(1350), "Ling is shot, and he goes after them");
    r.put(0x1DA947, -0x6923D); r.frames(3); check(r.helps(1337), "the mission goes on from there");
}

void fails() {
    const auto end = [](Run& r, int frames, const char* why) { r.frames(frames); check(r.g.mission->outcome() == Mission::kFailed, why); };
    { Run r; r.toDojo(); r.g.player.dead = true; end(r, 3, "the player's death fails it"); check(!r.g.seqCamera.active, "and gives his camera back"); }
    { Run r; r.toDojo(); r.hurt(r.who(6, 8), 5); r.frames(3); check(r.g.mission->outcome() == Mission::kRunning, "hurt, Ling makes for the door");
      const int32_t before[3] = {0x155FAE, -0x67F33, 0}, behind[3] = {0x150FAE, -0x67F33, 0};
      r.who(6, 8).SetPosition(before, true); r.frames(12); r.who(6, 8).SetPosition(behind, true); r.frames(20); end(r, 66, "gone through it, and it is failed"); }
    { Run r; r.toDojo(); r.toDumpster(); r.hurt(r.who(6, 8), 5); end(r, 52, "hurt on the way she flees, and it is failed"); }
    { Run r; r.toDojo(); r.toRoof(); r.frames(460); check(r.says(1367), "the owner cannot take much more");
      r.frames(450); end(r, 60, "nor does he: failed"); }
    { Run r; r.toDojo(); r.toRoof(); r.put(0x1C7DEB, -0x4671E, 0xC000); r.frames(14); r.put(0, 0); end(r, 52, "left with the thug on the roof: failed"); }
}
}

int main() {
    const auto path = std::filesystem::temp_directory_path() / "ctw-kena02-synthetic";
    std::filesystem::create_directories(path);
    dir = path.string();
    static WeaponTables w{}; for (int32_t& life : w.traceLife) life = 3;
    w.info[2].slot = 1; w.info[2].maxAmmo = w.info[2].clip = 1; w.info[5].slot = 2; w.info[5].maxAmmo = 999; w.info[5].clip = 17;
    std::ofstream weapons(path / "weapon_tables.bin", std::ios::binary);
    weapons.write("CTWWPN01", 8).write((const char*)w.info, sizeof w.info).write((const char*)w.defaultAmmo, sizeof w.defaultAmmo).write((const char*)w.traceLife, sizeof w.traceLife);
    std::ofstream text(path / "e_ken_a02.gxt", std::ios::binary);   // a letter for each string
    const uint16_t count = 63, length = 1;
    text.write("DS_GXT", 6).write((const char*)&count, 2);
    for (uint16_t c = 'A'; c < 'A' + count; ++c) text.write((const char*)&length, 2).write((const char*)&c, 2);
    weapons.close(); text.close();
    check(Weapons_Init(dir), "the synthetic weapon table loads");
    gEventManager().init();
    passes();
    skips();
    fails();
    std::filesystem::remove_all(path);
    std::printf("KEN_A02%s\n", failures.empty() ? " ok" : failures.c_str());
    return !failures.empty();
}
