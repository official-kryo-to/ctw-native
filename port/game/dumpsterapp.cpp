// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "dumpsterapp.h"
#include "game.h"
#include "lookups.h"
#include "pickups.h"
#include "random.h"
#include "weapons.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

namespace {
int16_t aTan2(int32_t a, int32_t b) {   // ATan2(cFixed, cFixed): atan2f(a, b) x 10430 (FCVTZS), clamped to a short
    const int v = (int)(atan2f((float)a, (float)b) * 10430.f);
    return (int16_t)std::max(std::min(v, 0x7FFF), -0x8000);
}
}

// cDumpsterManager::Reset. Not ported: its four script callbacks (+8, +0x18, +0x28, +0x38, cleared to cWeakProxy's
// Null): no script in the port sets them (cBasePickup::WhenOpened and the others).
void DumpsterManager::reset() {
    launched = false;
    pickup = 0;
    playerId = 0;
    last[0] = last[1] = 0;
    lastFrame = 0;
    trash = 5;
    firstHelpSeen = false;   // (+0x60 and +0x61 in one STRH)
}

// cDumpsterManager::LaunchDumpster: the same place as the last search fewer than 0xE10 frames ago keeps the trash
// count; else this place and frame are kept and five bags put in. The player faces the dumpster:
// -ATan2(player x - x, y - player y). The pickup and the player kept, launched, then ScriptPlayer::SetDumpsterStart
// with the script's callback (+8), whether it is random stuff (type 33) and that heading.
void DumpsterManager::launch(Pickups& pickups, int id, uint32_t pickupUid, const int32_t pos[3],
                             const int32_t playerPos[3], uint32_t frame) {
    if (!(last[0] == pos[0] && last[1] == pos[1] && frame - lastFrame < 0xE10u)) {
        last[0] = pos[0];
        last[1] = pos[1];
        trash = 5;
        lastFrame = frame;
    }
    const int16_t heading = (int16_t)(0 - aTan2((int32_t)((uint32_t)playerPos[0] - (uint32_t)last[0]),
                                                (int32_t)((uint32_t)last[1] - (uint32_t)playerPos[1])));
    pickup = pickupUid;
    playerId = id;
    launched = true;
    const Pickups::Pickup* p = pickups.find(pickupUid);
    const bool randomStuff = p && p->type == Pickups::Dumpster;
    if (setDumpsterStart) setDumpsterStart(randomStuff, heading);
}

int DumpsterManager::pickUp(const Pickups& pickups, bool mission3B4Passed) const {   // cDumpsterManager::GetPickUp
    const Pickups::Pickup* p = pickups.find(pickup);
    if (!p) return 8;
    const int type = p->type & 0xFF;
    if ((type & 0xFC) == 0x14 && !mission3B4Passed) return 7;
    return type;
}

// cDumpsterManager::GetRandomPickupType: cPickupRandomStuff's GetRandomPickupType (+0xD4) for type 33, whose ClassId is
// 0x50; else 10
int DumpsterManager::randomPickupType(const Pickups& pickups) const {
    const Pickups::Pickup* p = pickups.find(pickup);
    if (!p || p->type != Pickups::Dumpster) return 0xA;
    return (int)p->randomStuff;
}

// cDumpsterManager::GetAmmo: the pickup's Ammo (vtable +0x278): +0xD2 for money and the weapons, 0 for the others
int DumpsterManager::ammo(const Pickups& pickups) const {
    const Pickups::Pickup* p = pickups.find(pickup);
    if (!p) return 0;
    if (p->type == Pickups::Money || Pickups::weaponFromType(p->type)) return (uint16_t)p->amount;
    return 0;
}

void DumpsterManager::collectPickUp(Pickups& pickups) const {   // cDumpsterManager::CollectPickUp
    if (Pickups::Pickup* p = pickups.find(pickup)) pickups.setAsDumpsterCollected(*p, (uint8_t)playerId);
}

uint16_t DumpsterManager::dumpsterHeading(const Pickups& pickups) const {   // cDumpsterManager::GetDumpsterHeading
    const Pickups::Pickup* p = pickups.find(pickup);
    return p ? p->heading : 0;
}

// ---- Gui::cDumpsterWeaponStashApp ----

