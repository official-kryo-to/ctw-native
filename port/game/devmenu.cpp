// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "devmenu.h"
#include "game.h"
#include "hud.h"
#include "plugins.h"
#include "porterui.h"
#include "shops.h"
#include "safecracking.h"
#include "bombdisposal.h"
#include "emptytheboot.h"
#include "drugvanslash.h"
#include "sound.h"
#include "script/world.h"
#include "os/os.h"
#include <SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
std::string onOff(bool v) { return v ? "on" : "off"; }

// A Game-backed wallet for the drug market (ctw::IWallet binds to the player's money, cPlayer::Give/TakeMoney).
struct GameWallet : ctw::IWallet {
    Game& g;
    explicit GameWallet(Game& game) : g(game) {}
    int32_t money() const override { return g.money; }
    void giveMoney(uint32_t amount) override { g.giveMoney(amount); }
    void takeMoney(uint32_t amount) override { g.takeMoney(amount); }
};

// the first mission's places, for jumping about while testing it
struct Place { const char* name; float x, y; };
constexpr Place kPlaces[] = {
    {"Jetty (Huang out of the water)", -307.74f, -40.05f},
    {"The car to steal", -281.78f, -64.5f},
    {"Kenny's restaurant", 325.86f, -57.59f},
    {"Huang's apartment", 364.08f, 25.02f},
    {"Airport", 1762.45f, -66.53f},
};

const char* const kSequences[] = {
    "CSS_KEN_A01_NewIntro1.seq", "CSS_KEN_A01_PlaneLand.seq", "CSS_KEN_A01_NewIntro2.seq", "CSS_Ken_A01_Splash.seq",
    "CSS_KEN_A01_LeaveWater.seq", "CSS_KEN_A01_SCENE_02.seq", "CSS_Ken_A01_Safehouse.seq",
};
}

void DevMenu::toggle() {
    open_ = !open_;
    Host_PopText();   // (whatever was typed before it opened is not the field's)
}

