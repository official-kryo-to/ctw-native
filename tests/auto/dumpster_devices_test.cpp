// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// A dumpster searched with the controller alone, the keyboard alone, the mouse alone and touch alone: the player has the
// weapon that was in it. The help names the controls of the device in use.
#include "minigame_hands.h"
#include "dumpsterapp.h"
#include "lookups.h"
#include "random.h"
#include "weapons.h"
#include <algorithm>
#include <filesystem>
#include <fstream>

static bool weaponTables() {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "ctw-dumpster-devices-test";
    std::filesystem::create_directories(dir);
    WeaponTables w{};
    for (int32_t& life : w.traceLife) life = 3;
    for (int i = 0; i < 28; ++i) {
        w.info[i].maxAmmo = i <= 4 ? -1 : 500;
        w.info[i].slot = i == 0 ? 0 : i <= 4 ? 1 : i <= 7 ? 2 : 3;
        w.info[i].clip = i <= 4 ? 0 : 3;
        w.info[i].pickupAmmo = 4;
    }
    {
        std::ofstream f(dir / "weapon_tables.bin", std::ios::binary);
        f.write("CTWWPN01", 8);
        f.write((const char*)w.info, sizeof w.info);
        f.write((const char*)w.defaultAmmo, sizeof w.defaultAmmo);
        f.write((const char*)w.traceLife, sizeof w.traceLife);
    }
    return Weapons_Init(dir.string());
}

static DumpsterTables tables() {
    DumpsterTables t;
    for (int i = 0; i < 3; ++i) t.trashSprite[i] = 15 + i;
    for (int r = 0; r < 10; ++r) {
        t.pickupX[r] = 100;
        t.stuffPalette[r] = 3;
        for (int i = 0; i < 5; ++i) { t.itemX[r][i] = 20 + 40 * i; t.itemY[r][i] = 40 + 10 * i; }
    }
    for (int i = 0; i < 36; ++i) { t.pickupSprite[i] = 20; t.pickupPalette[i] = 5; }
    for (int i = 0; i < 29; ++i) { t.outlineSprite[i] = 21; t.stuffType[i] = i - 4; t.stuffOutline[i] = 22; }
    return t;
}

// a pistol (pickup type 7) in a dumpster in front of the player, its search started
static void begin(Game& g, const DumpsterTables& t) {
    static const std::vector<SpriteDef> sprites(40, SpriteDef{0, 0, 0, 0, 0, 0, 60, 40});
    g.playerCar = -1;
    g.player.dead = false;
    g.player.pos[0] = 4 * 4096; g.player.pos[1] = -4096; g.player.pos[2] = 0;
    g.pickups.reset();
    g.dumpsters.reset();
    g.hudText.clearHelp();
    const Collision::PickupPlacement place{0, 0x80 | 7, 0, 4 * 4096, 0, 0};
    int cx, cy;
    Collision::cellOfPos(place.x, place.y, cx, cy);
    g.pickups.loadPlacement(g, place, cx * 100 + cy, 0);
    Pickups::Pickup* box = g.pickups.find(g.pickups.list()[0].uid);
    g.dumpsters.launch(g.pickups, 0, box->uid, box->pos, g.player.pos, g.frame);
    g.dumpsterApp.hasTask = true;
    g.dumpsterApp.unload = false;
    g.dumpsterApp.taskComplete = nullptr;
    g.dumpsterApp.start(g, sprites, t, false);
}

static bool says(Game& g, const char16_t* part) {
    const std::u16string* s = g.hudText.currentHelp();
    return s && s->find(part) != std::u16string::npos;
}

int main() {
    Game& g = TheGame();
    Hands p(g);
    RandInit(11);
    Gui::PlaySfx = nullptr;
    check(weaponTables(), "a synthetic weapon table");
    if ((int)g.mainText_.size() <= 0x19D) g.mainText_.resize(0x19E);
    g.mainText_[0x19D] = u"Remove the bags.";
    const DumpsterTables t = tables();
    DumpsterApp& app = g.dumpsterApp;
    for (Hand hand : kHands) {
        g.playerWeapons = WeaponManager{};
        p.take(hand);
        begin(g, t);
        check(p.wait([&] { return app.window() != nullptr; }), "the intro ends");
        p.frames(3);
        check(app.state() == 0, "the lid is shut");
        check(hand == Hand::Touch || says(g, hand == Hand::Pad ? u"left stick" : u"press W"), "the help says how to open it");
        if (p.points()) p.drag(300, 600, 300, 440, [&] { return app.state() == 0; });
        else { p.up(true); p.frame(); p.up(false); }
        check(p.wait([&] { return app.state() == 2; }) && app.trashCount() == 5, "open: five bags");
        check(says(g, u"Remove the bags.") && says(g, hand == Hand::Pad ? u"LB and RB" : hand == Hand::Touch ? u"." : u"Q and E"),
              "the original's text, and the controls");
        p.act(!p.points()); p.frame(); p.act(false); p.frame();
        check(!g.playerWeapons.inSlot(2) && app.state() == 2, "nothing can be taken from under the bags");
        for (int i = 0; i < 5; ++i) {
            Gui::ThrowableItem* bag = app.trash(0);
            const int before = app.trashCount();
            if (p.points()) {
                const float x = bag->x + 30.f, y = bag->y + 30.f;
                p.drag(x, y, x - 25, y - 25, [&] { return app.trashCount() == before; });
            } else {
                if (i & 1) p.right(true); else p.left(true);
                p.frame();
                check(i & 1 ? bag->vel[0] < 0 : bag->vel[0] > 0, "the left shoulder throws left, the right one right");
                p.release();
                p.frame();
            }
            check(app.trashCount() == before - 1, "a bag thrown out");
        }
        p.frames(60);
        if (p.points()) p.tap(app.pickupButton()->x + 48.f, app.pickupButton()->y + 48.f);
        else { p.act(true); p.frame(); p.act(false); }
        const Weapon* pistol = g.playerWeapons.inSlot(2);
        check(pistol && pistol->type == 5 && pistol->ammo == 8, "the player has the pistol");
        check(p.wait([&] { return !app.active(); }) && !g.dumpsters.launched, "the search is over");
        p.release();
        p.frames(3);
    }
    // Escape leaves with nothing; the swap's box takes the keyboard's key
    g.playerWeapons = WeaponManager{};
    p.take(Hand::Keys);
    begin(g, t);
    p.wait([&] { return app.window() != nullptr; });
    check(g.minigameKey(SDL_SCANCODE_ESCAPE), "Escape is the search's");
    p.frames(2);
    check(!app.active() && !g.playerWeapons.inSlot(2), "it leaves, with nothing");
    if (!failures) std::puts("dumpster devices: ok");
    return failures != 0;
}