namespace {
constexpr int kAppType = 0x41;   // cPdaApp(0x41, 0x40): its type (+0x144)

// cGXTFile::GetString(id, args...): the string with each 0xFEFF replaced by the next argument as a string and each
// 0xFEFE by the next argument's 16 bits in "%d". An argument is a pointer read either way: a string's first unit is
// its number, a number's units its string. (An id out of range leaves the last string, as the shared buffer does.)
struct GxtArg { std::u16string str; uint16_t num = 0; };
GxtArg textArg(const std::u16string& s) { return {s, s.empty() ? (uint16_t)0 : (uint16_t)s[0]}; }
GxtArg numArg(uint16_t n) { return {n ? std::u16string(1, (char16_t)n) : std::u16string(), n}; }
std::u16string gxtFormat(const Game& g, int id, std::initializer_list<GxtArg> args) {
    static std::u16string last;
    const std::u16string s = g.mainText(id);
    if (s.empty()) return last;
    std::u16string out;
    size_t next = 0;
    for (char16_t c : s) {
        if (c == 0xFEFE || c == 0xFEFF) {
            const GxtArg& a = next < args.size() ? args.begin()[next] : GxtArg{};
            ++next;
            if (c == 0xFEFF) out += a.str;
            else for (char ch : std::to_string(a.num)) out += (char16_t)ch;
            continue;
        }
        out += c;
    }
    return last = out;
}

void help(Game& g, int id, int h, int v) {   // HUDImpl::DisplayHelp(id, font 0, 999999999, now, clear, false, none, h, v)
    // Not ported: HUDText::AddHelpToBrief (the brief's cScriptTextTree is not in the port) and the MissionText fallback
    const std::u16string text = g.mainText(id);
    if (!text.empty()) g.hudText.displayHelpAligned(text, 999999999u, true, true, nullptr, h, v, kAppType);
}

void sfx(int sample, int volume) {   // cAudioManager::PlaySfx(sample, volume, channel, loop 2, 0, false)
    if (Gui::PlaySfx) Gui::PlaySfx(sample, volume);
}

bool hasWeapon(const WeaponManager& w, int type) {   // cWeaponManager::HasWeapon: a slot's weapon of that type
    for (int s = 0; s < WeaponManager::kSlots; ++s)
        if (w.inSlot(s) && w.inSlot(s)->type == type) return true;
    return false;
}
}

Gui::Sprite* DumpsterApp::addSprite(int data, int x, int y) {
    sprites_.emplace_back();
    Gui::Sprite& s = sprites_.back();
    s.data = data;
    if (data >= 0 && data < (int)spriteData.size()) { s.w = spriteData[(size_t)data].w; s.h = spriteData[(size_t)data].h; }
    s.setPos(x, y);
    return &s;
}

Gui::Sprite* DumpsterApp::addText(const std::u16string& text, int x, int y, uint16_t width, uint8_t justify) {
    sprites_.emplace_back();
    Gui::Sprite& s = sprites_.back();
    s.text = text;
    s.textWidth = width;
    s.justify = justify;
    s.setPos(x, y);
    return &s;
}

void DumpsterApp::removeSprite(Gui::Sprite*& s) {
    if (!s) return;
    for (auto it = sprites_.begin(); it != sprites_.end(); ++it)
        if (&*it == s) { sprites_.erase(it); break; }
    s = nullptr;
}