void DevMenu::build(Game& g) {
    rows_.clear();
    auto action = [this](std::string label, std::function<void()> run) {
        Row r;
        r.label = std::move(label);
        r.run = std::move(run);
        rows_.push_back(std::move(r));
    };
    auto toggleRow = [this](std::string label, bool* flag) {
        Row r;
        r.label = std::move(label);
        r.value = [flag] { return onOff(*flag); };
        r.change = [flag](int) { *flag = !*flag; };
        r.run = [flag] { *flag = !*flag; };
        rows_.push_back(std::move(r));
    };
    switch (page_) {
    case 0:   // Overlay
        toggleRow("Debug information", &g.showDebug);
        toggleRow("Collision and roads in the world", &g.showCollision);
        break;
    case 1: {   // Missions
        Row r;
        r.label = "Running";
        r.value = [&g] { return std::string(g.mission ? "a mission" : "none"); };
        rows_.push_back(std::move(r));
        action("Start: Arrival in Liberty (kena01)", [this, &g] {
            g.stopSequence();
            g.mission.reset();
            status_ = g.startMission("kena01") ? "Started kena01." : "kena01 could not start.";
        });
        action("Start: Pursuit Farce (kena02)", [this, &g] {
            g.stopSequence();
            g.mission.reset();
            status_ = g.startMission("kena02") ? "Started kena02." : "kena02 could not start.";
        });
        for (const MissionFile& file : Mission_Files())
            action(std::string("Start: ") + file.name, [this, &g, name = std::string(file.name)] {
                g.stopSequence();
                g.mission.reset();
                status_ = g.startMission(name) ? "Started " + name + "." : name + " could not start.";
            });
        action("Stop the mission", [this, &g] {
            g.mission.reset();
            g.stopSequence();
            script::EndCutscene(g, 0, true);
            g.blips.erase(std::remove_if(g.blips.begin(), g.blips.end(), [](const RadarBlip& b) { return b.id < Game::kPluginBlips; }),
                          g.blips.end());
            g.hudText.deleteQueue();
            g.actStructure.setStory(false);          // KEN_A01 is not started again
            g.actStructure.setOnMission(g, true);    // (the halos off, to be placed again)
            g.actStructure.setOnMission(g, false);
            status_ = "Mission stopped.";
        });
        break;
    }
    case 2: {   // Cutscenes
        Row field;
        field.label = "Sequence";
        field.value = [this] { return sequence_; };
        field.field = true;
        field.run = [this, &g] {
            status_ = g.startSequence(sequence_) ? "Playing " + sequence_ : sequence_ + " was not found.";
        };
        rows_.push_back(std::move(field));
        for (const char* name : kSequences)
            action(std::string("Play ") + name, [this, &g, name] {
                sequence_ = name;
                status_ = g.startSequence(name) ? std::string("Playing ") + name : std::string(name) + " was not found.";
            });
        action("Stop the cutscene", [this, &g] { g.stopSequence(); status_ = "Stopped."; });
        break;
    }
    case 3: {   // Minigames
        Row style;
        style.label = "Sinking car: vehicle style";
        style.value = [this] {
            static const char* const names[4] = {"0 (rear window, seats)", "1 (rear window, headrests)", "2 (windscreen)",
                                                 "3 (small windscreen)"};
            return std::string(names[carStyle_]);
        };
        style.change = [this](int d) { carStyle_ = (carStyle_ + d + 4) % 4; };
        rows_.push_back(std::move(style));
        action("Start the sinking car", [this, &g] {
            open_ = false;
            status_ = g.startSinkingCar(carStyle_, [&g](bool) { g.screenFade.in(15); }) ? "Sinking car started."
                                                                                       : "The sinking car could not load.";
        });
        action("Start hotwiring (easy)", [this, &g] {
            open_ = false;
            g.hotwiring.playSfx = [](int sample, int volume) { TheSound().playHud(sample, volume); };
            g.hotwiring.timedOut = nullptr;
            g.hotwiring.engineStarted = nullptr;
            const bool started = g.hotwiring.start(g.dataDir, 1, timerRun_, [this, &g](bool success, bool quit) {
                status_ = success ? "Hotwired." : quit ? "Hotwiring given up." : "Hotwiring failed.";
                g.restoreCam();   // (no car to get out of here)
            });
            if (started) g.startMinigameCam(0xA000);
            status_ = started ? "Hotwiring started." : "Hotwiring could not load.";
        });
        Row timer;   // cHotWiringApp: the timer bar, shown from the second attempt at a class
        timer.label = "Hotwiring: timer bar";
        timer.value = [this] { return std::string(timerRun_ ? "on" : "off"); };
        timer.change = [this](int) { timerRun_ = !timerRun_; };
        rows_.push_back(std::move(timer));
        action("Start the engine sabotage (in a car)", [this, &g] {
            if (g.playerCar < 0) { status_ = "Get into a car first."; return; }
            open_ = false;
            script::ScriptPlayer{g}.SetEngineSabotageStart({alive_, [this, &g] {
                status_ = "Engine sabotaged.";
                g.closeMiniGamesAndLoadHud();
                g.widescreen.set(false);
            }});
            status_ = "Engine sabotage started.";
        });
        action("Stop the minigame", [this, &g] {
            g.closeMiniGamesAndLoadHud();
            g.widescreen.set(false);
            g.sinkingCar.stop();
            g.hotwiring.stop();
            g.restoreCam();
            g.screenFade.in(1);
            status_ = "Stopped.";
        });
        break;
    }
    case 4: {   // World
        const CtwHostApi& api = Plugins_HostApi();
        Row t;
        t.label = "Time of day";
        t.value = [&api] {
            char b[16];
            const float h = api.get_time_of_day();
            std::snprintf(b, sizeof b, "%02d:%02d", (int)h, (int)((h - (int)h) * 60.f));
            return std::string(b);
        };
        t.change = [&api](int d) { api.set_time_of_day(std::fmod(api.get_time_of_day() + d + 24.f, 24.f)); };
        rows_.push_back(std::move(t));
        Row clock;
        clock.label = "Clock running";
        clock.value = [&api] { return onOff(api.get_clock_running() != 0); };
        clock.change = [&api](int) { api.set_clock_running(!api.get_clock_running()); };
        clock.run = [&api] { api.set_clock_running(!api.get_clock_running()); };
        rows_.push_back(std::move(clock));
        Row w;
        w.label = "Weather";
        w.value = [&api] { return std::to_string(api.get_weather()); };
        w.change = [&api](int d) { api.set_weather((api.get_weather() + d + 8) % 8); };
        rows_.push_back(std::move(w));
        Row sp;
        sp.label = "Game speed";
        sp.value = [&g] {
            char b[16];
            std::snprintf(b, sizeof b, "x%.2f", g.gameSpeed);
            return std::string(b);
        };
        sp.change = [&g](int d) {
            static const float steps[] = {0.1f, 0.25f, 0.5f, 1.f, 2.f, 4.f};
            int i = 0;
            while (i < 5 && steps[i] < g.gameSpeed - 0.01f) ++i;
            g.gameSpeed = steps[std::clamp(i + d, 0, 5)];
        };
        rows_.push_back(std::move(sp));
        // Every boat record (vehicle types 2 boat and 3 jet ski), Left / Right to pick, Enter to put it on the water.
        std::vector<int> boatIds;
        for (int i = 0; i < (int)g.vehicleInfos.size(); ++i)
            if ((g.vehicleInfos[i].type() & 0xFFFE) == 2) boatIds.push_back(i);
        if (boatIds.empty()) break;
        if (std::find(boatIds.begin(), boatIds.end(), boatPick_) == boatIds.end())   // the police boat first
            boatPick_ = std::find(boatIds.begin(), boatIds.end(), 0x25) != boatIds.end() ? 0x25 : boatIds[0];
        auto boatName = [&g](int id) {
            std::string n = g.vehicleInfos[id].name();
            const size_t dot = n.rfind(".vehicle");
            if (dot != std::string::npos) n.erase(dot);
            return n;
        };
        Row boat;
        boat.label = "Spawn boat on water";
        boat.value = [this, boatName] { return boatName(boatPick_); };
        boat.change = [this, boatIds](int d) {
            const int i = (int)(std::find(boatIds.begin(), boatIds.end(), boatPick_) - boatIds.begin());
            boatPick_ = boatIds[(size_t)((i + d + (int)boatIds.size()) % (int)boatIds.size())];
        };
        boat.run = [this, &g, boatName] {
            const bool inBoat = g.playerBoat >= 0;
            const int spawned = inBoat ? g.spawnBoatNear(boatPick_, g.boats[g.playerBoat].pos, g.boats[g.playerBoat].heading())
                                       : g.spawnBoatNear(boatPick_, g.player.pos, g.player.heading());
            status_ = spawned >= 0 ? boatName(boatPick_) + " spawned on the water." : "No open water near the player.";
        };
        rows_.push_back(std::move(boat));
        break;
    }
    case 5: {   // Player
        Row wanted;
        wanted.label = "Wanted level";
        wanted.value = [&g] { return std::to_string(g.wanted.level()); };
        wanted.change = [&g](int d) { g.wanted.setLevel(std::clamp(g.wanted.level() + d, 0, 6), false, true); };
        rows_.push_back(std::move(wanted));
        action("Full health and armour", [this, &g] {
            g.player.health = 127;
            g.player.setArmour(127);
            status_ = "Healed.";
        });
        for (const Place& p : kPlaces)
            action(std::string("Go to ") + p.name, [this, &g, p] {
                if (g.playerCar >= 0) { status_ = "Get out of the car first."; return; }
                const float at[3] = {p.x, p.y, 0.f};
                Plugins_HostApi().set_player_position(at);
                g.player.placeOnGround(&g.collision);
                g.world.loadAllNow(p.x, p.y);
                status_ = std::string("Moved to ") + p.name + ".";
            });
        break;
    }
    case 6: {   // Economy (dev): the Ammu-Zone store and the drug market, wired for testing in-game
        if (!marketReady_) {   // seed the drug market once: one commodity per price tier (prices injected here)
            market_.addCommodity(0, ctw::DrugTier::Cheap, 50);
            market_.addCommodity(0, ctw::DrugTier::Mid, 300);
            market_.addCommodity(0, ctw::DrugTier::Expensive, 800);
            marketReady_ = true;
        }
        Row money;
        money.label = "Money";
        money.value = [&g] { return "$" + std::to_string(g.money); };
        rows_.push_back(std::move(money));
        action("Give $10,000", [this, &g] { g.giveMoney(10000); status_ = "Gave $10,000."; });

        // Ammu-Zone (cAmmozoneApp): a one-item shop, add it to the basket, pay (MakePurchase) and deliver the
        // weapon (deliverOrder). The original defers delivery to cAmmoZoneTruck; here it is immediate so it is testable.
        auto buy = [this, &g](int weaponType, uint16_t price, const char* name) {
            shop::Shop store;
            store.addItem(shop::ShopItem{weaponType, price, true, false});
            shop::ShopSession s(store, g.money);
            const shop::ShopItem* it = store.item(0);
            if (!it || !s.add(*it)) { status_ = std::string("Ammu-Zone: can't afford the ") + name + "."; return; }
            const int before = g.money;
            const uint32_t charged = shop::makePurchase(s, g);
            const int lots = shop::deliverOrder(s, g);
            status_ = std::string("Ammu-Zone: ") + name + " for $" + std::to_string(charged) + " ($"
                    + std::to_string(before) + " -> $" + std::to_string(g.money) + "), " + std::to_string(lots) + " delivered.";
        };
        action("Ammu-Zone: buy a pistol ($300)", [buy] { buy(5, 300, "pistol"); });
        action("Ammu-Zone: buy an SMG ($900)", [buy] { buy(9, 900, "SMG"); });

        // The trade app with a dealer selling a little of everything at the standard prices (missions open it so)
        action("Trade with a dealer", [this, &g] {
            g.trade.clearTrades();
            for (int i = 0; i < TradeInventory::kSlots; ++i) {
                const TradeItem& item = g.trade.item(g.trade.offer(TradeManager::kDealerOffers, (uint32_t)i));
                g.trade.addTrade(item.nameId, 5, item.stdPrice);
            }
            toggle();
            g.trade.startTrading(g, [] {}, 0x3F7, 1);
        });

        // The third mission's tip-off (sent as that mission sends it) and one of the spam, to see the email app
        action("Send two emails", [this, &g] {
            g.emails.send(5, 0x572, 0x538, 0xA8, false, false, false);
            g.emails.send(0x3F9, 0x5CD, 0x56B, 0, true, true, false);
            toggle();
        });

        // Drug market (cStockMarket + cTradeManager): buy/sell the mid-tier commodity and tick the prices.
        Row drug;
        drug.label = "Drug (mid tier): price / held";
        drug.value = [this] {
            return "$" + std::to_string(market_.commodity(1).standardPrice) + " / " + std::to_string(market_.quantityOf(1));
        };
        rows_.push_back(std::move(drug));
        action("Drug market: buy 1 unit", [this, &g] {
            GameWallet w(g);
            const int price = market_.commodity(1).standardPrice;
            status_ = market_.buy(w, 1, 1, price) ? "Bought 1 unit for $" + std::to_string(price) + "."
                                                  : "Can't buy (no money or stash full).";
        });
        action("Drug market: sell 1 unit", [this, &g] {
            GameWallet w(g);
            const int price = market_.commodity(1).standardPrice;
            status_ = market_.sell(w, 1, 1, price) ? "Sold 1 unit for $" + std::to_string(price) + "."
                                                   : "Nothing to sell.";
        });
        action("Drug market: tick prices", [this] {
            market_.updatePrices([](int lo, int hi) { return lo + (hi > lo ? std::rand() % (hi - lo + 1) : 0); });
            status_ = "Prices ticked.";
        });
        break;
    }
    case 7: {   // Minigames+ (dev): run each ported minigame's LOGIC to completion. No visuals (render not ported) -
                // these drive the state machine and report the outcome, proving the ported code runs in the build.
        Row note;
        note.label = "Logic only - no on-screen minigame (sprites/UI are unported hooks)";
        rows_.push_back(std::move(note));

        action("Safe-cracking (play - drag the dial, Esc to close)", [this, &g] { open_ = false; g.startSafeCrack(); });

        action("Bomb disposal: cut the correct wire", [this] {
            BombDisposal bd;
            bd.start([] { return 1; });   // correct wire = 1
            for (int i = 0; i < BombDisposal::kScrews; ++i) bd.turnScrew();
            for (int i = 0; i < 6 && !bd.cutting(); ++i) bd.processReveal();
            bool win = false;
            if (bd.cutting()) { bd.setSelected(bd.correctWire()); win = bd.cutSelected(); }
            status_ = win ? "Bomb disposal: DEFUSED (finishCode " + std::to_string(bd.finishCode()) + ")."
                          : "Bomb disposal: failed (phase " + std::to_string(bd.phase()) + ").";
        });
        action("Bomb disposal: cut a WRONG wire", [this] {
            BombDisposal bd;
            bd.start([] { return 1; });
            for (int i = 0; i < BombDisposal::kScrews; ++i) bd.turnScrew();
            for (int i = 0; i < 6 && !bd.cutting(); ++i) bd.processReveal();
            bool win = true;
            if (bd.cutting()) { bd.setSelected(bd.correctWire() == 0 ? 1 : 0); win = bd.cutSelected(); }
            status_ = !win ? "Bomb disposal: BOOM - wrong wire, as expected." : "Bomb disposal: unexpected win.";
        });

        action("Empty the boot: empty + torch", [this] {
            etb::EmptyTheBoot e;
            e.start();
            e.swipeOpen(etb::EmptyTheBoot::kOpenDragMagMin, 1, etb::EmptyTheBoot::kOpenAngleMax);
            e.process();
            e.process();
            for (int i = 0; i < etb::EmptyTheBoot::kPapers; ++i) e.dropPaper();
            e.process();
            e.scrapeMatch(etb::EmptyTheBoot::kScrapeDistMin + 1, 1);
            for (int i = 0; i < 300 && !e.finished(); ++i) e.process();
            status_ = e.finished() ? "Empty the boot: burned (success)." : "Empty the boot: stuck.";
        });

        action("Drug van slash (play - swipe to cut, Esc to close)", [this, &g] { open_ = false; g.startDrugVanSlash(); });
        break;
    }
    }
    selected_ = std::clamp(selected_, 0, std::max(0, (int)rows_.size() - 1));
}

