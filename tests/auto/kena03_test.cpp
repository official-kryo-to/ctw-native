// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// KEN_A03 from its start to passed, and to each of its failures, on a synthetic world without the game's files: the
// scenes have no sequences here and end at once, the player is put where the script waits for him, and the safehouse's
// door and the trade app's end are told to the script as the game tells them.
#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#define private public
#define protected public
#include "game.h"
#include "padinput.h"
#include "script/world.h"
#undef private
#undef protected

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

namespace {
constexpr int32_t kHome[3] = {1543536, 92078, 0}, kFirst[3] = {864256, 1908736, 0}, kSecond[3] = {2537840, 1785896, 0};
constexpr uint32_t kAcid = TradeManager::kAcid, kCoke = TradeManager::kCoke;

struct Play {
    std::unique_ptr<Game> owner = std::make_unique<Game>();
    Game& g = *owner;
    Mission::Outcome outcome = Mission::kRunning;

    Play() {
        gEventManager().init();
        g.vehicleInfos.resize(0x44);
        std::memset(g.vehicleInfos.data(), 0, g.vehicleInfos.size() * sizeof(VehicleInfo));
        for (VehicleInfo& v : g.vehicleInfos) {
            const auto s16 = [&](int at, int16_t value) { std::memcpy(v.raw + at, &value, 2); };
            const auto s32 = [&](int at, int32_t value) { std::memcpy(v.raw + at, &value, 4); };
            s16(0x28, 2 << 12); s16(0x2A, 4 << 12); s16(0x2C, 1 << 12); s16(0x38, 0x800);
            s32(0x50, 1 << 12); s32(0x10C, 2);
        }
        g.peds.records_.clear();
        g.peds.firstRecord_.clear();
        for (int type = 0; type < 0x14; ++type) {
            g.peds.firstRecord_.push_back((uint16_t)g.peds.records_.size());
            for (int sub = 0; sub < 3; ++sub) {
                Pedestrians::Record r{};
                r.type = (uint8_t)type;
                r.subtype = (uint8_t)sub;
                g.peds.records_.push_back(r);
            }
        }
        g.mainText_.resize(0x52F);
        g.mainText_[0x164] = u"Touch to trade";
        g.mainText_[0x5C] = u"Failed";
        g.mainText_[0x3F2] = u"No money";
        g.safehouses.count_ = 1;
        g.safehouses.loaded_ = true;
        g.safehouses.info_[0].status = 2;
        g.pda.bodyTexture_ = 1;   // (never drawn here)
        g.trade.setPlayerCapacity(50);
        g.trade.setStashCapacity(100);
        g.trade.addPlayerInventory(TradeManager::kWeed, 9, 10);
        g.trade.addStashInventory(kAcid, 7, 10);
        for (int level = 0; level < 8; ++level) {   // stars of the test's own, each further than the last
            g.wanted.tables_.levels[level].threshold = level < 7 ? level * 0x50 : 0x2000;
            if (level < 7) g.wanted.tables_.takeDownsPerCopCar[level] = 1;
        }
        g.money = 100;
        g.actStructure.initialise(g, false);
        check(g.startMission("kena03"), "the mission is there");
        g.safehouses.active_ = 0;   // (the launch lets go of the one he was near; the scan is not run here)
        for (int id = 0x52F; id < 0x560; ++id) g.mission->text_.push_back(u"text " + std::u16string(1, (char16_t)(u'A' + id - 0x52F)));
    }
    ~Play() {
        g.mission.reset();
        g.pda.bodyTexture_ = 0;
    }
    void frames(int n) {
        while (n-- > 0) {
            ++gEventManager().frameCounter;
            gEventManager().process();
            g.actStructure.update(g);
            if (g.mission) {
                g.mission->tick(g);
                if (g.mission->finished()) {
                    outcome = g.mission->outcome();
                    g.mission.reset();
                    g.actStructure.setOnMission(g, false);
                }
            }
            g.script.process(g);
            g.updateHudText();
            g.globalFader.tick();
            g.screenFade.tick();
        }
    }
    // frames until it is so; false: it never was
    bool until(const std::function<bool()>& test, int most = 1500) {
        while (most-- > 0) { if (test()) return true; frames(1); }
        return test();
    }
    void put(const int32_t at[3]) { std::copy(at, at + 3, g.player.pos); }
    bool has(int id) { return g.hudText.objective_.current() && g.hudText.objective_.current()->text == g.mission->text(id); }
    uint32_t held(uint32_t id) { uint32_t n = 0; g.trade.playerInventory(id, &n, nullptr); return n; }
    uint32_t stashed(uint32_t id) { uint32_t n = 0; g.trade.stashInventory(id, &n, nullptr); return n; }
    Pedestrians::Ped* ped(int type, int sub = 0) {
        for (auto& p : g.peds.peds) if (p.type == type && p.subtype == sub && p.script.on) return &p;
        return nullptr;
    }
    bool waitsAtDoor() { return g.safehouses.left_.valid(); }
    void leaveHouse() {
        const CallBack left = g.safehouses.left_;
        g.safehouses.left_ = {};
        if (left.valid()) left.fn();
    }
    // the box itself, not its place in the queue: only what is on the screen can be touched
    bool tradeBoxUp() {
        const auto* s = g.hudText.help().current();
        return s && s->text == g.mainText_[0x164] && s->callback;
    }
    bool touchTrade() {
        if (!until([&] { return tradeBoxUp(); })) return false;
        g.hudText.help().heedTouchEvent();
        return g.trade.isTrading();
    }