// cDumpsterWeaponStashApp's constructor, then cDumpsterWeaponStashApp::Init.
// Not ported: cReplayMgr::SetMinigameRunning, cPdaApp::UseScreenSaver, cTaskBar::ShowEmailAlert, cPda::Enable: the port
//   has no replay, screen saver, task bar or PDA switch (nor the PDA's +0x179C and the task bar's two vtable calls).
// Not ported: cPdaApp::Init past the app's state 1 (cContainerWnd::Init, the mini HUD and HUD bars hidden, the help
//   queue's ClearQueue): the port's HUD has no mini HUD, bars or queue of that kind.
// Not ported: cBgManager::LoadBgPalette (greendumpscreenpalette.pal / DumpsterScreenPaletteBg.pal): the drawing.
// Not ported: cResourceManager::Load, Release and AddRef, cTextureManager::IsLoaded and Load: the background texture
//   (gGameDir +0x34's entry +0x9A / +0x8E, +0x210), the drawing.
// Not ported: cSprite::SetSpriteScale of the exit sprite by 4/3 over the screen's aspect, and the pickup button's width
//   by it (SetDimensions, which LoadDumpsterContents sets again): the drawing.
// Not ported: cCockroach::cCockroach, the four cockroaches (+0x218..+0x230): they only run once LaunchCockroaches, from
//   Spawn3DBag, finds a 3D cBinBag, and the port cannot make those physics props; until then their sprites stay
//   hidden and their Process does nothing.
void DumpsterApp::start(Game& g, const std::vector<SpriteDef>& data, const DumpsterTables& t, bool randomStuff) {
    sprites_.clear();
    itemList_.clear();
    windows_.clear();
    window_.children.assign(window_.children.size(), nullptr);
    window_.childCount = 0;
    game_ = &g;
    tables_ = &t;
    spriteData = data;
    state_ = 0;
    finished_ = finishCode_ = false;
    pickup_ = nullptr;
    for (auto*& i : items_) i = nullptr;
    for (auto*& s : trashOutline_) s = nullptr;
    pressLock_ = anyHeld_ = bright_ = false;
    type_ = 7;   // (qword_47AF60: 7, 10)
    stuff_ = 10;
    palette_ = 0;
    nextId_ = 0x59;
    selected_ = 0;
    blink_ = 0;
    blinkOn_ = false;
    counter_ = swaps_ = 0;
    closed_ = true;
    collectAt4_ = searched_ = false;
    slide_ = 0;
    firstVisible_ = true;
    hudBottom_ = 40;   // (cPdaApp's constructor: qword_478EA8)
    exitPressed = false;
    pdaState_ = 1;     // (cPdaApp::Init: the intro)
    g.hudText.deleteCurrentObjective();
    count_ = g.dumpsters.trash;
    for (uint32_t i = 0; i < count_; ++i) {
        ++nextId_;
        const uint32_t r = Rand32NonCritical(3);
        const int16_t throwSfx = r == 2 ? 0x26E : r == 1 ? 0x26D : 0x26C;
        windows_.push_back(std::make_unique<Gui::ThrowableItem>(&window_, 0, 0, (uint8_t)i, 0x1D8, throwSfx));
        items_[i] = static_cast<Gui::ThrowableItem*>(windows_.back().get());
    }
    selected_ = (int32_t)count_ - 1;
    const int px = (int)Rand32NonCritical(0x3C0) + 0x10;
    ++nextId_;
    windows_.push_back(std::make_unique<Gui::Button>(&window_, 0, 0, 0, 0, -1, -1));
    pickup_ = static_cast<Gui::Button*>(windows_.back().get());
    pickup_->setPosition(px, 0x180);
    ++nextId_;
    windows_.push_back(std::make_unique<Gui::Button>(&window_, 0, 0, 0, 0, -1, 0x145));
    yes_ = static_cast<Gui::Button*>(windows_.back().get());
    ++nextId_;
    windows_.push_back(std::make_unique<Gui::Button>(&window_, 0, 0, 0, 0, -1, 0x145));
    no_ = static_cast<Gui::Button*>(windows_.back().get());
    random_ = randomStuff;
    slide_ = random_ ? 0x200 : -0x200;
    g.startMinigameCam(random_ ? 0xA000 : -0xA000);   // cMinigameCam: qword_47A6A0 / qword_47F010
    for (int i = 0; i < 8; ++i) {   // (the cockroaches' splats)
        splatB_[i] = addSprite(i & 1 ? 11 : 12, 0, 0);
        splatA_[i] = addSprite(i & 1 ? 1 : 6, 0, 0);
        splatB_[i]->b1F = 0xD;
        splatA_[i]->b1F = 0xC;
        splatB_[i]->show(false);
        splatA_[i]->show(false);
    }
    for (int i = 0; i < 8; ++i) {
        splatD_[i] = addSprite(11, 0, 0);
        splatC_[i] = addSprite(1, 0, 0);
        splatD_[i]->b1F = 0xD;
        splatC_[i]->b1F = 0xC;
        splatD_[i]->show(false);
        splatC_[i]->show(false);
        splatD_[i]->setPriority(3);
        splatC_[i]->setPriority(3);
    }
    flash_ = random_ ? addSprite(0, 0x339, 0x1AE) : addSprite(0, 0x78, 0x78);
    flash_->setOffset(random_ ? 0x100 : -0x100, 0);
    flash_->b68 = true;
    flash_->f6C = 1.f;
    flash_->setPriority(1);
    flashTimer_ = 0;
    flashOn_ = false;
    for (Gui::Button* b : {yes_, no_}) {   // their labels, then cButton::Visible(false)
        b->setSprite(addText(g.mainText(b == yes_ ? 0xDD : 0xDE), 0, 0, 0x3F4, 0), true);
        b->sprite->show(false);
    }
    text195_ = addText(g.mainText(0x195), 0, 0x54, 0x400, 1);
    text195_->show(false);
    found_ = addText(g.mainText(0x196), 0xC8, 0x54, 0x400, 1);
    found_->show(false);
    type_ = g.dumpsters.pickUp(g.pickups, g.saveGame.isMissionPassed(ActStructure::kMission3B4));
    sprite_ = t.pickupSprite[type_];
    outlineSprite_ = (uint32_t)(sprite_ - 0xF) <= 0x1C ? t.outlineSprite[sprite_ - 0xF] : 0;
    palette_ = t.pickupPalette[type_];
    if (type_ == Pickups::Dumpster) {
        stuff_ = g.dumpsters.randomPickupType(g.pickups);
        // Not ported: cTradeManager::GetPlayerInventory's GetMaxStorage == GetCurrStorage (a full trade inventory turns
        //   a 9, drugs, into 3, money, with the sprites 0x16 / 0x25): the trade inventory is not in the port.
        const int k = stuff_ + 4;
        sprite_ = stuff_ + 0x13;
        int index = stuff_;
        outlineSprite_ = 0;
        if ((uint32_t)k <= 0x1C && (0x1F8D7FF7u >> k & 1)) {
            index = t.stuffType[k];
            outlineSprite_ = t.stuffOutline[k];
        }
        palette_ = t.stuffPalette[index];
    }
    startPos_[0] = g.player.pos[0];
    startPos_[1] = g.player.pos[1];
    // AddMinigameExitButton(0x3D0, 0x2D0) / (0x16C, 0x168): its window, a click calls OnExitButtonPress
    exitWnd_.x = (random_ ? 0x3D0 : 0x16C) - 0x2A;
    exitWnd_.y = (random_ ? 0x2D0 : 0x168) - 0x2A;
    exitWnd_.setMessageCallback(Gui::MsgClick, [this](const Gui::MessageParams&) { onExitButtonPress(); });
    window_.addChildControl(&exitWnd_);
    active_ = true;
}

