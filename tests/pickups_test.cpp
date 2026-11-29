// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Money, the HUD's cash meter, pickups and peds' dropped goodies, without game data.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "random.h"
#include "trails.h"
#include "lightning.h"
#include "particles.h"
#include <SDL.h>
#include <cstdio>

static int failures;
static void check(bool value, const char* message) {
    if (!value) { std::fprintf(stderr, "FAIL: %s\n", message); ++failures; }
}
struct GameTestAccess {
    static void restarts(Game& g) { g.restart_.hospitals = {{{200 * 4096, 200 * 4096, 0}, 0}}; }
    static void death(Game& g) {   // a frame of it, as Game::tick runs it: the death camera, then the watcher
        if (g.player.dead || g.arrested()) g.updateDeath();
        g.processDeathWatcher();
    }
    static void text(Game& g, int id, const std::u16string& s) {   // a global text string
        if ((int)g.mainText_.size() <= id) g.mainText_.resize((size_t)id + 1);
        g.mainText_[(size_t)id] = s;
    }
};
struct ParticlesTestAccess {
    static int active(const Emitter& e) { return e.alive_; }
    static const Particle& at(const Emitter& e, int i) { return e.parts_[(size_t)i]; }
    static const Particle& newest(const Emitter& e) {
        const int n = (int)e.parts_.size();
        return e.parts_[(size_t)((e.next_ + n - 1) % n)];
    }
};
struct PickupsTestAccess {
    static Pickups::Pickup* lion(Game& g, const int32_t pos[3], int id) { return g.pickups.addLion(g, pos, id); }
    static void place(Game& g, const Collision::PickupPlacement& d) {   // a placement of the player's sector
        int cx, cy;
        Collision::cellOfPos(d.x, d.y, cx, cy);
        g.pickups.loadPlacement(g, d, cx * 100 + cy, 0);
    }
    static void collected(Game& g, const int32_t pos[3], int type) {   // taken from the map, respawning
        Pickups::Pickup p;
        std::copy(pos, pos + 3, p.pos);
        p.type = type;
        p.timer = 0x4650;
        g.pickups.addToCollected(p);
    }
};

