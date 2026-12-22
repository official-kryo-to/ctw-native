// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The PDA's emails (PDAImpl, Gui::cEmailManager, Gui::cEmailApp): a script's mail lands in the save and raises the
// alert, opening it in the app marks it read, it goes by itself or by hand, and the ones sent for later come in time.
#define SDL_MAIN_HANDLED
#include "game.h"
#include "script/emailapp.h"
#include <SDL.h>
#include <cstdio>
#include <memory>
#include <set>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}
static uint32_t atMinute(int m) { return (uint32_t)((m << 12) + 59) / 60; }
static float tenEach(const std::u16string& s) { return 10.f * (float)s.size(); }

int main() {
    auto owner = std::make_unique<Game>();
    Game& g = *owner;
    Emails& m = g.emails;

    // sending, and the alert
    m.setAlert(0);
    check(!m.unread() && !m.iconVisible() && !m.hasBeenSent(0x5CD) && !m.hasBeenRead(0x5CD), "no mail to begin with");
    check(m.send(0x3F9, 0x5CD, 0x56B, 0, true, true, false), "SendEmail");
    check(m.hasBeenSent(0x5CD) && !m.hasBeenRead(0x5CD) && m.unread() == 1, "a mail comes unread");
    check(m.iconVisible() && m.iconSprite() == 0x63, "the important mail's icon");
    const uint8_t* script = g.saveGame.scriptSection();
    check(script[0x79D] == 1 && script[0x68] == 0xF9 && script[0x69] == 3 && script[0x6F] == 7, "it is in the save");
    m.send(0x3A3, 0x540, 0x541, 2, false, false, false);
    check(m.unread() == 2 && m.count() == 2, "a second mail");

    // the app: the newest first; opening one marks it read
    int fired = 0;
    m.setReadCallback([&] { ++fired; });
    g.openPda(pda::kAppEmail);
    for (int i = 0; i < 30; ++i) g.pda.process(0, 12);
    auto* a = dynamic_cast<EmailPdaApp*>(g.pda.app());
    check(a != nullptr, "the PDA runs the email app");
    if (!a) return 1;
    check(a->list().size() == 2 && a->list()[0] == 1 && a->list()[1] == 0, "the newest is on top");
    g.pdaKey(SDL_SCANCODE_DOWN);
    g.pdaKey(SDL_SCANCODE_RETURN);
    check(a->openMail() == 0 && m.hasBeenRead(0x5CD) && !m.hasBeenRead(0x540), "opened, so read");
    check(fired == 1 && m.unread() == 1 && m.iconSprite() == 0x62, "the script hears it, and the icon is the plain one");
    g.pdaKey(SDL_SCANCODE_ESCAPE);
    check(a->openMail() == -1 && g.pdaOpen_, "back to the list");
    g.pdaKey(SDL_SCANCODE_RETURN);
    check(fired == 1, "a read mail is not read again");
    g.pdaKey(SDL_SCANCODE_ESCAPE);

    // deleted, after a question, and restored
    g.pdaKey(SDL_SCANCODE_DELETE);
    check(a->asking() && a->list().size() == 2, "it asks first");
    g.pdaKey(SDL_SCANCODE_ESCAPE);
    check(!a->asking() && a->list().size() == 2, "no keeps it");
    g.pdaKey(SDL_SCANCODE_DELETE);
    g.pdaKey(SDL_SCANCODE_RETURN);
    check(a->list().size() == 1 && m.count() == 2 && a->selected() == 0, "yes hides it");
    a->setFilter(EmailPdaApp::kDeletedMails);
    check(a->list().size() == 1 && a->list()[0] == 0, "it is among the deleted");
    a->deleteOrRestore();
    g.pdaKey(SDL_SCANCODE_RETURN);
    check(a->list().empty(), "and restored from there");
    a->setFilter(EmailPdaApp::kImportant);
    check(a->list().size() == 1 && a->list()[0] == 0, "the important ones");
    g.closePda();

    // RemoveEmail wants all three to match
    check(!m.remove(0x3F9, 0x5CD, 0x56C) && m.count() == 2, "another body is another mail");
    m.send(0x3A3, 0x550, 0x551, 5, false, false, false);
    check(m.unread() == 2 && m.remove(0x3A3, 0x550, 0x551) && m.unread() == 1 && !m.hasBeenSent(0x550), "removed unread");

    // the hours: 0x540 had two, the kept one stays
    m.newGame();
    std::set<int> order(g.saveGame.codeSection() + 0xC4, g.saveGame.codeSection() + 0xC4 + 48);
    check(order.size() == 48 && *order.begin() == 0 && *order.rbegin() == 47, "the spam's order has each once");
    m.send(0x3A3, 0x540, 0x541, 2, false, false, false);
    m.processEndOfHour();
    check(m.hasBeenSent(0x540), "an hour left");
    m.processEndOfHour();
    check(!m.hasBeenSent(0x540) && m.hasBeenSent(0x5CD) && !m.unread() && !m.iconVisible(), "gone, and its alert");
    for (int h = 2; h < 47; ++h) m.processEndOfHour();
    check(m.count() == 1, "no spam before two days");
    m.processEndOfHour();
    check(m.count() == 2 && m.email(1).subject >= 0x572 && m.email(1).subject <= 0x5A1 && m.unread() == 1, "spam");
    m.remove(m.email(1).sender, m.email(1).subject, m.email(1).body);

    // later: by the clock's minutes; a fourth pushes the first due out
    m.process(atMinute(10));
    m.sendDelayed(2, 0x3A3, 0x560, 0x561, 24, false, false, false);
    m.process(atMinute(10));
    check(!m.hasBeenSent(0x560) && script[0x79E] == 1, "it waits");
    for (int i = 11; i < 20 && !m.hasBeenSent(0x560); ++i) m.process(atMinute(i));
    check(m.hasBeenSent(0x560) && !script[0x79E] && m.unread() == 1, "and comes");
    m.sendDelayed(30, 0x3A3, 0x561, 0x561, 24, false, false, false);
    m.sendDelayed(20, 0x3A3, 0x562, 0x561, 24, false, true, false);
    m.sendDelayed(25, 0x3A3, 0x563, 0x561, 24, false, false, false);
    m.sendDelayed(28, 0x3A3, 0x564, 0x561, 24, false, false, false);
    check(m.hasBeenSent(0x562) && !m.hasBeenSent(0x561) && !m.hasBeenSent(0x564) && script[0x79E] == 3 &&
          m.iconSprite() == 0x63, "the first due makes room");

    // the letter's lines: broken at a space, a picture on its own line, nothing after the last line end
    std::u16string text = std::u16string(20, u'a') + u" " + std::u16string(25, u'b') + u"\n\nend\n";
    for (char c : std::string("<pda_emammozone,R,00>")) text += (char16_t)(c == ',' ? 0x802C : 0x8000 | c);
    text += u"lost";
    std::vector<SpriteDef> sheet(12);
    sheet[0xA].w = 80;
    const auto lines = EmailPdaApp::wrap(text, tenEach, sheet);
    check(lines.size() == 7, "seven lines");
    if (lines.size() == 7) {
        check(lines[0].text == std::u16string(20, u'a') && lines[1].text == std::u16string(25, u'b'), "broken at the space");
        check(lines[2].text == u" " && lines[3].text == u"end", "an empty line");
        check(lines[5].sprite == 0xA && lines[5].x == 0x17C - 80, "the picture on the right");
    }
    if (!failures) std::puts("emails_test: ok");
    return failures != 0;
}
