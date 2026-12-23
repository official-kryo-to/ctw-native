// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "devicetext.h"
#include "hud.h"
#include "text/gxt.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <map>

namespace DeviceText {
namespace {

// The words of the original (`*`: anything up to the next part) and what stands there with a keyboard and mouse, and
// with a controller. {Name} is InputPrompt's name for that InputAction. A string's rows are all applied, in order.
struct Row {
    const char* file;
    int id;
    const char16_t* words;
    const char* keys;
    const char* pad;
};

constexpr char16_t kDisplayed[] = u"Touch the displayed button";
constexpr char16_t kHere[] = u"Touch here";
constexpr char16_t kIcon[] = u"Touch this icon";
constexpr char16_t kTip[] = u"\n \nTIP*.";
constexpr char kPressBox[] = "Press {TouchHelpBox}";

const Row kRows[] = {
    // the help box, touched by a click on it, or by the controller's buttons for it (Hud::update's padTouch)
    {"main", 0x126, kHere, "Click here", kPressBox},
    {"main", 0x164, kHere, "Click here", kPressBox},
    {"main", 0x36E, kHere, "Click here", kPressBox},
    {"main", 0x17A, u"touch*them", "click help boxes to clear them", "clear help boxes with {TouchHelpBox}"},
    // vehicles
    {"main", 0x127, u"Touch the vehicle button", "Press {EnterExit}", "Press {EnterExit}"},
    {"main", 0x14F, u"holding accelerate", "holding {Accelerate}", "holding {Accelerate}"},
    {"main", 0x14F, u"slide*brake button", "press {Handbrake}", "press {Handbrake}"},
    {"main", 0x19C, u"Tap*smash it", "Click the vehicle's window to smash it",
     "Press {PreviousWeapon} and {NextWeapon} in turn to smash the window"},
    {"ken_a01", 0x531, u"touch the vehicle button", "press {EnterExit}", "press {EnterExit}"},
    {"ken_a01", 0x532, u"Touch the vehicle button", "Press {EnterExit}", "Press {EnterExit}"},
    {"ken_a01", 0x537, u"Touch the vehicle button", "Press {EnterExit}", "Press {EnterExit}"},
    {"ken_a01", 0x533, kDisplayed, "Press {Accelerate}", "Press {Accelerate}"},
    {"ken_a01", 0x534, kDisplayed, "Press {Brake}", "Press {Brake}"},
    // on foot
    {"ken_a01", 0x52F, u"the virtual stick", "{Move}", "the {Move}"},
    // Not ported: climbing over what is in the way, on any device: the help names no control for it
    {"main", 0x158, u"touch*to vault", "you can vault", "you can vault"},
    {"ken_a02", 0x52F, u"touch primary attack", "press {Fire} or click", "press {Fire}"},
    {"ken_a02", 0x531, u"Touch primary attack", "Press {Fire} or click", "Press {Fire}"},
    {"ken_a02", 0x536, u"touch primary attack", "press {Fire} or click", "press {Fire}"},
    // the flying kick: C (Game::key), and cPlayerOnFoot::HandlePlayerSpecialMeele's left shoulder held and the lower button
    {"ken_a02", 0x532, kDisplayed, "Press C", "Hold {PreviousWeapon} and press {Confirm}"},
    {"ken_a02", 0x530, u"touch the Pause*icon", "press {PreviousWeapon} or {NextWeapon}", "press {PreviousWeapon} or {NextWeapon}"},
    {"ken_a02", 0x534, u"touch the pause*icon", "press {PreviousWeapon} or {NextWeapon}", "press {PreviousWeapon} or {NextWeapon}"},
    {"ken_a02", 0x535, u"by pressing*icon", "with {PreviousWeapon} or {NextWeapon}", "with {PreviousWeapon} or {NextWeapon}"},
    // the PDA, cutscenes, hotwiring
    {"ken_a03", 0x550, u"Touch the flashing*now", "Press {Pda} and open Email", "Press {Pda} and open Email"},
    {"ckna01", 0x587, u"Touch*screen", "Press {SkipScene}", "Press {SkipScene}"},
    {"hwire", 0x533, u"touch the screen", "use the mouse", "use the {Move}"},
    {"hwire", 0x533, u"Touch the screwdriver, slide it", "Hold the left button on the screwdriver, drag it",
     "Hold {Confirm} on the screwdriver, move it"},
    // the PDA's help tips
    {"pda", 0x618, u"Swipe left or right", "Use {Navigate}", "Use the {Navigate}"},
    {"pda", 0x618, u"touch the middle*open it", "press {Confirm} to open the middle one", "press {Confirm} to open the middle one"},
    {"pda", 0x618, u"Touch \xFF25", "Press {Back}", "Press {Back}"},
    {"pda", 0x61A, kTip, "", ""},
    {"pda", 0x61A, u"Tap an Email", "Click an Email", "Select an Email and press {Confirm}"},
    {"pda", 0x61E, u"Touch a Contact", "Click a Contact", "Select a Contact"},
    {"pda", 0x624, u"by touching*direction", "by dragging it, or with {Navigate}", "with the {Navigate}"},
    {"pda", 0x627, kIcon, "Click this icon", "Select this icon"},
    {"pda", 0x629, kIcon, "Click this icon", "Select this icon"},
    {"pda", 0x62A, kIcon, "Click this icon", "Select this icon"},
    {"pda", 0x62B, u"\n\nTIP*.", "", ""},
    {"pda", 0x62B, kIcon, "Click this icon", "Select this icon"},
    {"pda", 0x630, u"from the*of the screen", "with the left and right arrow keys", "with left and right on the {Navigate}"},
    {"pda", 0x630, u"Touch and slide up or down", "Press the up or down arrow key", "Press up or down on the {Navigate}"},
};

struct HintRow { const char* keys; const char* pad; const char* touch; };
const HintRow kHints[(int)Hint::Count] = {
    {"{Confirm} or Click to Open", "{Confirm} to Open", "Tap to Open"},
    {"Left/Right or Click: App  -  {Confirm}: Open  -  F11: Fullscreen  -  {Back}: Resume",
     "{Navigate}: App  -  {Confirm}: Open  -  {Back}: Resume", "Tap: Open App"},
    {"Click: Set GPS  -  Right-Click / C: Clear  -  Drag / Wheel: Pan & Zoom  -  {Back}: Back",
     "{Navigate}: Pan  -  {Back}: Back", "Tap: Set GPS  -  Drag: Pan"},
    {"Left/Right: Category  -  Up/Down: Scroll  -  {Back}: Back", "{Navigate}: Category & Scroll  -  {Back}: Back", ""},
    {"Up/Down: Select  -  Left/Right/Click: Change  -  Tab: Switch Tab  -  {Back}: Back",
     "{Navigate}: Select & Change  -  {Back}: Back", "Tap: Change"},
    {"Up/Down: Select  -  {Confirm}/Click: Confirm  -  {Back}: Back",
     "{Navigate}: Select  -  {Confirm}: Confirm  -  {Back}: Back", "Tap: Confirm"},
    {"Press {Confirm} or Click again to confirm.", "Press {Confirm} again to confirm.", "Tap again to confirm."},
    {"Up/Down or Wheel: Scroll  -  {Back}: Back", "{Navigate}: Scroll  -  {Back}: Back", "Tap the upper or lower half: Scroll"},
    {"Click to grab the stash", "Grab the stash", "Tap to grab the stash"},
};

struct Named { const char* name; InputAction action; };
const Named kNames[] = {
    {"Move", InputAction::Move}, {"Fire", InputAction::Fire}, {"EnterExit", InputAction::EnterExit},
    {"PreviousWeapon", InputAction::PreviousWeapon}, {"NextWeapon", InputAction::NextWeapon},
    {"Accelerate", InputAction::Accelerate}, {"Brake", InputAction::Brake}, {"Handbrake", InputAction::Handbrake},
    {"Pda", InputAction::Pda}, {"Confirm", InputAction::Confirm}, {"Back", InputAction::Back},
    {"Navigate", InputAction::Navigate}, {"SkipScene", InputAction::SkipScene}, {"TouchHelpBox", InputAction::TouchHelpBox},
};

std::string filled(const char* text, const PcSettings& settings, const InputNames& names) {
    std::string out;
    while (*text) {
        const char* end = *text == '{' ? std::strchr(text, '}') : nullptr;
        if (!end) { out += *text++; continue; }
        const std::string name(text + 1, end);
        for (const Named& n : kNames)
            if (name == n.name) out += InputPrompt(n.action, settings, names);
        text = end + 1;
    }
    return out;
}

std::u16string trimmed(std::u16string s) {
    while (!s.empty() && s.back() == 0) s.pop_back();
    return s;
}

// Where the words are in s
bool find(const std::u16string& s, const char16_t* words, size_t& from, size_t& to) {
    const std::u16string w = words;
    size_t part = 0, at = 0;
    for (bool first = true;; first = false) {
        const size_t star = w.find(u'*', part), n = (star == std::u16string::npos ? w.size() : star) - part;
        const size_t hit = s.find(w.data() + part, at, n);
        if (hit == std::u16string::npos) return false;
        if (first) from = hit;
        to = at = hit + n;
        if (star == std::u16string::npos) return true;
        part = star + 1;
    }
}

bool isRow(const Row& r, const std::string& file, int id) { return r.id == id && file == r.file; }

// The string's rows with this device's words; false (s as it was) when one of them is not in it
bool reword(std::u16string& s, const std::string& file, int id, const PcSettings& settings, const InputNames& names) {
    std::u16string out = s;
    for (const Row& r : kRows) {
        if (!isRow(r, file, id)) continue;
        size_t from = 0, to = 0;
        if (!find(out, r.words, from, to)) return false;
        const char* with = names.device == InputDevice::Gamepad ? r.pad : r.keys;
        out.replace(from, to - from, Hud_Utf8To16(filled(with, settings, names)));
    }
    s = out;
    return true;
}

struct Known { std::u16string text; std::string file; int id; };
std::vector<Known> g_known;   // the strings with rows, of the files loaded
unsigned g_added = 0;
const PcSettings* g_settings = nullptr;

const PcSettings& settingsInUse() {
    static const PcSettings defaults;
    return g_settings ? *g_settings : defaults;
}

InputNames namesInUse() {
    InputNames names;
    names.layout = settingsInUse().controllerLayout;
    return names;
}

// Is s the string with its arguments (0xFEFE, 0xFEFF) filled in? (Or as it is.)
bool same(const std::u16string& s, const std::u16string& known) {
    if (s == known) return true;
    const auto argument = [](char16_t c) { return c == 0xFEFE || c == 0xFEFF; };
    if (std::none_of(known.begin(), known.end(), argument)) return false;
    size_t at = 0;
    for (size_t part = 0; part <= known.size();) {
        const size_t end = (size_t)(std::find_if(known.begin() + part, known.end(), argument) - known.begin()), n = end - part;
        if (end == known.size()) return s.size() >= at + n && s.compare(s.size() - n, n, known, part, n) == 0;
        const size_t hit = s.find(known.data() + part, at, n);
        if (hit == std::u16string::npos || (part == 0 && hit != 0)) return false;
        at = hit + n;
        part = end + 1;
    }
    return false;
}
}   // namespace

void Add(const std::string& file, const std::vector<std::u16string>& strings) {
    g_known.erase(std::remove_if(g_known.begin(), g_known.end(), [&](const Known& k) { return k.file == file; }), g_known.end());
    const int first = file == "main" ? 0 : 0x52F;
    int last = -1;
    for (const Row& r : kRows) {
        const int i = r.id - first;
        if (file != r.file || r.id == last || i < 0 || i >= (int)strings.size()) continue;
        g_known.push_back({trimmed(strings[(size_t)i]), file, last = r.id});
    }
    ++g_added;
}

void Add(const std::string& file, const GxtFile& gxt) {
    std::vector<std::u16string> strings;
    for (size_t i = 0; i < gxt.count(); ++i) strings.push_back(gxt.get(i));
    Add(file, strings);
}

std::u16string Shown(const std::u16string& original, const PcSettings& settings, const InputNames& names) {
    if (names.device == InputDevice::Touch || original.empty()) return original;
    const std::u16string text = trimmed(original);
    // the file loaded last first: two files can have the same words
    for (auto k = g_known.rbegin(); k != g_known.rend(); ++k) {
        if (!same(text, k->text)) continue;
        std::u16string out = text;
        return reword(out, k->file, k->id, settings, names) ? out : original;
    }
    return original;
}

std::u16string Shown(const std::u16string& original) { return Shown(original, settingsInUse(), namesInUse()); }

unsigned Revision() {
    const PcSettings& s = settingsInUse();
    const InputNames names = namesInUse();
    const std::array<int, 12> now = {(int)names.device, (int)names.brand, names.layout, s.keyFire, s.keyThrow, s.keyEnterCar,
                                     s.keySprint, s.keyWheel, s.keyPda, s.keyMap, s.keyHorn, (int)g_added};
    static std::array<int, 12> before = now;
    static unsigned revision = 1;
    if (now != before) { before = now; ++revision; }
    return revision;
}

std::string HintText(Hint hint, const PcSettings& settings, const InputNames& names) {
    const HintRow& r = kHints[(int)hint];
    const char* text = names.device == InputDevice::Gamepad ? r.pad : names.device == InputDevice::Touch ? r.touch : r.keys;
    return filled(text, settings, names);
}

std::string HintText(Hint hint) { return HintText(hint, settingsInUse(), namesInUse()); }

Settings::Settings(const PcSettings& settings) : mine_(&settings) { g_settings = mine_; }
Settings::~Settings() { if (g_settings == mine_) g_settings = nullptr; }

std::vector<RowId> Rows() {
    std::vector<RowId> out;
    for (const Row& r : kRows) out.push_back({r.file, r.id});
    return out;
}

bool Matches(const std::string& file, int id, const std::u16string& original) {
    std::u16string s = original;
    const bool any = std::any_of(std::begin(kRows), std::end(kRows), [&](const Row& r) { return isRow(r, file, id); });
    InputNames names;
    names.device = InputDevice::KeyboardMouse;
    return any && reword(s, file, id, PcSettings{}, names);
}
}