int main() {
    SDL_Init(0);
    {   // cPlayer::GiveMoney / TakeMoney clamp to 0 .. 99,999,999
        Game& g = TheGame();
        g.money = 0;
        g.takeMoney(50);
        check(g.money == 0, "money never goes below zero");
        g.giveMoney(99999990);
        g.giveMoney(100);
        check(g.money == 99999999, "money stops at 99,999,999");
        g.money = 0;
    }
    {   // cHudApp::UpdateCash + cCashMeter::Process
        CashMeter meter;
        check(!meter.step(0) && meter.slide() == 0x2A, "with nothing to show the cash stays out of view");
        int frames = 0, sounds = 0;
        while (meter.slide() > 0 && frames < 100) { meter.step(100); ++frames; }
        check(frames == 21 && meter.shown() == 0, "the cash slides in two pixels a frame before counting starts");
        int count = 0;
        while (meter.shown() != 100 && count < 200) { sounds += meter.step(100); ++count; }
        check(meter.shown() == 100 && count > 10 && count < 60, "the shown amount counts up with a growing step");
        check(sounds > 0 && sounds <= count, "each changing count step plays the HUD tick");
        check(meter.text() < 100, "the $ text is made before the last count step, as in the original");
        int out = 0;
        while (meter.slide() < 0x2A && out < 100) { meter.step(100); ++out; }
        check(out == 21, "once the amount agrees the cash slides back out");
        check(CashMeter::widthTemplate(5) == 0 && CashMeter::widthTemplate(42) == 10 && CashMeter::widthTemplate(1234) == 1000 &&
              CashMeter::widthTemplate(12345678) == 1000000, "the meter is placed by an amount of the same digit count");
    }
    {   // a money pickup under the player is collected, fades over 15 frames and goes
        Game& g = TheGame();
        g.pickups.reset();
        g.money = 0;
        g.player.pos[0] = g.player.pos[1] = g.player.pos[2] = 0;
        const int32_t at[3] = {4096, 0, 0};
        Pickups::Pickup* p = g.pickups.add(Pickups::Money, at, 30, 0x3E8);
        check(p && p->texture == 0 && p->colour == 0x3E0, "a small amount of money uses the green dollar");
        const int32_t far[3] = {6 * 4096, 0, 0};
        Pickups::Pickup* big = g.pickups.add(Pickups::Money, far, 150, 0x3E8);
        check(big && big->texture == 0x22, "more than $99 uses the blue dollar");
        g.pickups.update(g);
        check(g.money == 30, "standing within two units collects the money");
        check(g.pickups.list().size() == 2 && g.pickups.list()[0].state == 4, "collected money goes, fading out");
        for (int i = 0; i < 15; ++i) g.pickups.update(g);
        check(g.pickups.list().size() == 1 && g.pickups.list()[0].amount == 150, "after the fade only the far pickup is left");
        check(g.stats.data().foundOnTheStreet == 30, "money found on the street is counted");
        for (int i = 16; i < 499; ++i) g.pickups.update(g);   // (16 frames have passed already)
        check(g.pickups.list().size() == 1 && g.pickups.list()[0].state == 0, "a dropped pickup lasts 1000 / 2 frames");
        g.pickups.update(g);
        check(g.pickups.list()[0].state == 4, "then it goes by itself");
    }
    {   // the pool: dropped pickups need five free slots, AddPickup makes room by force
        Game& g = TheGame();
        g.pickups.reset();
        g.player.pos[0] = 1000 * 4096;
        const int32_t at[3] = {0, 0, 0};
        for (int i = 0; i < 25; ++i) g.pickups.add(Pickups::Money, at, 10, (int16_t)(100 + i));
        check(g.pickups.addDroppedMoney(10, at) != nullptr, "dropped money appears while five pickup slots are free");
        check(!g.pickups.addDroppedMoney(10, at), "no dropped money while fewer than five pickup slots are free");
        check(g.pickups.add(Pickups::Health, at, 0, -1) != nullptr, "AddPickup still adds the pickup");
        int going = 0;
        for (const auto& p : g.pickups.list()) going += p.state == 4;
        check(going == 1 && g.pickups.list()[0].state == 4, "ForceFreePickup takes the dropped pickup with the least time left");
    }
    {   // health from the map: collected only when hurt, then remembered until it respawns
        Game& g = TheGame();
        g.pickups.reset();
        g.player.pos[0] = g.player.pos[1] = 0;
        g.player.health = 127;
        const int32_t at[3] = {0, 0, 0};
        g.pickups.add(Pickups::Health, at, 0, -1);
        g.pickups.update(g);
        check(g.pickups.list()[0].state == 0, "full health leaves the health pickup where it is");
        g.player.health = 40;
        g.pickups.update(g);
        check(g.player.health == 127 && g.pickups.list()[0].state == 1, "a hurt player is healed and the pickup is taken");
        g.pickups.update(g);
        check(g.pickups.list()[0].state == 4, "the collected list takes over and the pickup goes");
    }
    {   // cPed::AssociateWithPlayer and GetAssignedWeapon
        RandInit(0);
        int carrying[4] = {}, rich[4] = {};
        for (int i = 0; i < 2000; ++i) { ++carrying[Pedestrians::moneyTier(0, 0)]; ++rich[Pedestrians::moneyTier(2, 0)]; }
        check(carrying[2] == 0 && carrying[3] == 0 && carrying[1] > 400 && carrying[1] < 800,
              "in a poor zone three peds in ten carry $10");
        check(rich[1] == 0 && rich[0] > 850 && rich[0] < 1150 && rich[3] > 200, "in a rich zone half carry $30 or $60");
        check(Pedestrians::moneyTier(7, 2) == 2, "an unknown affluence keeps the money");
        Pedestrians::Record armed{};
        armed.weapons[0] = 8; armed.weapons[1] = 0; armed.chances[0] = 100; armed.chances[1] = 100;
        check(Pedestrians::assignedWeapon(armed) == 8, "a certain first weapon is always given");
        Pedestrians::Record unarmed{};
        check(Pedestrians::assignedWeapon(unarmed) == 0x1C, "a record without weapons gives none");
    }
    {   // cPed::DropGoodiesWhenDead: the weapon first, otherwise the money, once the body is still
        Game& g = TheGame();
        g.pickups.reset();
        g.player.pos[0] = g.player.pos[1] = 0;
        Pedestrians::Ped p;
        p.body.pos[0] = 20 * 4096;
        p.moneyTier = 2;
        p.body.vel[0] = 2 * 4096;
        g.peds.dropGoodies(g, p);
        check(g.pickups.list().empty(), "a body still sliding drops nothing yet");
        p.body.vel[0] = 0;
        g.peds.dropGoodies(g, p);
        check(g.pickups.list().size() == 1 && g.pickups.list()[0].type == Pickups::Money &&
              g.pickups.list()[0].amount == 30 && g.pickups.list()[0].pos[2] == 0x1800, "money tier two drops $30 1.5 units up");
        Pedestrians::Ped gang = p;
        gang.weapon = 8;
        g.peds.dropGoodies(g, gang);
        check(g.pickups.list().size() == 2 && g.pickups.list()[1].type == 10 && g.pickups.list()[1].pos[2] == 0x1000,
              "an armed ped drops its weapon instead");
        Pedestrians::Ped poor = p;
        poor.moneyTier = 0;
        g.peds.dropGoodies(g, poor);
        check(g.pickups.list().size() == 2, "a ped without money drops nothing");
        check(Pickups::typeFromWeapon(18) == 24 && Pickups::weaponFromType(24) == 18 && Pickups::typeFromWeapon(1) == 30,
              "weapons and pickup types map both ways");
    }
    {   // the hospital takes $200
        Game& g = TheGame();
        GameTestAccess::restarts(g);
        g.money = 150;
        g.player.dead = true;
        const uint32_t spent = g.stats.data().spentOnHealthCare;
        for (int i = 0; i < 100 && g.player.dead; ++i) GameTestAccess::death(g);
        check(!g.player.dead && g.money == 0, "being reborn at the hospital costs up to $200");
        check(g.stats.data().spentOnHealthCare == spent + 150, "the stats count what could be paid");
    }
    {   // script pickups: RandomStuff (type 33) and Generic (type 35), verified against AddPickup at 0x8967d0
        Game& g = TheGame();
        g.pickups.reset();
        const int32_t at[3] = {0, 0, 0};
        Pickups::Pickup* r = g.pickups.add(Pickups::RandomStuff, at, 0, 500);
        check(r && r->texture == 0xF && r->colour == 0x7FFF, "random stuff uses sprite 0xF and colour 0x7FFF");
        check(r && !r->inVehicle && r->timer == -1, "random stuff is on-foot only and never times out");
        check(r && r->randomType >= 0 && r->randomType <= 9, "GetRandomPickupType gives one of ten kinds");
        Pickups::Pickup* ge = g.pickups.add(Pickups::Generic, at, 0, 500);
        check(ge && ge->texture == 3 && ge->colour == 0x440E && !ge->inVehicle && ge->timer == -1,
              "a generic pickup uses sprite 3, colour 0x440E and is not collectible from a vehicle");
        Pickups::Pickup* ag = g.pickups.addGeneric(at, 0x1234, 7, 42);
        check(ag && ag->type == Pickups::Generic && ag->colour == 0x1234 && ag->texture == 7 && ag->amount == 42 &&
              !ag->inVehicle && ag->timer == -1, "AddGenericPickup keeps its colour, sprite and amount");
        // MERGE: our fork asserted luck lions were never created; upstream ports them (addLion), so that assertion is
        // dropped and the lion/statue/dumpster coverage below (from upstream) is authoritative.
    }
    {   // luck lions: the one a save names would be the statue; the others swirl in view with three trails
        Game& g = TheGame();
        g.pickups.reset();
        TheTrails().reset();
        g.player.pos[0] = g.player.pos[1] = g.player.pos[2] = 0;
        uint8_t* code = g.saveGame.codeSection();
        code[0xC1] = 5;
        code[0xC2] = 12;
        const int32_t at[3] = {0, 0, 0};
        Pickups::Pickup* lion = PickupsTestAccess::lion(g, at, 3);
        check(lion && lion->type == Pickups::LuckLion && lion->lionId == 3 && !lion->statue,
              "another lion is placed with its id, without a statue");
        const int32_t eye[3] = {0, -10 * 4096, 2 * 4096};
        g.view.set(eye, 0, 0, 640, 480);   // looking along +y at the lion
        g.pickups.lionFrame(g);
        const int8_t* ids = g.pickups.lionTrailIds();
        const Pickups::Pickup& l = g.pickups.list()[0];
        check(ids[0] == 0 && ids[1] == 1 && ids[2] == 2 && l.lionSwirling, "a lion in view takes three trails");
        // MakeRotation(0, 0, 0) has 8192 on its diagonal: the points are three units out, two units up
        check(l.sparkles && l.sparkle[0][0] == 0x3000 && l.sparkle[0][2] == 0x2000 && l.sparkle[1][1] == 0x3000 &&
              l.sparkle[2][2] == 0x5000, "the swirl's points are the rows of the rotation, 1.5 units each");
        check(g.pickups.lionSwirlAngle() == 0x16, "the swirl turns by 0x16 a frame");
        const int32_t far[3] = {0, 0, 0};
        check(TheTrails().getFree(999u, far) == 3, "the lion owns trails 0 to 2");
        TheTrails().release(3);
        g.pickups.lionFrame(g);
        check(ids[0] == 0 && ids[2] == 2 && TheTrails().getFree(999u, far) == 3, "the trails are taken only once");
        TheTrails().release(3);
        for (int i = 2; i < 47; ++i) g.pickups.lionFrame(g);   // the 47th frame: 47 x 0x16 is past 0x400
        check(g.pickups.lionSwirlAngle() == 0, "past 0x400 the angle starts again");
        g.pickups.update(g);
        check(g.pickups.list().size() == 1 && g.pickups.list()[0].state == 0, "standing on a lion without a statue takes nothing");
        g.view.set(eye, 0x8000, 0, 640, 480);   // looking away
        g.pickups.lionFrame(g);
        check(ids[0] == -1 && ids[1] == -1 && ids[2] == -1 && !g.pickups.list()[0].lionSwirling &&
              !g.pickups.list()[0].sparkles, "out of view the lions' trails are released");
        check(TheTrails().getFree(999u, far) == 0, "and free again");
        TheTrails().release(0);
        g.view.set(eye, 0, 0, 640, 480);
        code[0xC1] = (uint8_t)-5;
        code[0xC2] = (uint8_t)-12;
        g.pickups.lionFrame(g);
        check(ids[0] == -1 && !g.pickups.list()[0].sparkles, "with both save slots negative no lion swirls");
        code[0xC1] = code[0xC2] = 0;   // a new game: every lion swirls
        g.pickups.lionFrame(g);
        check(ids[0] == 0 && g.pickups.list()[0].sparkles, "in a new game every lion swirls");
        g.pickups.reset();
        check(ids[0] == -1 && TheTrails().getFree(999u, far) == 0, "a lion going away releases its trails");
        TheTrails().reset();
    }
    {   // the statue lion: the storm while near it; touched, it shrinks over 30 frames and is collected
        Game& g = TheGame();
        g.pickups.reset();
        TheTrails().reset();
        GameTestAccess::text(g, 0x36F, u"first lion");
        GameTestAccess::text(g, 0x370, u"second lion");
        g.player.pos[0] = g.player.pos[1] = g.player.pos[2] = 0;
        uint8_t* code = g.saveGame.codeSection();
        code[0xC1] = 5;
        code[0xC2] = 12;
        const uint16_t before = g.stats.lionsCollected();
        const int32_t at[3] = {0, 0, 0};
        Pickups::Pickup* lion = PickupsTestAccess::lion(g, at, 12);
        check(lion && lion->statue && lion->statueShown && lion->statueScale == 0x1000 && lion->colour == 0x7FE0 &&
              g.pickups.lionCollectDelay() == 0x1E, "the lion the save game names is placed with its statue");
        EnergyEmitter* glow = g.pickups.lionEmitter();
        check(glow && ParticlesTestAccess::active(*glow) == 0, "the statue lion makes its energy emitter");
        const int32_t eye[3] = {0, -10 * 4096, 2 * 4096};
        g.view.set(eye, 0, 0, 640, 480);
        g.weather.forced = 8;
        g.frame = 8;
        g.pickups.lionFrame(g);
        const Pickups::Pickup& l = g.pickups.list()[0];
        check(g.weather.forced == 5 && g.pickups.lionTrailIds()[0] == -1 && !l.sparkles && l.lionSwirling,
              "within 10 units the statue makes the storm the next weather, and it does not swirl");
        check(ParticlesTestAccess::active(*glow) == 1, "on every eighth frame near it the glow adds a particle");
        g.frame = 9;
        g.pickups.lionFrame(g);
        check(ParticlesTestAccess::active(*glow) == 1, "and not on the others");
        check(!g.pickups.lionCollecting() && g.pickups.lionCollectDelay() == 0x1E && l.statueScale == 0x1000,
              "nothing happens to it before it is touched");
        g.player.pos[0] = 10 * 4096;
        g.pickups.lionFrame(g);
        check(g.weather.forced == 8, "10 units away the weather may change again");
        g.player.pos[0] = 0;
        g.pickups.update(g);
        check(g.pickups.lionCollecting() && g.pickups.list()[0].state == 0, "touching the statue starts the collecting");
        for (int i = 0; i < 16; ++i) g.pickups.lionFrame(g);
        check(g.pickups.lionCollectDelay() == 14 && g.pickups.list()[0].statueScale == 0x800,
              "the statue shrinks to delay / 30 of its size as the delay counts down");
        check(ParticlesTestAccess::active(*glow) == 8, "while the delay is 16 or more the glow adds a particle each frame");
        for (int i = 16; i < 30; ++i) g.pickups.lionFrame(g);
        check(g.pickups.lionCollectDelay() == 0 && g.pickups.list()[0].statueScale == 0x88 &&
              g.pickups.list()[0].state == 0, "thirty frames in it is not collected yet");
        g.pickups.lionFrame(g);
        const Pickups::Pickup& c = g.pickups.list()[0];
        check(c.state == 4 && !c.statueShown && c.statueScale == 0 && !g.pickups.lionCollecting() &&
              g.pickups.lionCollectedOne() == 12 && g.pickups.lionCollectDelay() == -1, "at 0 the lion is collected");
        check(code[0xC2] == (uint8_t)-12 && code[0xC1] == 5, "its save slot is negated");
        check(g.weather.forced == 8 && g.world.timeCycle().weather() == 7 && g.weather.lightningState() == 1,
              "the weather turns to the lightning colours with a strike, and may change again");
        check(g.stats.lionsCollected() == before + 1, "the stats count the lion");
        const std::u16string* help = g.hudText.currentHelp();
        check(help && *help == u"first lion", "the first lion's help text");
        g.pickups.lionFrame(g);
        check(g.pickups.lionCollectDelay() == -1, "the lion collected runs no more");
        g.pickups.reset();   // the other lion: its slot negated, the second help text
        lion = PickupsTestAccess::lion(g, at, 5);
        check(lion && lion->statue, "the other lion the save names has its statue");
        g.pickups.update(g);
        for (int i = 0; i < 31; ++i) g.pickups.lionFrame(g);
        help = g.hudText.currentHelp();
        check(code[0xC1] == (uint8_t)-5 && g.stats.lionsCollected() == before + 2 && help && *help == u"second lion",
              "the second lion's slot is negated and its help text shown");
        g.pickups.reset();
        code[0xC1] = code[0xC2] = 0;
        g.weather.forced = 8;
        TheTrails().reset();
    }
    {   // cLightningMngr: the statue lion struck during a flash takes a bolt; the bolt's random draws and its life
        Game& g = TheGame();
        g.pickups.reset();
        TheTrails().reset();
        TheLightning().reset();
        g.player.pos[0] = g.player.pos[1] = g.player.pos[2] = 0;
        uint8_t* code = g.saveGame.codeSection();
        code[0xC1] = 5;
        code[0xC2] = 12;
        const int32_t at[3] = {0, 0, 0};
        check(PickupsTestAccess::lion(g, at, 12) != nullptr, "the statue lion is placed");
        const int32_t eye[3] = {0, -10 * 4096, 2 * 4096};
        g.view.set(eye, 0, 0, 640, 480);
        g.weather.reset(g, 0);
        g.frame = 4;   // (frame & 7 set: no glow particle)
        g.pickups.lionFrame(g);
        check(!g.weather.flashing() && TheLightning().bolt(0).life == 0, "without a flash the lion takes no bolt");
        g.weather.lionStrike();   // a flash on
        RandInit(0x1234);
        g.pickups.lionFrame(g);
        const uint32_t next = Rand32NonCritical(0);
        const Lightning::Bolt& b = TheLightning().bolt(0);
        check(b.life == 0x1E && b.id == (uint32_t)(uintptr_t)&g.pickups.list()[0] && b.from[0] == 0 && b.from[1] == 0 &&
              b.from[2] == 0x1E000, "during a flash, on a frame with bit 1 clear, a bolt from 30 units above the lion");
        RandInit(0x1234);
        bool points = true;
        for (uint32_t i = 0; i < 16; ++i) {   // length 30 units: seg 0xF00, the bound 0x1E00
            const uint32_t rx = Rand32NonCritical(0x1E00), ry = Rand32NonCritical(0x1E00), rz = Rand32NonCritical(0x1E00);
            points = points && b.points[i][0] == (uint16_t)((rx - 0xF00) >> 4) &&
                     b.points[i][1] == (uint16_t)((ry - 0xF00) >> 4) &&
                     b.points[i][2] == (uint16_t)((rz - 0xF00 + 0x0FFFE200u * i) >> 4);
        }
        check(points, "each point: a jolt of up to length / 32 either way and i sixteenths of the way down, in sixteenths");
        check((int16_t)b.points[15][2] >= -7200 - 0xF0 && (int16_t)b.points[15][2] < -7200 + 0xF0,
              "the last point is fifteen sixteenths of the way down");
        check(Rand32NonCritical(0) == next, "a bolt takes 48 values from the non-critical random stream");
        g.frame = 6;
        g.pickups.lionFrame(g);
        check(TheLightning().bolt(1).life == 0, "on a frame with bit 1 set the lion takes no bolt");
        for (uint32_t f = 12; f <= 28; f += 8) {
            g.frame = f;
            g.pickups.lionFrame(g);
        }
        check(TheLightning().bolt(1).life == 0x1E && TheLightning().bolt(2).life == 0x1E &&
              TheLightning().bolt(3).life == 0x1E, "the next bolts take the next free slots");
        RandInit(77);
        g.frame = 36;
        g.pickups.lionFrame(g);
        const uint32_t after = Rand32NonCritical(0);
        RandInit(77);
        check(after == Rand32NonCritical(0), "with four bolts alive no fifth is made and nothing is drawn");
        TheParticles().update(g.frame, 0, nullptr);   // the frame's process (after the trails)
        check(b.life == 28 && TheLightning().bolt(3).life == 28, "each frame takes 2 from a bolt's life");
        for (int i = 0; i < 12; ++i) TheLightning().process();
        check(b.life == 4 && b.id != 0, "at 4 the bolt still lives");
        TheLightning().process();
        check(b.life == 0 && b.id == 0 && b.points[15][2] == 0 && b.from[2] == 0x1E000 && TheLightning().bolt(3).id == 0,
              "at 2 the bolt is freed, its points cleared and its start kept");
        g.weather.reset(g, 0);
        g.pickups.reset();
        code[0xC1] = code[0xC2] = 0;
        g.weather.forced = 8;
        TheTrails().reset();
        TheLightning().reset();
    }
    {   // cParticleEmitterEnergy: range 10 (1 / range = 409), eight particles
        const int32_t at[3] = {0, 0, 0};
        EnergyEmitter e(at);
        e.addParticle(false);
        const Particle& q = ParticlesTestAccess::at(e, 0);
        check(ParticlesTestAccess::active(e) == 1 && q.colour == 0x3DEF && q.alpha == 1 && q.alphaStep == 1 &&
              q.p[2] == 4090 && q.v[2] == -41 && q.size == 3272 && q.grow == -62 && q.life == 0x64,
              "a glow particle starts 10 units up, sinking, 8 units in size and shrinking, almost clear");
        e.process();
        check(q.p[2] == 4049 && q.size == 3210 && q.alpha == 2 && q.colour == 0x3DEF && e.collectingFrames() == 0,
              "it sinks, shrinks and grows clearer; not collecting, the frames do not count");
        e.addParticle(true);
        e.process();   // (frame 0: an even frame)
        check(e.collectingFrames() == 1 && q.colour == 0x39CE && q.grow == -102 && q.v[2] == -61 && q.size == 3108,
              "collecting, the colours darken and the particles shrink and sink faster");
        int frames = 0;
        while (ParticlesTestAccess::active(e) && frames < 100) { e.process(); ++frames; }
        check(ParticlesTestAccess::active(e) == 0 && frames < 30, "a particle shrunk to nothing goes long before its life");
        e.process();
        check(e.collectingFrames() == 0, "with none left the count starts again");
        for (int i = 0; i < 128; ++i) {
            if (!(i & 3)) e.addParticle(true);
            e.process();
        }
        check(e.collectingFrames() == 128, "the frames count while a particle is alive");
        e.addParticle(true);
        check(ParticlesTestAccess::newest(e).size == 2863, "after 128 frames collected a new particle is a unit smaller");
    }
    {   // dumpsters: the map's pickups in their props, not taken by touch, and the search help in front of one
        Game& g = TheGame();
        g.pickups.reset();
        g.money = 0;
        g.player.dead = false;
        g.player.pos[0] = 8 * 4096;
        g.player.pos[1] = -4096;   // one unit south of the money dumpster below
        g.player.pos[2] = 0;
        const std::u16string search = u"search the dumpster";
        GameTestAccess::text(g, 0x36E, search);
        check(g.pickups.dumpstersLocked, "a new game's dumpsters are locked");
        uint32_t seed = 1;   // a seed whose first draw of ten is 9
        for (RandInit(seed); Rand32NonCritical(10) != 9 && seed < 100000; RandInit(++seed)) {}
        RandInit(seed);
        uint32_t held = 9;
        while (held == 9) held = Rand32NonCritical(10);
        const uint32_t next = Rand32NonCritical(0);
        RandInit(seed);
        PickupsTestAccess::place(g, {0, 0x21, 2, 0, 0, 0});   // random stuff, heading 2 x 0x38E
        check(g.pickups.list().size() == 1 && g.pickups.dumpsterProps().size() == 1, "the random stuff is placed with its dumpster");
        const Pickups::Pickup& stuff = g.pickups.list()[0];
        check(stuff.type == Pickups::Dumpster && stuff.texture == 0xF && stuff.colour == 0x7FFF && stuff.dumpster &&
              stuff.heading == 0x71C && stuff.timer == -1, "random stuff: texture 0xF, white, in a dumpster turned by 0x71C");
        const Collision::Prop& closed = g.pickups.dumpsterProps()[0].prop;
        check(closed.prop == 0xC8 && closed.heading == 0x71C && closed.x == 0 && stuff.prop == g.pickups.dumpsterProps()[0].key,
              "its dumpster is prop 0xC8 at the pickup, at its heading");
        check(stuff.randomStuff == held && Rand32NonCritical(0) == next,
              "what it holds is drawn again while it is 9 and mission 0x3B3 is not passed");
        g.saveGame.setMissionPassed(39, SaveGame::kPassed);   // mission 0x3B3
        RandInit(seed);
        PickupsTestAccess::place(g, {0, 0x21, 0, 0, 0x2000, 0});
        check(g.pickups.list().size() == 2 && g.pickups.list()[1].randomStuff == 9, "with mission 0x3B3 passed it may be 9");
        g.saveGame.setMissionPassed(39, 0);
        PickupsTestAccess::place(g, {50, 0x80, 0, 8 * 4096, 0, 0});   // money in a dumpster
        check(g.pickups.list().size() == 3 && g.pickups.list()[2].dumpster && g.pickups.dumpsterProps().size() == 3 &&
              g.pickups.dumpsterProps()[2].prop.prop == 0x3F && g.pickups.dumpsterProps()[2].prop.heading == 0,
              "any pickup with flag 0x80 lies in a dumpster, prop 0x3F");
        g.pickups.update(g);
        check(g.pickups.list().size() == 3 && g.pickups.list()[2].state == 0 && g.money == 0,
              "what a dumpster holds is not collected by touch");
        check(!g.hudText.help().findInQueue(search), "while the dumpsters are locked no help");
        g.saveGame.setMissionPassed(ActStructure::kMission3B2, SaveGame::kPassed);
        g.actStructure.update(g);   // (no mission: ResetWorldDefaults)
        check(!g.pickups.dumpstersLocked, "with mission 0x3B2 passed ResetWorldDefaults unlocks the dumpsters");
        g.pickups.update(g);
        const HudText::HudString* help = g.hudText.help().findInQueue(search);
        check(help && help->frames == 0xA && g.money == 0, "in front of a dumpster the help 0x36E, for ten frames");
        g.hudText.clearHelp();
        g.player.pos[1] = 4096;   // north of it: behind the dumpster
        g.pickups.update(g);
        check(!g.hudText.help().findInQueue(search), "behind a dumpster no help");
        g.player.pos[1] = -4096;
        g.player.dead = true;
        g.pickups.update(g);
        check(!g.hudText.help().findInQueue(search), "nor for a dead player");
        g.player.dead = false;
        g.saveGame.setMissionPassed(ActStructure::kMission3B2, 0);
        g.actStructure.update(g);
        check(g.pickups.dumpstersLocked, "and locked again without it");
        const int32_t taken[3] = {0, 0x6000, 0};
        PickupsTestAccess::collected(g, taken, 0);
        PickupsTestAccess::place(g, {50, 0x80, 4, 0, 0x6000, 0});
        check(g.pickups.list().size() == 3 && g.pickups.dumpsterProps().size() == 4 &&
              g.pickups.dumpsterProps()[3].prop.prop == 0x50 && g.pickups.dumpsterProps()[3].prop.heading == 4 * 0x38E,
              "a dumpster's pickup in the collected list leaves the open dumpster, prop 0x50");
        PickupsTestAccess::collected(g, taken, 0x21);
        PickupsTestAccess::place(g, {0, 0x21, 0, 0, 0x6000, 0});
        check(g.pickups.dumpsterProps().size() == 4, "random stuff without flag 0x80 in the list leaves nothing");
        PickupsTestAccess::place(g, {0, 0xA1, 0, 0, 0x6000, 0});
        check(g.pickups.dumpsterProps().size() == 5 && g.pickups.dumpsterProps()[4].prop.prop == 0xC9,
              "random stuff with flag 0x80 leaves prop 0xC9");
        g.player.pos[0] = 1000 * 4096;   // far away: the sectors go
        g.pickups.update(g);
        check(g.pickups.list().empty() && g.pickups.dumpsterProps().empty(), "the dumpsters go with their sector");
        g.player.pos[0] = g.player.pos[1] = 0;
        g.pickups.reset();
    }
    {   // the search: touching the help box launches it; the search collects, opens and closes the dumpster
        Game& g = TheGame();
        g.pickups.reset();
        g.dumpsters.reset();
        g.hudText.clearHelp();
        g.money = 0;
        g.player.dead = false;
        g.player.pos[0] = 8 * 4096 + 0x800;
        g.player.pos[1] = -4096;
        g.player.pos[2] = 0;
        g.player.setHeading(0x1234);
        const std::u16string search = u"search the dumpster";
        GameTestAccess::text(g, 0x36E, search);
        g.saveGame.setMissionPassed(ActStructure::kMission3B2, SaveGame::kPassed);
        g.actStructure.update(g);
        PickupsTestAccess::place(g, {50, 0x80, 0, 8 * 4096, 0, 0});    // money in a dumpster
        PickupsTestAccess::place(g, {0, 0x21, 0, 0, 0x6000, 0});       // random stuff, away from the player
        const uint32_t money = g.pickups.list()[0].uid, stuff = g.pickups.list()[1].uid;
        int starts = 0;
        bool random = true;
        int16_t heading = 0;
        g.dumpsters.setDumpsterStart = [&](bool r, int16_t h) { ++starts; random = r; heading = h; };
        g.pickups.update(g);
        check(g.hudText.help().findInQueue(search) && !g.hudText.isTextBoxBeingTouched(), "the help, not touched yet");
        g.cutscene = true;   // (no control: EnableControls(false))
        for (int y = 0; y < 768 && !g.hudText.isTextBoxBeingTouched(); y += 8)
            for (int x = 0; x < 1024 && !g.hudText.isTextBoxBeingTouched(); x += 8) {
                const int touch[2] = {x, y};
                g.hudText.update(false, touch);
                if (!g.hudText.isTextBoxBeingTouched()) g.pickups.update(g);
            }
        check(g.hudText.isTextBoxBeingTouched(), "a touch on the help box: it is being touched");
        g.pickups.update(g);
        check(!starts && !g.dumpsters.launched, "a player not in control does not search");
        g.cutscene = false;
        for (int y = 0; y < 768 && !starts; y += 8)
            for (int x = 0; x < 1024 && !starts; x += 8) {
                const int touch[2] = {x, y};
                g.hudText.update(false, touch);
                g.pickups.update(g);
            }
        // -ATan2(player x - x, y - player y) = -atan2(0x800, 0x1000) x 10430
        check(starts == 1 && g.dumpsters.launched && !random && heading == -4835 && g.player.heading() == 0 &&
              g.dumpsters.pickup == money && g.dumpsters.trash == 5 && g.dumpsters.last[0] == 8 * 4096,
              "in control: he faces the dumpster and the search starts, five bags in it");
        check(g.dumpsters.pickUp(g.pickups, false) == 0 && g.dumpsters.ammo(g.pickups) == 50,
              "the manager's pickup: money, 50");
        for (int i = 0; i < 200; ++i) {   // (the touched help goes)
            g.hudText.update(false);
            g.pickups.update(g);
        }
        check(!g.hudText.help().findInQueue(search) && starts == 1, "no help while the search runs");
        g.dumpsters.trash = 2;
        g.dumpsters.launch(g.pickups, 0, money, g.pickups.find(money)->pos, g.player.pos, g.frame + 0xE0F);
        check(g.dumpsters.trash == 2, "the same dumpster searched again within 0xE10 frames keeps its trash");
        g.dumpsters.launch(g.pickups, 0, money, g.pickups.find(money)->pos, g.player.pos, g.frame + 0x2000);
        check(g.dumpsters.trash == 5, "later it has five bags again");
        g.dumpsters.collectPickUp(g.pickups);
        g.pickups.update(g);
        check(g.money == 50 && g.pickups.find(money) && g.pickups.find(money)->state == 4,
              "CollectPickUp: the next Process collects it for the player");
        Pickups::Pickup* box = g.pickups.find(stuff);
        g.pickups.setState(*box, 3);
        check(box->state == 3 && box->fade == 0, "a dumpster set to 3 does not fade");
        g.pickups.update(g);
        box = g.pickups.find(stuff);
        auto propOf = [&](const Pickups::Pickup& p) {
            for (const Pickups::DumpsterProp& d : g.pickups.dumpsterProps())
                if (d.key == p.prop) return (int)d.prop.prop;
            return -1;
        };
        check(box->state == 0 && propOf(*box) == 0xC9, "opened: the open prop 0xC9, a pickup again");
        g.pickups.setState(*box, 3);
        g.pickups.closeDumpster(g, *box);
        check(box->state == 0 && propOf(*box) == 0xC8, "CloseDumpster: the closed prop 0xC8, state 0");
        g.dumpsters.pickup = stuff;
        check(g.dumpsters.randomPickupType(g.pickups) == (int)box->randomStuff, "random stuff: what it holds");
        g.dumpsters.collectPickUp(g.pickups);
        g.pickups.update(g);
        box = g.pickups.find(stuff);
        check(box && box->state == 1 && box->timer == 0x4650 && box->hidden == 1,
              "cPickupRandomStuff::Collect: collected, respawning in 0x4650");
        g.saveGame.setMissionPassed(ActStructure::kMission3B2, 0);
        g.actStructure.update(g);
        g.dumpsters.reset();
        g.dumpsters.setDumpsterStart = nullptr;
        g.player.pos[0] = g.player.pos[1] = 0;
        g.pickups.reset();
        g.hudText.clearHelp();
    }
    if (!failures) std::puts("PASS: money, cash meter, pickups and dropped goodies");
    return failures ? 1 : 0;
}