// cDumpsterWeaponStashApp::ProcessIntro: the screen slides in by 20 a frame, then the app runs
void DumpsterApp::processIntro() {
    slide_ = random_ ? slide_ - 0x14 : slide_ + 0x14;
    if (random_ ? slide_ >= 1 : slide_ < 0) {
        transitionSprites(slide_, 0);
        return;
    }
    slide_ = 0;
    pdaState_ = 2;
    transitionSprites(0, 0);
}

// cDumpsterWeaponStashApp::TransitionSprites: every sprite offset by (dx, dy), the bags' centred on them
void DumpsterApp::transitionSprites(int dx, int dy) {
    if (pickup_) {   // (cButton::Offset)
        if (pickup_->sprite) pickup_->sprite->setOffset(dx - 0x19, dy + 0x14);
        if (pickup_->highlight) pickup_->highlight->setOffset(dx - 0x19, dy + 0x14);
    }
    if (outline_) outline_->setOffset(dx - 0x19, dy + 0x14);
    for (Gui::ThrowableItem* it : items_)
        if (it && it->sprite) it->sprite->setOffset(dx + (int)it->sprite->w / 2, dy - (it->sprite->h >> 1));
    for (int i = 0; i < 8; ++i)
        for (Gui::Sprite* s : {splatA_[i], splatB_[i], splatC_[i], splatD_[i]})
            if (s) s->setOffset(dx, dy);
    for (Gui::Sprite* s : {flash_, text195_, found_, outline_})
        if (s) s->setOffset(dx, dy);
}