    bool toHouse() {
        if (!until([&] { return has(0x53C); })) return false;
        put(kHome);
        return until([&] { return waitsAtDoor(); });
    }
    bool toFirstDeal() {
        if (!toHouse()) return false;
        g.trade.removeStashInventory(kAcid, 5);
        g.trade.addPlayerInventory(kAcid, 5, 20);
        leaveHouse();
        if (!until([&] { return ped(7) != nullptr; })) return false;
        put(kFirst);
        return until([&] { return tradeBoxUp(); });
    }
    bool toEmail() {
        if (!toFirstDeal() || !touchTrade()) return false;
        g.trade.removePlayerInventory(kAcid, 5);
        g.closePda();
        return until([&] { return g.emails.hasBeenSent(0x5CD); });
    }
    bool toSecondDeal() {
        if (!toEmail()) return false;
        g.emails.markRead(g.emails.find(0x5CD));
        if (!until([&] { return has(0x540); })) return false;
        put(kSecond);
        return until([&] { return tradeBoxUp(); });
    }
};
}

static void passes() {
    Play p;
    Game& g = p.g;
    check(p.held(TradeManager::kWeed) == 5 && p.stashed(kAcid) == 5, "the stash holds the mission's acid and he has little of his own");
    check(g.wanted.maxLevel_ == 1 && g.population.ambientCop == 0, "the police leave the first deal alone");
    check(!g.cutscene && p.until([&] { return g.cutscene; }, 20), "Kenny's scene has the controls");
    check(p.until([&] { return p.has(0x53C); }) && !g.cutscene, "then he is sent to the apartment");
    check(g.trade.activePdaTutorial() == 0 && !p.waitsAtDoor(), "with the stash's tutorial, and nobody waits at the door yet");
    check(p.toHouse(), "near the apartment the mission waits for him to come out");

    p.leaveHouse();
    check(g.cutscene, "he is held at the door");
    p.frames(62);
    check(!g.cutscene && p.waitsAtDoor() && !p.ped(7), "without the acid it is the apartment again");
    g.trade.removeStashInventory(kAcid, 5);
    g.trade.addPlayerInventory(kAcid, 5, 20);
    p.leaveHouse();
    p.frames(63);
    Pedestrians::Ped* buyer = p.ped(7);
    check(buyer && buyer->body.pos[0] == kFirst[0] && buyer->body.pos[1] == kFirst[1], "with it the buyer is at his place");
    check(g.trade.activePdaTutorial() == 3 && p.has(0x53F), "and he is sent there");
    int on = 0;
    for (const RadarBlip& b : g.blips) on += b.entity && buyer && b.entity == buyer->uid;
    check(on == 2, "the buyer is on the radar and at its edge");

    p.put(kFirst);
    check(p.touchTrade() && g.trade.dealer() == 0x409 && g.trade.activePdaTutorial() == 9, "the help box starts the trade");
    g.closePda();
    p.frames(3);
    check(!p.g.emails.hasBeenSent(0x5CD) && p.held(kAcid) == 5 && p.touchTrade(), "unsold, it can be started again");
    g.trade.removePlayerInventory(kAcid, 5);
    g.closePda();
    check(g.trade.activePdaTutorial() == 3 && g.cutscene, "all sold: the scene with the camera");
    check(p.until([&] { return g.emails.hasBeenSent(0x5CD); }) && g.wanted.maxLevel_ == 6, "the police are back, and an email comes");
    check(!g.cutscene && g.population.ped == 100, "and the town and the controls are his");
    Pedestrians::Ped* seller = p.ped(1, 2);
    check(seller && seller->proofs != 0, "nothing hurts the seller until it is read");
    p.frames(300);
    check(g.emails.find(0x5CD) >= 0 && !p.has(0x540), "it waits for him to read it");
    g.emails.markRead(g.emails.find(0x5CD));
    const bool sent = p.until([&] { return p.has(0x540); }, 90);
    seller = p.ped(1, 2);
    check(sent && seller && seller->proofs == 0, "read, he is sent to the seller");

    p.put(kSecond);
    check(p.touchTrade() && g.trade.dealer() == 0x3F9 && g.trade.activePdaTutorial() == 0xA, "the second trade");
    check(!g.player.heededByPeds && !g.player.heededByPolice, "nobody disturbs him in it");
    uint32_t quantity = 0, price = 0;
    g.trade.getTrade(kCoke, &quantity, &price);
    check(quantity == 5 && price == 5, "five bags of coke at five");
    g.trade.openTrade();
    for (uint32_t i = 0; i < 6; ++i) {
        TradeManager::Offer& o = g.trade.offer(TradeManager::kDealerOffers, i);
        if (o.quantity) g.trade.transfer(g, o, o.quantity);
    }
    check(p.held(kCoke) == 5 && g.money == 75, "bought");
    g.closePda();
    check(p.until([&] { return g.cars.size() == 2; }), "two police cars come");
    p.frames(40);
    if (g.cars.size() == 2) {
        const Vehicle& a = g.cars[0];
        check(p.ped(0xA) && p.ped(0xA)->vehicle == a.uid && std::abs(a.vel[0]) + std::abs(a.vel[1]) > 0x3C000, "at speed, each with its man");
    }
    check(p.until([&] { return g.trade.activePdaTutorial() == 1; }), "then he has to get home");
    check(script::ScriptPlayer{g}.GetWantedLevel() == 2 && !g.cutscene && !p.ped(1, 2), "wanted, and the seller is gone");
    check(g.player.heededByPeds && g.player.heededByPolice, "the police see him on his way");

    p.put(kHome);
    check(p.until([&] { return p.waitsAtDoor(); }), "home again");
    check(!g.player.heededByPeds && !g.player.heededByPolice, "but not by the apartment");
    p.leaveHouse();
    check(script::ScriptPlayer{g}.GetWantedLevel() == 0, "the police have lost him");
    p.frames(62);
    check(p.outcome == Mission::kRunning && p.waitsAtDoor(), "not with the coke still on him");
    g.trade.removePlayerInventory(kCoke, 5);
    g.trade.addStashInventory(kCoke, 5, 5);
    p.leaveHouse();
    p.frames(63);
    check(p.outcome == Mission::kPassed && g.actStructure.isMissionPassed(g, 0x3B3), "the mission is passed");
    check(g.player.heededByPeds && g.player.heededByPolice, "and the ignoring over");
    check(!g.cutscene && !g.emails.hasBeenSent(0x5CD) && p.stashed(kCoke) == 5 && g.population.ambientCop == 100,
          "the coke is his to keep and the rest is put back");
}