void DevMenu::move(int step) {
    if (rows_.empty()) return;
    selected_ = (selected_ + step + (int)rows_.size()) % (int)rows_.size();
}

void DevMenu::activate(int row) {
    if (row < 0 || row >= (int)rows_.size()) return;
    Row& r = rows_[row];
    if (r.run) r.run();
    else if (r.change) r.change(1);
}

bool DevMenu::key(Game& g, int k) {
    if (!open_) return false;
    build(g);
    const Uint8* ks = SDL_GetKeyboardState(nullptr);
    const bool shift = ks[SDL_SCANCODE_LSHIFT] || ks[SDL_SCANCODE_RSHIFT];
    const bool typing = !rows_.empty() && rows_[selected_].field;
    switch (k) {
    case SDL_SCANCODE_F3:
    case SDL_SCANCODE_ESCAPE: open_ = false; break;
    case SDL_SCANCODE_UP: move(-1); break;
    case SDL_SCANCODE_DOWN: move(1); break;
    case SDL_SCANCODE_TAB:
        page_ = (page_ + (shift ? -1 : 1) + (int)pages_.size()) % (int)pages_.size();
        selected_ = scroll_ = 0;
        break;
    case SDL_SCANCODE_LEFT:
    case SDL_SCANCODE_RIGHT:
        if (!typing && !rows_.empty() && rows_[selected_].change) rows_[selected_].change(k == SDL_SCANCODE_LEFT ? -1 : 1);
        break;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER: activate(selected_); break;
    default: break;
    }
    return true;   // nothing reaches the game while the menu is open
}