void DumpsterApp::process(Game& g) {
    if (!active_) return;
    if (pdaState_ == 1) {
        processIntro();
        return;
    }
    window_.process();   // cPdaApp::Process: cContainerWnd::Process
    // Not ported: cDumpsterWeaponStashApp::ProcessController (cPlayer::GetPad) and cPdaApp::Process's keyboard key 0
    //   (LIB_KeyboardState) clicking the exit button: the port has neither the pad's words nor the key.
    TouchScreen* ts = Gui::gTouchScreen;
    if (state_ == 0 && ts && ts->dragMagnitude() >= 0x29) {   // cDumpsterWeaponStashApp::Process
        int32_t d[2];
        ts->dragDirection(d);
        const uint16_t x = (uint16_t)ts->last[0];
        if (d[1] >= 1 && (random_ ? x > 0x200 : x < 0x200)) topOnDrag(g);
    }
    if (flashOn_ && ++flashTimer_ == 0x5A) {
        flash_->b68 = true;
        flash_->f6C = 1.f;
        flash_->show(true);
    }
    const int64_t dx = (int32_t)((uint32_t)startPos_[0] - (uint32_t)g.player.pos[0]);
    const int64_t dy = (int32_t)((uint32_t)startPos_[1] - (uint32_t)g.player.pos[1]);
    const bool moved = dx * dx + dy * dy > 0x4000000;
    auto finish = [&] {   // (SetFinished's body, inlined)
        if (finished_ || g.secondaryFade.fading()) return;
        finished_ = finishCode_ = true;
        if (hasTask && taskComplete) taskComplete();
    };
    if (state_ == 0) {
        if (exitPressed || moved) finish();
    } else if (state_ == 4) {
        if (++counter_ >= 0x3D) {
            if (collectAt4_) g.dumpsters.collectPickUp(g.pickups);
            closeDumpster(g);
            finish();
        }
    } else if (state_ == 1) {
        loadDumpsterContents();
        for (uint32_t i = 0; i < count_; ++i) {
            Gui::Sprite* s = items_[i]->sprite;
            s->setOffset((int)s->w / 2, -(s->h >> 1));
            s->show(true);
            window_.addChildControl(items_[i]);
        }
        pickup_->sprite->show(true);
        window_.addChildControl(pickup_);
        state_ = 2;
    } else if (state_ == 2) {
        for (uint32_t i = 0; i < count_; ++i) {   // the bags not flying back in front
            Gui::ThrowableItem* it = items_[i];
            if (it && it->sprite && it->sprite->shown && it->state != 2) it->sprite->setPriority(3);
        }
        if (count_ && selected_ != -1) {   // the selected bag's outline blinks every sixth frame, off while touched
            Gui::Sprite* o = trashOutline_[selected_];
            if (ts && ts->count) {
                o->show(false);
                outline_->show(false);
                blink_ = 0;
                blinkOn_ = false;
            } else if (++blink_ >= 6) {
                o->show(blinkOn_ ? !o->shown : true);
                blink_ = 0;
                blinkOn_ = true;
            }
        } else {
            for (uint32_t i = 0; i < count_; ++i) trashOutline_[i]->show(false);
        }
        if (exitPressed || moved) {
            closeDumpster(g);
            finish();
        }
        if (count_ && firstVisible_) {   // the first shown bag is the selected one, once
            selected_ = -1;
            for (uint32_t j = 0; j < count_; ++j)
                if (items_[j]->sprite->shown) { selected_ = (int32_t)j; break; }
            firstVisible_ = false;
        }
        if (!count_ || selected_ == -1) {   // no bag: the pickup's outline blinks instead, the flash off
            flashTimer_ = 0;
            flashOn_ = false;
            flash_->show(false);
            if (++blink_ >= 6) {
                outline_->show(blinkOn_ ? !outline_->shown : true);
                blink_ = 0;
                blinkOn_ = true;
            }
        }
        if (anyHeld_ && count_) {   // of the bags held this frame the first nearest the press (|dx + 32| + |dy + 32|)
            Gui::ThrowableItem* held[5] = {};
            uint32_t n = 0;
            for (uint32_t i = 0; i < count_; ++i) {
                Gui::ThrowableItem* it = items_[i];
                if (!it) continue;
                if (it->held) held[n++] = it;
                it->held = false;
            }
            if (n) {
                uint32_t best = 0;
                int32_t min = -1;
                for (uint32_t k = 0; k < n; ++k) {
                    const int32_t d = std::abs((int32_t)((uint32_t)held[k]->x - (uint32_t)pressAt_[0] + 0x20u)) +
                                      std::abs((int32_t)((uint32_t)held[k]->y - (uint32_t)pressAt_[1] + 0x20u));
                    if (d < min) { best = k; min = d; }
                }
                if (held[best]) held[best]->selected = true;
            }
        }
    } else if (state_ == 3) {   // the pickup glides to its place while the palette flashes
        flash_->b68 = false;
        flash_->f6C = 1.f;
        flash_->show(false);
        flashTimer_ = 0;
        flashOn_ = false;
        if (++counter_ % 5 == 0) {
            ++swaps_;
            bright_ = !bright_;   // (cGlobalSpriteManager::LoadSpritePalette: Bright, then Dark)
            if (bright_) sfx(0x140, 0x14);
        }
        const int tx = random_ ? 0x2B2 : 0x5F, ty = random_ ? 0x1C2 : 0x35;
        const int x = pickup_->x, y = pickup_->y;
        if (x == tx && y == ty) {
            if (counter_ >= (random_ ? 0x3Cu : 0x1Eu)) finish();
        } else {
            const int nx = x > tx ? std::max(x - 0xF, tx) : x < tx ? std::min(x + 0xF, tx) : x;
            pickup_->setPosition(nx, std::max(y - 0xF, ty));
        }
    } else if (state_ == 5) {
        if (++counter_ >= 0x10) {
            window_.addChildControl(yes_);
            window_.addChildControl(no_);
            state_ = 6;
        }
    } else if (state_ == 6) {
        g.hudText.setTextBoxTouchedRequired(true);
        if (g.hudText.isTextBoxBeingTouched()) {
            givePickupToPlayer(g, false);
            state_ = 3;
        }
    }
    // with the minigame task gone the PDA goes back to the HUD (cPda::LoadApp(0x10))
    // Not ported: cPda::IsTransitioning (the port's PDA does not transition between apps)
    if (!hasTask) unload = true;
}

// cDumpsterWeaponStashApp::Top_OnDrag: the lid opens
// Not ported: the cCockroach sprites' offsets (0, -0x1D6) / (0, -0xA5) (see start)
void DumpsterApp::topOnDrag(Game& g) {
    if (random_) {
        hudBottom_ = 0x124;
        if (g.dumpsters.firstHelpSeen) help(g, 0x1A8, 2, 3);
        else {
            help(g, 0x1A7, 2, 3);
            g.dumpsters.firstHelpSeen = true;
        }
    } else {
        help(g, 0x19D, 2, 2);
    }
    sfx(0x27E, 100);
    state_ = 1;
    Pickups::Pickup* p = g.pickups.find(g.dumpsters.pickup);
    if (p && closed_) {
        g.pickups.setState(*p, 3);
        closed_ = false;
    }
}