static void failed(Play& p, const char* why) {
    check(p.outcome == Mission::kFailed && !p.g.cutscene && p.g.trade.activePdaTutorial() == 3 && !p.held(kAcid) &&
          !p.g.emails.hasBeenSent(0x5CD) && !p.g.actStructure.isMissionPassed(p.g, 0x3B3), why);
}

// The pad's way to touch the help box (Game::updateHudText): the left shoulder and the D-pad's up together
static void padTouches() {
    HostPad pad;
    pad.connected = true;
    const auto hold = [&](bool lb, bool up) { pad.lb = lb; pad.up = up; Host_TestPad(&pad); };
    Play p;
    Game& g = p.g;
    check(p.until([&] { return p.has(0x53C); }), "the way to the apartment");
    hold(true, true);
    p.frames(30);
    check(!g.pdaOpen_ && !g.trade.isTrading() && p.outcome == Mission::kRunning && p.has(0x53C), "without the box the buttons do nothing");
    hold(false, false);
    check(p.toFirstDeal() && p.until([&] { return p.tradeBoxUp() && g.hudText.help().areTouchesToBeHeeded(); }), "the box is up");
    hold(true, false);
    p.frames(3);
    hold(false, true);
    p.frames(3);
    check(!g.trade.isTrading() && p.tradeBoxUp(), "one of the two alone does not touch it");
    hold(true, true);
    p.frames(1);
    check(g.trade.isTrading() && g.pdaOpen_ && g.trade.dealer() == 0x409, "both start the trade");
    hold(false, false);
    g.trade.removePlayerInventory(kAcid, 5);
    g.closePda();
    check(p.until([&] { return g.emails.hasBeenSent(0x5CD); }), "and the mission goes on from it");
    pad.lb = pad.up = true;
    check(PadInput_TouchesHud(pad, -1) && PadInput_TouchesHud(pad, 7) && !PadInput_TouchesHud(pad, 8) &&
          !PadInput_TouchesHud(pad, 0xD), "nor from the vehicles 8 and 0xD");
    pad.connected = false;
    check(!PadInput_TouchesHud(pad, -1), "nor without a pad");
    Host_TestPad(nullptr);
}

