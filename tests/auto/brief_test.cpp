// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The mission brief (script/brief.h) as the HUD and a mission's launch fill it, and the PDA's page of it, with made-up
// strings: what is in it, in which branch, and how the page's branches open with the keys, the mouse and a finger.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "pdasettings.h"
#include "script/world.h"
#include <SDL.h>
#include <SDL_scancode.h>
#include <cstdio>

static int failures;
static void check(bool ok, const char* why) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; } }

struct GameTestAccess {
    static void text(Game& g, int id, const std::u16string& s) {
        if ((int)g.mainText_.size() <= id) g.mainText_.resize((size_t)id + 1);
        g.mainText_[(size_t)id] = s;
    }
};

namespace {
// all of it, a line's depth as so many '>' before it, '?' before a help
std::u16string all(const BriefTree& tree) {
    std::u16string out;
    for (const BriefNode* n = tree.head(); n; n = n->getNext(true)) {
        for (const BriefNode* p = n->parent; p; p = p->parent) out += u'>';
        if (n->help) out += u'?';
        out += n->text + u' ';
    }
    return out;
}
std::u16string shown(const BriefPdaApp& page) {
    std::u16string out;
    for (const auto& item : page.items()) out += item.text + u' ';
    return out;
}

void hud() {
    Game g;
    MissionBrief& brief = g.hudText.brief;
    brief.noMission = u"none";
    g.hudText.displayHelp(u"h", 60, true, true);
    check(all(brief.tree()) == u"none ?h ", "without a mission a help is under no mission's title");
    GameTestAccess::text(g, 0x3BA, u"T");
    GameTestAccess::text(g, 0x3BB, u"U");
    for (int id : {0x100, 0x101}) GameTestAccess::text(g, id, id == 0x100 ? u"A" : u"B");
    g.actStructure.launchMission(g, 0x3BA);
    check(all(brief.tree()) == u"T ", "a mission's launch leaves only its name");
    script::HUD(g).SetPrimaryObjective(0x100);
    check(!g.hudText.isObjectiveBeingDisplayed(), "a main objective is not shown on the screen");
    g.hudText.displayObjective(u"a", 60, true, false, false);
    g.hudText.displayHelp(u"h", 60, true, true);
    g.hudText.displayHelp(u"h", 60, true, true);
    g.hudText.displayObjective(u"b", 60, true, false, false);
    g.hudText.displayObjective(u"a", 60, true, false, false);
    check(all(brief.tree()) == u"T >A >>?h >>b >>a ", "what is said goes into its branch, once, where it was said last");
    script::HUD(g).SetPrimaryObjective(0x101);
    g.hudText.displayObjective(u"c", 60, true, false, false);
    check(all(brief.tree()) == u"T >A >>?h >>b >>a >B >>c ", "the next main objective has its own");
    g.hudText.displayWinLose(u"F", u"r", 5, 60, true, true, false);
    check(all(brief.tree()) == u"T >A >>?h >>b >>a >B >>c >F >>r ", "and so has the end, with its reason");
    g.actStructure.launchMission(g, 0x3BB);
    check(all(brief.tree()) == u"U ", "the next mission's launch clears it");
    g.hudText.displayObjective(u"a", 60, true, false, false);
    g.actStructure.launchMission(g, 0x3DF);
    check(all(brief.tree()) == u"U >a ", "but a second part goes on in the first's");
}

void page() {
    Game g;
    MissionBrief& brief = g.hudText.brief;
    { BriefPdaApp none(g); check(none.items().empty() && !none.key(SDL_SCANCODE_F), "with nothing in it there is no list"); }
    brief.setTitle(u"T");
    brief.setPrimaryObjective(u"A");
    brief.say(u"a", false);
    brief.setPrimaryObjective(u"B");
    brief.say(u"b", true);
    {
        BriefPdaApp p(g);
        check(shown(p) == u"T A B b ", "the page opens with the last branch open and the others closed");
        p.key(SDL_SCANCODE_UP); p.key(SDL_SCANCODE_UP); p.key(SDL_SCANCODE_UP);
        p.key(SDL_SCANCODE_RETURN);
        check(shown(p) == u"T A a B ", "a key opens the first and that closes the last");
        p.key(SDL_SCANCODE_RETURN);
        check(shown(p) == u"T A B ", "and closes it again");
        const auto tap = [&](int item) {
            pda::Touch t;
            t.x = 100 * 1024.f / 480.f;
            t.y = (0x26 + p.items()[(size_t)item].y - p.scrolled() + 5) * 1024.f / 480.f;
            t.down = t.pressed = true; p.onInput(t);
            t.down = t.pressed = false; p.onInput(t);
        };
        tap(2);
        check(shown(p) == u"T A B b ", "a click or a tap on a branch opens it");
        brief.say(u"c", false);
        p.onProcess();
        check(shown(p) == u"T A B b c ", "a line said meanwhile is there");
        for (char16_t c = u'd'; c < u'z'; ++c) brief.say(std::u16string(1, c), false);
        p.onProcess();
        p.scroll(100);
        const int end = p.scrolled();
        check(end > 0, "a long one scrolls");
        pda::Touch t;
        t.x = 200; t.y = 200; t.down = t.pressed = true; p.onInput(t);
        t.pressed = false; t.y = 300; p.onInput(t);
        t.down = false; p.onInput(t);
        check(p.scrolled() < end && shown(p).size() > 20, "with a slide too, which opens and closes nothing");
    }
    check(!brief.tree().head()->open, "the page gone, its title is closed");
    std::u16string speaker, line = u"Ling\nHi", again = u"Ling\nBye", nobody = u"Go";
    check(!BriefPdaApp::sameSpeaker(line, speaker) && line == u"Ling\nHi", "a speaker is named");
    check(BriefPdaApp::sameSpeaker(again, speaker) && again == u"Bye", "but not twice running");
    check(!BriefPdaApp::sameSpeaker(nobody, speaker) && speaker.empty(), "until another line comes between");
}
}

int main() {
    SDL_Init(0);
    gEventManager().init();
    hud();
    page();
    SDL_Quit();
    if (!failures) std::puts("brief_test: ok");
    return failures != 0;
}