// cDumpsterWeaponStashApp::LoadDumpsterContents: the pickup's button and outline, a bag of one of the three sprites
// each with its outline, laid out (BuildDumpster), then each bag's sprite made again from the furthest back to the
// nearest (the lowest on the screen last: in front)
// Not ported: the 3D cBinBag props (cDynamicProp model 0x6A at GetWeaponPickUpPos, turned by GetDumpsterHeading,
// cPhysical::SetMass 0x51, kept at +0x1D0..): the port has no physics props to make (see start).
void DumpsterApp::loadDumpsterContents() {
    const DumpsterTables& t = *tables_;
    flash_->b68 = false;
    flash_->f6C = 0.f;
    flash_->show(false);
    flashTimer_ = 0;
    flashOn_ = false;
    pickup_->setSprite(addSprite(sprite_, 0, 0), true);
    // cDumpsterWeaponStashApp::Pickup_OnClick: Pickup_Click at the press in the app's space
    pickup_->setMessageCallback(Gui::MsgPress, [this](const Gui::MessageParams& m) {
        const auto& p = static_cast<const Gui::OnClickParams&>(m);
        pickupClick(*game_, pickup_->x + p.x, pickup_->y + p.y);
    });
    pickup_->sprite->setPriority(3);
    pickup_->w = pickup_->h = 0x60;   // (cWnd::SetDimensions)
    pickup_->useCooldown = false;
    pickup_->sprite->b1F = (uint8_t)palette_;
    outline_ = addSprite(outlineSprite_, 0, 0);
    outline_->show(false);
    outline_->setPriority(3);
    outline_->b1F = 9;
    pickup_->sprite->setOffset(-0x19, 0x14);   // (cButton::Offset)
    outline_->setOffset(-0x19, 0x14);
    itemList_.assign(items_, items_ + count_);
    for (uint32_t i = 0; i < count_; ++i) {
        Gui::ThrowableItem* it = items_[i];
        it->setSprite(addSprite(t.trashSprite[Rand32NonCritical(3)], 0, 0), true);
        it->sprite->show(false);
        it->sprite->b1F = 1;
        it->sprite->setPriority(3);
        it->setMessageCallback(Gui::MsgPress, [this](const Gui::MessageParams& m) {
            trashOnPress(static_cast<const Gui::OnClickParams&>(m));
        });
        it->list = &itemList_;
        it->setMessageCallback(Gui::MsgThrown, [this](const Gui::MessageParams& m) { trashThrown(m); });
        it->useCooldown = false;
    }
    for (uint32_t i = 0; i < count_; ++i) {
        trashOutline_[i] = addSprite(18, 0, 0);
        trashOutline_[i]->setPriority(3);
        trashOutline_[i]->b1F = 9;
        trashOutline_[i]->show(false);
    }
    buildDumpster();
    if (!count_) return;
    int32_t ys[5], order[5];
    for (uint32_t i = 0; i < count_; ++i) ys[i] = items_[i]->sprite->pos[1];
    for (uint32_t k = 0; k < count_; ++k) {   // the lowest first (the first of equals)
        int32_t idx = 0, max = 0;
        for (uint32_t j = 0; j < count_; ++j)
            if (ys[j] > max) { idx = (int32_t)j; max = ys[j]; }
        order[k] = idx;
        ys[idx] = 0;
    }
    for (int k = (int)count_ - 1; k >= 0; --k) {
        Gui::ThrowableItem* it = items_[order[k]];
        Gui::Sprite* old = it->sprite;
        Gui::Sprite* s = addSprite(old->data, 0, 0);
        it->setSprite(s, false);
        removeSprite(old);
        s->b1F = 1;
        s->setPriority(3);
    }
    for (int k = (int)count_ - 1; k >= 0; --k) {
        const int x = trashOutline_[k]->pos[0], y = trashOutline_[k]->pos[1];
        removeSprite(trashOutline_[k]);
        trashOutline_[k] = addSprite(18, 0, 0);
        trashOutline_[k]->setPos(x, y);
        trashOutline_[k]->setPriority(3);
        trashOutline_[k]->b1F = 9;
        trashOutline_[k]->show(false);
    }
}

// cDumpsterWeaponStashApp::BuildDumpster: layout 6 for type 5, else one of ten (the draw is made either way)
void DumpsterApp::buildDumpster() {
    const DumpsterTables& t = *tables_;
    const uint32_t draw = Rand32NonCritical(0xA);
    const uint32_t r = type_ == 5 ? 6 : draw;
    const int px = t.pickupX[r] + (random_ ? 0x2BC : 0), py = random_ ? 0x1F0 : 0x92;
    pickup_->setPosition(px, py);
    outline_->setPos(px, py);
    for (uint32_t i = 0; i < count_; ++i) {
        items_[i]->sprite->show(true);
        const float x = std::fma((float)t.itemX[r][i], 2.f, random_ ? 600.f : -25.f);
        const float y = std::fma((float)t.itemY[r][i], 1.75f, random_ ? 420.f : 50.f);
        items_[i]->setPosition((int)x, (int)y);
        trashOutline_[i]->setPos(-500, -500);
    }
}