static void kill(Pedestrians::Ped* p) {
    if (!p) return;
    p->body.dead = true;
    Pedestrians::signalDeath(*p);
}

int main() {
    SDL_Init(0);
    passes();
    padTouches();
    {
        Play p;
        check(p.toFirstDeal(), "the first deal");
        kill(p.ped(7));
        p.frames(10);
        check(p.outcome == Mission::kRunning, "a moment to see it");
        p.frames(30);
        failed(p, "the buyer's death fails it");
    }
    {
        Play p;
        check(p.toFirstDeal(), "the first deal");
        if (Pedestrians::Ped* buyer = p.ped(7)) gEventManager().event(buyer->handles.whenDamaged);
        p.frames(40);
        failed(p, "an attack on the buyer fails it");
    }
    {
        Play p;
        check(p.toSecondDeal(), "the second deal");
        p.g.money = 4;
        check(!p.touchTrade(), "no trade without money");
        p.frames(40);
        failed(p, "nor any mission");
    }
    {
        Play p;
        check(p.toSecondDeal(), "the second deal");
        p.g.money = 20;
        uint32_t quantity = 0;
        check(p.touchTrade() && p.g.trade.getTrade(kCoke, &quantity, nullptr) && quantity == 1, "a poor man is offered one bag");
        p.g.closePda();
        p.g.player.dead = true;
        p.frames(3);
        failed(p, "his death fails it");
    }
    {
        Play p;
        check(p.toEmail(), "the email");
        p.g.arrested_ = true;
        p.frames(3);
        failed(p, "his arrest fails it");
    }
    if (!failures) std::puts("kena03_test: ok");
    return failures;
}
