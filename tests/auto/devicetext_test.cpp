// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The help on screen names the control of the device in use and changes with it (devicetext.h), and cIPhonePad's
// controller instructions come and go. The strings here are made up around the words the table looks for.
// With --data DIR: a check over the real texts instead, for control strings without a wording for a device.
#define SDL_MAIN_HANDLED
#define private public
#define protected public
#include "game.h"
#undef private
#undef protected
#include "text/gxt.h"
#include <SDL_scancode.h>
#include <cstdio>
#include <cstring>
#include <regex>
#include <set>

static int failures;
static void check(bool ok, const char* what) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; } }

static std::string ascii(const std::u16string& s) {
    std::string out;
    for (char16_t c : s) if (c) out += c < 0x80 ? (char)c : '#';
    return out;
}

// The strings of these files that the port shows and that speak of a touch: from its calls of DisplayHelp,
// DisplayMissionHelpKey, AddHelpTip and the sequences' texts. Not from the table, which the check is of.
struct Shown { const char* file; std::vector<int> ids; };
static const Shown kShown[] = {
    {"main", {0x126, 0x14F, 0x158, 0x164, 0x17A, 0x19C, 0x36E}},
    {"ken_a01", {0x52F, 0x531, 0x533, 0x534, 0x537}},
    {"ken_a02", {0x52F, 0x531, 0x532, 0x534, 0x536}},
    {"ken_a03", {0x550}},
    {"ckna01", {0x587}},
    {"hwire", {0x533}},
    {"pda", {0x618, 0x61A, 0x61E, 0x624, 0x627, 0x629, 0x62A, 0x62B, 0x630}},
};

static int checkData(const std::string& dir) {
    // (a radar, a screen or an icon by itself is no control)
    const std::regex control("\\b(touch\\w*|tap|swip\\w*|slid\\w*|finger|virtual stick|displayed button|primary attack|"
                             "primary weapon|vehicle button|pause button|holding down|contact with the screen)\\b",
                             std::regex::icase);
    const char* const files[] = {"main", "pda", "hwire", "ken_a01", "ken_a02", "ken_a03", "ken_a10", "ken_a11", "ken_a12", "ckna01"};
    const PcSettings settings;
    int missing[2] = {0, 0}, shown = 0, later = 0;
    for (const char* file : files) {
        GxtFile gxt;
        if (!gxt.load(dir + "/e_" + file + ".gxt")) { std::printf("%s: no such file\n", file); ++failures; continue; }
        DeviceText::Add(file, gxt);
        const int first = std::strcmp(file, "main") ? 0x52F : 0;
        std::set<int> ids;
        for (const Shown& s : kShown) if (!std::strcmp(s.file, file)) ids.insert(s.ids.begin(), s.ids.end());
        for (const DeviceText::RowId& r : DeviceText::Rows())   // every row's words are where the table says
            if (!std::strcmp(r.file, file) && (r.id - first >= (int)gxt.count() || !DeviceText::Matches(file, r.id, gxt.get(r.id - first)))) {
                std::printf("%s 0x%X: the table's words are not in it\n", file, r.id);
                ++failures;
            }
        for (int i = 0; i < (int)gxt.count(); ++i) {
            const std::u16string& s = gxt.get(i);
            if (!std::regex_search(ascii(s), control)) continue;
            if (!ids.count(first + i)) { ++later; continue; }
            ++shown;
            for (int d = 0; d < 2; ++d) {
                InputNames names;
                names.device = d ? InputDevice::Gamepad : InputDevice::KeyboardMouse;
                const std::string now = ascii(DeviceText::Shown(s, settings, names));
                if (!std::regex_search(now, control) && now.find('{') == std::string::npos) continue;
                std::printf("%s 0x%X: no wording for %s\n", file, first + i, d ? "a controller" : "keyboard and mouse");
                ++missing[d];
            }
        }
    }
    std::printf("control strings the port shows: %d; without a wording: %d for keyboard and mouse, %d for a controller\n",
                shown, missing[0], missing[1]);
    std::printf("control strings of screens the port has not got: %d\n", later);
    return failures || missing[0] || missing[1];
}

