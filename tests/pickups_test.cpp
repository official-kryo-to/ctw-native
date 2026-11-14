// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Money, the HUD's cash meter, pickups and peds' dropped goodies, without game data.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "random.h"
#include "trails.h"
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
struct PickupsTestAccess {
    static Pickups::Pickup* lion(Game& g, const int32_t pos[3], int id) { return g.pickups.addLion(g, pos, id); }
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
        const int32_t eye[3] = {0, -10 * 4096, 2 * 4096};
        g.view.set(eye, 0, 0, 640, 480);
        g.weather.forced = 8;
        g.pickups.lionFrame(g);
        const Pickups::Pickup& l = g.pickups.list()[0];
        check(g.weather.forced == 5 && g.pickups.lionTrailIds()[0] == -1 && !l.sparkles && l.lionSwirling,
              "within 10 units the statue makes the storm the next weather, and it does not swirl");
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
    if (!failures) std::puts("PASS: money, cash meter, pickups and dropped goodies");
    return failures ? 1 : 0;
}