// cDumpsterWeaponStashApp::Trash_OnPress: a shown bag not flying is held, the press kept in the app's space
void DumpsterApp::trashOnPress(const Gui::OnClickParams& p) {
    if (pressLock_) return;
    auto* it = static_cast<Gui::ThrowableItem*>(p.wnd);
    if (!it->sprite->shown || it->state == 2) return;
    anyHeld_ = true;
    it->held = true;
    pressAt_[0] = it->x + p.x;
    pressAt_[1] = it->y + p.y;
}

// cDumpsterWeaponStashApp::OnRelease: while searching, no bag held or selected
void DumpsterApp::AppWindow::onRelease(const Gui::OnClickParams&) {
    if (app.state_ != 2) return;
    for (uint32_t i = 0; i < app.count_; ++i) {
        app.items_[i]->selected = false;
        app.items_[i]->held = false;
    }
    app.pressLock_ = app.anyHeld_ = false;
}

// cDumpsterWeaponStashApp::Trash_Thrown: the thrown bag goes to the end of the five, one bag less
// Not ported: Spawn3DBag, the 3D bag thrown out of the dumpster and LaunchCockroaches (see start)
void DumpsterApp::trashThrown(const Gui::MessageParams& p) {
    for (int i = 0; i < 5; ++i) {
        if (p.wnd != items_[i] || !items_[i]->sprite->shown) continue;
        for (int j = i; j < 4; ++j) items_[j] = items_[j + 1];
        items_[4] = static_cast<Gui::ThrowableItem*>(p.wnd);
        if (count_) --count_;
        return;
    }
}

// cDumpsterWeaponStashApp::Pickup_Click: not while it glides away, nor under a shown bag; then taken
void DumpsterApp::pickupClick(Game& g, int x, int y) {
    if (state_ == 3) return;
    for (uint32_t i = 0; i < count_; ++i) {
        const Gui::ThrowableItem* it = items_[i];
        if (!it || !it->sprite || !it->sprite->shown) continue;
        if (it->x <= x && (int32_t)((uint32_t)it->x + it->w) > x && it->y <= y && (int32_t)((uint32_t)it->y + it->h) > y)
            return;
    }
    outline_->show(false);
    pickup_->sprite->setPriority(2);
    givePickupToPlayer(g, true);
}

void DumpsterApp::collected() {
    sfx(0x140, 0x14);
    bright_ = true;   // (DumpsterPaletteSpritesBright.pal)
    state_ = 3;
    counter_ = swaps_ = 0;
}

// cDumpsterWeaponStashApp::GivePickupToPlayer. A weapon touched: given with the pickup's ammo (twice its pickup ammo
// if none); a melee weapon carried already is rejected; one that cannot be given is swapped (or rejected if carried).
// From the swap's box (fromTouch false) it replaces the slot's weapon. Random stuff shows what it was (0x1AB with
// 0x1AC + r): 3 is $10, 5 and 6 are health (to at most 0x5F, then + 0x20).
// Not ported: SetPhoneTextScale(1.25, 1.5) and RestorePhoneTextScale(1.0) around the text (the drawing's scale)
void DumpsterApp::givePickupToPlayer(Game& g, bool fromTouch) {
    const int w = Pickups::weaponFromType(type_);
    if (w) {
        const WeaponInfo& info = Weapons_Info(w);
        if (!fromTouch) {
            g.giveWeapon(w, g.dumpsters.ammo(g.pickups), true);
            if (Weapon* cur = g.playerWeapons.current()) cur->unload();   // cWeaponManager::Unload(true)
            if (!searched_) {
                g.dumpsters.collectPickUp(g.pickups);
                searched_ = true;
            }
            return;
        }
        const int slot = info.slot & 0xFF;
        int ammo = g.dumpsters.ammo(g.pickups);
        if (!ammo) ammo = info.pickupAmmo * 2;
        const bool has = hasWeapon(g.playerWeapons, w);
        const Weapon* carried = g.playerWeapons.inSlot(slot);
        if (has && carried && carried->ammoCount() == -1) {
            rejectWeapon(g);
            return;
        }
        if (!g.giveWeapon(w, ammo, false)) {
            if (hasWeapon(g.playerWeapons, w)) rejectWeapon(g);
            else swapWeapon(g);
            return;
        }
        if (Weapon* cur = g.playerWeapons.current()) cur->unload();
        collected();
        if (!searched_) {
            g.dumpsters.collectPickUp(g.pickups);
            searched_ = true;
        }
        return;
    }
    removeSprite(found_);
    static const int kText[9] = {0x1AC, 0x1AD, 0x1AE, 0x1AF, 0x1B0, 0x1B1, 0x1B2, 0x1B3, 0x1B4};
    int sample = -1;
    if (stuff_ >= 0 && stuff_ <= 8) {
        found_ = addText(gxtFormat(g, 0x1AB, {textArg(g.mainText(kText[stuff_]))}), 0x12C, 0x258, 0x400, 1);
        if (stuff_ == 3) {
            g.giveMoney(10);
            sample = 0x354;
        } else if (stuff_ == 5 || stuff_ == 6) {
            const uint8_t h = (uint8_t)g.player.health;
            g.player.health = (uint8_t)((h < 0x5F ? h : 0x5F) + 0x20);
            sample = 0x22A;
        } else {
            sample = stuff_ >= 7 ? 0x1CB : 0x1CD;
        }
    } else if (stuff_ == 9) {
        Rand32NonCritical(4);       // (the drug)
        Rand32NonCritical(2);       // (how many, one or two)
        // Not ported: cTradeManager::GetTradeItemById and ccTradeInventory::AddItem, the drugs (qword_467680's item,
        //   as many as there is room for: GetMaxStorage less GetCurrStorage) and the text 0x198 with that count and
        //   the item's name: the trade inventory is not in the port.
        sample = 0x354;
    }
    if (sample >= 0) sfx(sample, 0x7F);
    if (!searched_) {
        g.dumpsters.collectPickUp(g.pickups);
        searched_ = true;
    }
    collected();
}