int main(int argc, char** argv) {
    if (argc == 3 && !std::strcmp(argv[1], "--data")) return checkData(argv[2]);

    std::vector<std::u16string> main(0x36F), mission(10);
    main[0x36E] = u"Touch here, bin.\0";
    main[0x126] = u"Touch here: \xFEFF for \xFEFF!";
    mission[5] = u"Touch the displayed button and stop.";       // KEN_A01's 0x534
    mission[8] = u"\xFF09Touch the vehicle button now.";        // 0x537
    PcSettings keys;
    DeviceText::Settings bound(keys);
    DeviceText::Add("main", main);
    DeviceText::Add("ken_a01", mission);
    Host_TestDevice(InputDevice::KeyboardMouse);

    HudText::Hud hud;
    auto frames = [&](int n) { while (n--) hud.update(false); };
    auto help = [&] { const HudText::HudString* s = hud.help().current(); return s ? ascii(s->shown) : std::string(); };
    hud.displayHelp(mission[8], 10000, true, true);
    frames(60);
    check(hud.help().state() == 4, "the help is on screen");
    check(help() == "#Press F now.", "a keyboard: its key, the colour kept");
    Host_TestDevice(InputDevice::Gamepad, PadBrand::Xbox);
    frames(1);
    check(help() == "#Press Y now." && hud.help().state() == 4, "a controller: the same help says its button at once");
    Host_TestDevice(InputDevice::Gamepad, PadBrand::PlayStation);
    frames(1);
    check(help() == "#Press Triangle now.", "another brand's name");
    Host_TestDevice(InputDevice::Touch);
    frames(1);
    check(help() == "#Touch the vehicle button now.", "touch: the original's words");
    Host_TestDevice(InputDevice::KeyboardMouse);
    keys.keyEnterCar = SDL_SCANCODE_J;
    frames(1);
    check(help() == "#Press J now.", "a key bound anew while it is up");
    check(hud.currentHelp() && *hud.currentHelp() == mission[8], "the game still finds it by the original's text");
    const unsigned left = hud.help().current()->frames;
    frames(1);
    check(hud.help().current()->frames == left - 1, "and its time runs on");

    hud.displayObjective(mission[5], 10000, true);   // one that waits is worded too
    hud.displayObjective(mission[8], 10000, false);
    frames(60);
    check(hud.objective().current() && ascii(hud.objective().current()->shown) == "Press S and stop.", "an objective");
    Host_TestDevice(InputDevice::Gamepad);
    keys.controllerLayout = 1;
    frames(1);
    check(ascii(hud.objective().current()->shown) == "Press X and stop.", "the classic layout's brake");
    check(ascii(hud.objective().head()->shown) == "#Press Y now.", "and the next in the queue");

    check(ascii(DeviceText::Shown(u"Touch here: a gun for a bat!")) == "Press LB + D-pad up: a gun for a bat!", "arguments filled in");
    check(ascii(DeviceText::Shown(main[0x36E])) == "Press LB + D-pad up, bin.", "the help box's own buttons");
    const std::u16string other = u"Touchez ici.";
    main[0x36E] = other;
    DeviceText::Add("main", main);
    check(DeviceText::Shown(other) == other, "another language stays as it is");
    check(DeviceText::Shown(u"Touch wood.") == u"Touch wood.", "and so does any other text");
    for (int h = 0; h < (int)DeviceText::Hint::Count; ++h)
        for (InputDevice d : {InputDevice::KeyboardMouse, InputDevice::Gamepad, InputDevice::Touch}) {
            InputNames names;
            names.device = d;
            const std::string line = DeviceText::HintText((DeviceText::Hint)h, keys, names);
            check(line.find('{') == std::string::npos, "every control in the port's own lines has a name");
            check(d != InputDevice::Gamepad || (line.find("Click") == std::string::npos && line.find("Esc") == std::string::npos),
                  "no mouse or key for a controller");
        }

    // the controller instructions
    ControllerInstructions picture;
    Host_TestDevice(InputDevice::KeyboardMouse);
    picture.activate(ControllerInstructions::SearchDumpster, 5.f, 100.0);
    check(!picture.active(), "not without a controller");
    Host_TestDevice(InputDevice::Gamepad, PadBrand::Xbox);
    picture.activate(ControllerInstructions::SearchDumpster, 5.f, 100.0);
    picture.process(100.0);
    check(picture.visible() && picture.alpha() == 0.1f, "fading in by a tenth a frame");
    for (int i = 0; i < 20; ++i) picture.process(101.0);
    check(picture.alpha() == 1.f, "all there");
    picture.process(105.25);
    check(picture.alpha() == 0.5f, "after its five seconds it goes in half a second");
    picture.process(105.5);
    check(!picture.active(), "and is gone");
    Host_SetControllerLayout(0);
    picture.activate(ControllerInstructions::FlyingKick, 5.f, 200.0);
    check(!picture.visible(), "the kick's, not in a layout that has it elsewhere");
    Host_SetControllerLayout(2);
    check(picture.visible(), "Xbox's A");
    Host_TestDevice(InputDevice::Gamepad, PadBrand::PlayStation);
    check(picture.active() && !picture.visible(), "is not shown for a PlayStation's Cross");
    int v[2];
    ControllerInstructions::coords(1, v);
    check(v[0] == 681 && v[1] == 1363, "the second third of the sheet");

    // the dumpster's help brings its picture, and the pickup still knows the help as its own
    Host_TestDevice(InputDevice::Gamepad, PadBrand::Xbox);
    auto g = std::make_unique<Game>();
    g->mainText_ = main;
    g->pickups.dumpstersLocked = false;   // (as KEN_A02 leaves them)
    Pickups::Pickup bin;
    bin.prop = 1;
    std::copy(g->player.pos, g->player.pos + 3, bin.pos);
    if (g->pickups.nearDumpster(*g, bin) != 2) {
        g->pickups.dumpsterFrame(*g, bin);
        check(g->hudText.currentHelp() != nullptr, "the dumpster's help");
        check(g->controllerInstructions.active() && g->controllerInstructions.row() == ControllerInstructions::SearchDumpster,
              "with the picture of its buttons");
    } else check(false, "at the dumpster");
    if (!failures) std::puts("devicetext: ok");
    return failures != 0;
}