// Drawn as the Porter draws its interface (porterui.h): a card with its title bar, the pages as small buttons (the
// chosen one the white pill), the rows as the Porter's chosen-card outline, values between chevrons, the cutscene
// name in its field, and the last result over the keys at the bottom.
void DevMenu::render(Game& g, int W, int H) {
    using namespace PorterUi;
    if (!open_ || W <= 0 || H <= 0) return;
    build(g);
    const float rowH = 36.f, pad = 24.f, titleH = 40.f, tabsH = 28.f, footH = 15.f + 4.f + 15.f + 2.f * 16.f;
    const float w = std::min(W - 24.f, 620.f), x = W - w - 12.f, y = 12.f;
    const float chrome = titleH + pad + tabsH + 16.f + 16.f + footH;
    const int visible = std::max(3, (int)((H - 2 * y - chrome) / rowH));
    const float h = chrome + std::min<int>(visible, (int)rows_.size()) * rowH;
    Plugins_ClaimMouseRect(x, y, w, h);
    int mx = 0, my = 0;
    Host_GetMouse(&mx, &my);
    const CtwHostApi& api = Plugins_HostApi();
    const bool clicked = api.mouse_clicked(0) != 0, pressed = api.mouse_down(0) != 0;
    const bool inside = mx >= x && my >= y && mx < x + w && my < y + h;
    auto in = [&](float rx, float ry, float rw, float rh) { return mx >= rx && my >= ry && mx < rx + rw && my < ry + rh; };
    // the field takes what is typed while it is the selected row ('\b' is a backspace)
    if (!rows_.empty() && rows_[selected_].field) {
        for (const char* t = api.text_input(); t && *t; ++t) {
            if (*t == '\b') { if (!sequence_.empty()) sequence_.pop_back(); }
            else if ((unsigned char)*t >= 0x20 && *t != '\t' && sequence_.size() < 64) sequence_ += *t;
        }
    }
    if (inside) {   // the wheel scrolls the rows
        const float wheel = api.mouse_wheel();
        if (wheel != 0.f) { scroll_ -= (int)wheel; api.consume_mouse_wheel(); }
    }
    scroll_ = std::clamp(scroll_, 0, std::max(0, (int)rows_.size() - visible));
    if (selected_ < scroll_) scroll_ = selected_;
    if (selected_ >= scroll_ + visible) scroll_ = selected_ - visible + 1;

    Hud_Begin(W, H);
    card(x, y, w, h);
    float close[4];
    titleBar(x, y, w, "Developer menu", "F3", false, close);
    if (in(close[0], close[1], close[2], close[3])) {
        titleBar(x, y, w, "Developer menu", "F3", true, close);
        if (clicked) { open_ = false; Hud_End(); return; }
    }
    // the pages
    float tx = x + pad;
    const float ty = y + titleH + pad;
    for (int i = 0; i < (int)pages_.size(); ++i) {
        const float tw = buttonWidth(Sm, pages_[i].c_str());
        const bool hot = in(tx, ty, tw, tabsH);
        button(tx, ty, tw, tabsH, i == page_ ? PrimaryButton : Ghost, Sm, hot, pressed, false, pages_[i].c_str());
        if (hot && clicked && i != page_) { page_ = i; selected_ = scroll_ = 0; }
        tx += tw + 8.f;
    }
    // the rows
    const float rx = x + pad - 12.f, rw = w - 2.f * (pad - 12.f);
    float ry = ty + tabsH + 16.f;
    for (int i = scroll_; i < (int)rows_.size() && i < scroll_ + visible; ++i, ry += rowH) {
        Row& r = rows_[i];
        const bool hot = in(rx, ry, rw, rowH);
        if (hot && (mx != lastMouse_[0] || my != lastMouse_[1])) selected_ = i;   // hovering (once it moves)
        if (i == selected_) {
            roundRect(rx, ry + 2.f, rw, rowH - 4.f, Radius, alpha(Primary, 0.1f));
            frame(rx, ry + 2.f, rw, rowH - 4.f, Radius, 1.f, Primary);
        }
        const bool action = !r.value;
        const float ly = typeY(ry, rowH, TextXs), right = rx + rw - 12.f;
        if (!r.value) {
            textFit(rx + 12.f, ly, TextXs, 0.f, 0, Foreground, r.label.c_str(), rw - 24.f);
        } else if (r.field) {
            const float fw = rw * 0.55f, fx = right - fw, fh = 28.f, fy = ry + (rowH - fh) * 0.5f;
            textFit(rx + 12.f, ly, TextXs, 0.f, 0, action ? Foreground : MutedFg, r.label.c_str(), fx - rx - 24.f);
            field(fx, fy, fw, fh, hot, i == selected_);
            const std::string v = r.value();
            textFit(fx + 12.f, typeY(fy, fh, TextXs), TextXs, 0.f, 0, Foreground, v.c_str(), fw - 24.f);
            if (i == selected_ && (g.frame / 15) % 2 == 0)
                Hud_Rect(fx + 13.f + std::min(textWidth(TextXs, 0.f, 0, v.c_str()), fw - 24.f), fy + 7.f, 1.f, 14.f, Foreground);
        } else {
            const std::string v = r.value();
            const float vw = textWidth(TextXs, 0.f, 0, v.c_str());
            float vx = right - vw;
            if (r.change) {   // < value >, the chevrons light under the pointer
                const bool left = hot && mx < x + w * 0.5f;
                iconChevron(right - 14.f, ry + (rowH - 14.f) * 0.5f, 14.f, true, hot && !left ? Foreground : MutedFg);
                vx = right - 14.f - 6.f - vw;
                iconChevron(vx - 6.f - 14.f, ry + (rowH - 14.f) * 0.5f, 14.f, false, left ? Foreground : MutedFg);
            }
            textFit(rx + 12.f, ly, TextXs, 0.f, 0, Foreground, r.label.c_str(), vx - 32.f - rx - 12.f);
            text(vx, ly, TextXs, 0.f, 0, Foreground, v.c_str());
        }
        if (hot && clicked) {
            selected_ = i;
            if (r.field) { /* a click selects the field for typing */ }
            else if (r.change && !r.run) r.change(mx < x + w * 0.5f ? -1 : 1);
            else activate(i);
        }
    }
    lastMouse_[0] = mx;
    lastMouse_[1] = my;
    // the footer: the last result (text-[11px]) and the keys (a caption), over a hairline
    const float fy = y + h - footH;
    Hud_Rect(x + 1.f, fy, w - 2.f, 1.f, Border);
    textFit(x + pad, fy + 16.f, 11.f, 0.f, 0, Foreground, status_.empty() ? "Ready." : status_.c_str(), w - 2.f * pad);
    textFit(x + pad, fy + 16.f + 15.f + 4.f, 10.f, 0.05f, Upper, MutedFg,
            "Up/Down: row  \xC2\xB7  Left/Right: value  \xC2\xB7  Enter: do  \xC2\xB7  Tab: page  \xC2\xB7  Esc: close", w - 2.f * pad);
    Hud_End();
}