// cDumpsterWeaponStashApp::SwapWeapon: the help box asks to swap the slot's weapon (0x126 with both names)
// Not ported: DisplayHelp's third and fourth bools (false, true): the port's help box has no such flags
void DumpsterApp::swapWeapon(Game& g) {
    const int w = Pickups::weaponFromType(type_);
    const Weapon* carried = g.playerWeapons.inSlot(Weapons_Info(w).slot & 0xFF);
    const int old = carried ? carried->type : 0;
    const std::u16string a = g.mainText(Weapons_Info(w).textId).substr(0, 0x3F);   // (UnicodeStrcpy, 0x40)
    const std::u16string b = g.mainText(Weapons_Info(old).textId).substr(0, 0x3F);
    g.hudText.displayHelpAligned(gxtFormat(g, 0x126, {textArg(a), textArg(b)}), 0, true, true, nullptr, 1, 0, kAppType);
    state_ = 6;
}

void DumpsterApp::rejectWeapon(Game& g) {   // cDumpsterWeaponStashApp::RejectWeapon
    setFinished(g);
    closeDumpster(g);
}

// cDumpsterWeaponStashApp::SetFinished: finished (code 1) unless the player's screen fades, the task's callback
void DumpsterApp::setFinished(Game& g) {
    if (finished_ || g.secondaryFade.fading()) return;
    finished_ = finishCode_ = true;
    if (hasTask && taskComplete) taskComplete();
}

void DumpsterApp::closeDumpster(Game& g) {
    Pickups::Pickup* p = g.pickups.find(g.dumpsters.pickup);
    if (!p || closed_ || searched_) return;
    g.pickups.closeDumpster(g, *p);
    closed_ = true;
}

void DumpsterApp::onExitButtonPress() {   // cDumpsterWeaponStashApp::OnExitButtonPress
    finished_ = finishCode_ = true;
}

// cDumpsterWeaponStashApp::DeInit, then cDumpsterWeaponStashApp::Shutdown: the help and texts cleared, the dumpster
// closed unless it was searched, every window and sprite gone, the search over; the player's camera again.
// Not ported: cReplayMgr::SetMinigameRunning, cPdaApp::DeInit (its HUD bars and app windows), the PDA's +0x179C and
//   the task bar (see start).
// Not ported: cBgManager::RestoreDefaultBgPalette, RestoreDefaultSpritePalette, DeleteMinigameExitButton (the drawing)
void DumpsterApp::stop(Game& g) {
    if (!active_) return;
    g.hudText.clearHelp();
    g.hudText.clearAllPrintTexts();
    closeDumpster(g);
    window_.children.assign(window_.children.size(), nullptr);
    window_.childCount = 0;
    for (auto*& i : items_) i = nullptr;
    for (auto*& s : trashOutline_) s = nullptr;
    itemList_.clear();
    windows_.clear();
    pickup_ = yes_ = no_ = nullptr;
    sprites_.clear();
    flash_ = text195_ = found_ = outline_ = nullptr;
    for (int i = 0; i < 8; ++i) splatA_[i] = splatB_[i] = splatC_[i] = splatD_[i] = nullptr;
    spriteData.clear();
    g.dumpsters.launched = false;
    g.restoreCam();   // Shutdown: cFollowPedCam (0x23000) from the minigame camera's view
    active_ = false;
    pdaState_ = 3;   // (cPdaApp::Shutdown)
}
