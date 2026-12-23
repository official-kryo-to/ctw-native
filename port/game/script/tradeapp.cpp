// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "script/tradeapp.h"
#include "game.h"
#include "gfx/assets.h"
#include "hud.h"
#include "os/gamefs.h"
#include "os/pak.h"
#include "sound.h"
#include <SDL.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <glad/gl.h>

namespace {
// The app's layout in the PDA's 1024 x 768 space (cBaseTradeApp's constructor and cBaseTradeApp::Process on a 4:3
// screen): two boxes of 2 x 3 cells
constexpr int kBagX[2] = {0x5A, 0x28F}, kBagY = 0xC0, kColumns = 2, kRows = 3, kCellW = 180, kCellH = 152;
constexpr int kExitX = 0x384, kExitY = 0x2A2, kExitSize = 0x60;
constexpr int kExitSprite = 9;
constexpr int kBagTexture[2] = {0xDC, 0xD9};   // in the background table: the player's open bag, the dealer's
constexpr int kBagTop = 768 - 0x2CC;           // (cBaseTradeApp::RenderBg measures from the bottom)
// cTradeQuantity: over the bag the goods are in, its buttons' rectangles and sprites
constexpr int kBoxX[2] = {-12, 0x226}, kBoxY = 0x34;
struct Button { int x, y, w, h, sprite, dx, dy; float scale; };
constexpr Button kPlus{278, 130, 70, 60, 1, 8, 8, 2.f}, kMinus{278, 193, 70, 60, 0, 8, 8, 2.f};
constexpr Button kConfirm{103, 445, 100, 45, 0x22, 0, 10, 1.f}, kCancel{242, 445, 100, 45, 2, 0, 10, 1.f};
constexpr uint32_t kWhite = 0xFFFFFFFFu, kGood = 0x50D050FFu, kBad = 0xE04040FFu, kGrey = 0xA0A0A0FFu;

bool inside(const Button& b, float x, float y) { return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h; }

uint16_t tableEntry(const std::vector<uint8_t>& t, int i) {
    uint16_t v = 0;
    if ((size_t)(i + 1) * 2 <= t.size()) std::memcpy(&v, t.data() + i * 2, 2);
    return v;
}

void sfx(int id) { TheSound().playHud(id, 0x7F); }

// cGXTFile::GetString(id, numbers...) with "%d" for each number; the text's own colour tags stay
std::u16string format(const std::u16string& s, std::initializer_list<uint32_t> numbers) {
    std::u16string out;
    size_t next = 0;
    for (char16_t c : s) {
        if (c != 0xFEFE && c != 0xFEFF) { out += c; continue; }
        const uint32_t n = next < numbers.size() ? numbers.begin()[next] : 0;
        ++next;
        for (char d : std::to_string(n)) out += (char16_t)d;
    }
    return out;
}

std::string ascii(const std::u16string& s) {   // (to measure it)
    std::string out;
    for (char16_t c : s) out += c < 0x80 ? (char)c : 'n';
    return out;
}

void text(float x, float y, float scale, uint32_t colour, const std::u16string& s, bool centred = false) {
    if (centred) x -= Hud_TextWidth(ascii(s), scale) * 0.5f;
    Hud_Text16(x, y, scale, colour, s);
}
}

TradePdaApp::TradePdaApp(int id, Game& game) : pda::PdaApp(id), game_(game) {
    game_.trade.openTrade();
    load();
}

// cBaseTradeApp::Init's sheet and SecondLoad's bags.
// Not ported: the place behind the bags (cTradeManager::GetBackgroundForDealer: its table is not among the extracted
// ones), the bags sliding, opening, filling up and their fronts over the goods (cBaseTradeApp::RenderBags,
// cBaseTradeApp::ProcessScrollBag,
// cBaseTradeApp::ProcessTradeTransitions), the trade info page (cBaseTradeApp::TradeInfo_OnClick)
// Not ported: cSprite::SetAlphaValue (the glow of + and - after a step)
void TradePdaApp::load() {
    std::vector<uint8_t> directory, backgrounds, slots, defs;
    if (!Assets_Pak().read(0, directory)) return;
    if (Assets_Pak().read(tableEntry(directory, 26), backgrounds))
        for (int i = 0; i < 2; ++i) bags_[i] = tableEntry(backgrounds, kBagTexture[i]);
    GameFs fs;
    if (!Assets_Pak().read(tableEntry(directory, 23), slots) || !fs.open(game_.dataDir) ||
        !fs.read("SS_Trade.bin", defs) || !sprites_.parse(defs) || sprites_.sprites().empty()) return;
    const int sheet = tableEntry(slots, sprites_.sprites()[0].sheetSlot + 1);
    sheet_ = Assets_Texture(sheet);
    if (!sheet_ || !Assets_TextureSize(sheet, &sheetW_, &sheetH_)) sheet_ = 0;
}

TradeManager::Offer& TradePdaApp::boxOffer() const { return game_.trade.offer(bag_, (uint32_t)box_.item); }

void TradePdaApp::openBag(TradeManager::Side side) {
    if (side == bag_ || box_.open) return;
    bag_ = side;
    if (side == TradeManager::kDealerOffers || !playersHeard_) bagSfx_ = 0x1E;
}

void TradePdaApp::click(int item) {
    if (box_.open || item < 0 || item >= TradeInventory::kSlots) return;
    cursor_ = item;
    TradeManager::Offer& o = game_.trade.offer(bag_, (uint32_t)item);
    if (!o.quantity) return;   // (the dealer's comment 0xF: nothing there)
    sfx(0x291);
    // cTradeApp::InitQuantity, cTradeQuantity::Launch: the box starts at the most there can be
    const bool selling = bag_ == TradeManager::kPlayerOffers;
    box_ = Box{};
    box_.open = true;
    box_.item = item;
    box_.most = (uint16_t)game_.trade.mostFor(game_, o);
    box_.value = (int16_t)box_.most;
    box_.price = o.price;
    box_.reference = game_.trade.referencePrice(o);
    if (!selling && (uint32_t)game_.money < box_.price) box_.refusal = kNoMoney;
    else if (!box_.most) box_.refusal = kNoneToTrade;
}

void TradePdaApp::step(int by) {
    if (!buttonsReady() || box_.refusal != kNone) return;
    box_.value = (int16_t)(box_.value + (by > 0 ? 1 : -1));
    const int limit = by > 0 ? box_.most : 0;
    if (by > 0 ? limit < box_.value : limit > box_.value) {
        sfx(0x239);
        box_.held = 0;
        box_.value = (int16_t)limit;
    } else
        sfx(0x19D);
}

void TradePdaApp::stepTen(int by) {
    if (!buttonsReady() || box_.refusal != kNone) return;
    box_.value = (int16_t)std::max(0, std::min(box_.value + by * 10, (int)box_.most));
    sfx(0x19D);
}

bool TradePdaApp::cursorShown() const { return Menu_FocusShown() && !game_.menuPad.pointerShown(game_); }

void TradePdaApp::confirm() {
    if (!buttonsReady()) return;
    if (box_.refusal != kNone) { sfx(0x1CD); return; }
    sfx(0x145);
    sfx(0x1C7);
    box_.closing = true;
}

void TradePdaApp::cancel() {
    if (!buttonsReady()) return;
    sfx(0x146);
    box_.value = 0;
    box_.closing = true;
}

void TradePdaApp::close() {
    const uint32_t quantity = (uint32_t)(int)box_.value;
    TradeManager::Offer& o = boxOffer();
    box_.open = false;
    if (game_.trade.transfer(game_, o, quantity)) leave();   // the goal is reached: cTradeApp::Exit
}

void TradePdaApp::onProcess() {
    if (bagSfx_ && --bagSfx_ == 1) sfx(0x27D);
    if (!box_.open) return;
    // cTradeQuantity::Process: + and - held repeat after five frames, then after one less each time, down to one
    ++box_.age;
    if (box_.held) {
        if (++box_.count > box_.delay) {
            box_.count = 0;
            const uint8_t delay = (uint8_t)(box_.delay - 1);
            box_.delay = delay & 0xFE ? delay : 1;
            step(box_.held);
        }
    } else {
        box_.delay = 5;
        box_.count = 0;
    }
    if (box_.closing) close();
}

void TradePdaApp::onInput(const pda::Touch& t) {
    if (!t.down) box_.held = 0;
    if (!t.pressed) return;
    if (box_.open) {
        const float x = t.x - kBoxX[bag_], y = t.y - kBoxY;
        if (inside(kPlus, x, y) || inside(kMinus, x, y)) {
            const int by = inside(kPlus, x, y) ? 1 : -1;
            if (!buttonsReady()) return;
            box_.held = by;
            step(by);
        } else if (inside(kConfirm, x, y)) confirm();
        else if (inside(kCancel, x, y)) cancel();
        return;
    }
    if (t.x >= kExitX - kExitSize / 2 && t.y >= kExitY - kExitSize / 2 && t.y < kExitY + kExitSize) { leave(); return; }
    const TradeManager::Side side = t.x < 512.f ? TradeManager::kPlayerOffers : TradeManager::kDealerOffers;
    if (side != bag_) { openBag(side); return; }
    const int x = (int)t.x - kBagX[side] + 0x24, y = (int)t.y - kBagY + 0x28;   // (the buttons are up and to the left)
    if (x < 0 || y < 0 || x >= kColumns * kCellW || y >= kRows * kCellH) return;
    click(y / kCellH * kColumns + x / kCellW);
}

bool TradePdaApp::key(int k) {
    const bool enter = k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_KP_ENTER || k == SDL_SCANCODE_SPACE;
    const bool back = k == SDL_SCANCODE_ESCAPE || k == SDL_SCANCODE_BACKSPACE;
    const bool up = k == SDL_SCANCODE_UP || k == SDL_SCANCODE_W, down = k == SDL_SCANCODE_DOWN || k == SDL_SCANCODE_S;
    const bool left = k == SDL_SCANCODE_LEFT || k == SDL_SCANCODE_A, right = k == SDL_SCANCODE_RIGHT || k == SDL_SCANCODE_D;
    if (box_.open) {
        if (enter) confirm();
        else if (back) cancel();
        else if (up || right) step(1);
        else if (down || left) step(-1);
        else if (k == SDL_SCANCODE_E || k == SDL_SCANCODE_PAGEUP) stepTen(1);
        else if (k == SDL_SCANCODE_Q || k == SDL_SCANCODE_PAGEDOWN) stepTen(-1);
        return true;
    }
    const TradeManager::Side other = bag_ == TradeManager::kPlayerOffers ? TradeManager::kDealerOffers
                                                                         : TradeManager::kPlayerOffers;
    if (back) leave();
    else if (enter) click(cursor_);
    else if (k == SDL_SCANCODE_TAB || k == SDL_SCANCODE_Q || k == SDL_SCANCODE_E) openBag(other);
    else if (up && cursor_ >= kColumns) cursor_ -= kColumns;
    else if (down && cursor_ + kColumns < TradeInventory::kSlots) cursor_ += kColumns;
    else if (left && cursor_ % kColumns) --cursor_;
    else if (right && !(cursor_ % kColumns)) ++cursor_;
    else if (left && bag_ == TradeManager::kDealerOffers) { openBag(other); ++cursor_; }
    else if (right && bag_ == TradeManager::kPlayerOffers) { openBag(other); --cursor_; }
    else return false;
    return true;
}

void TradePdaApp::sprite(int index, float x, float y, float scale, float alpha) const {
    if (!sheet_ || index < 0 || index >= (int)sprites_.sprites().size()) return;
    const SpriteDef& d = sprites_.sprites()[index];
    const float w = d.w + 1.f, h = d.h + 1.f, x0 = x - d.offX * scale, y0 = y - d.offY * scale;
    const float u0 = d.x / (float)sheetW_, v0 = d.y / (float)sheetH_;
    const float u1 = (d.x + w) / sheetW_, v1 = (d.y + h) / sheetH_;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, sheet_);
    glColor4f(1, 1, 1, alpha);
    glBegin(GL_QUADS);
    glTexCoord2f(u0, v0); glVertex2f(x0, y0);
    glTexCoord2f(u1, v0); glVertex2f(x0 + w * scale, y0);
    glTexCoord2f(u1, v1); glVertex2f(x0 + w * scale, y0 + h * scale);
    glTexCoord2f(u0, v1); glVertex2f(x0, y0 + h * scale);
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

void TradePdaApp::background(int index, float x, float w) const {   // cBaseTradeApp::RenderBg: 0x400 high
    const unsigned texture = bags_[index] && bags_[index] != 0xFFFF ? Assets_Texture(bags_[index]) : 0;
    if (!texture) return;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, texture);
    glColor4f(1, 1, 1, 1);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(x, (float)kBagTop);
    glTexCoord2f(1, 0); glVertex2f(x + w, (float)kBagTop);
    glTexCoord2f(1, 1); glVertex2f(x + w, (float)kBagTop + 0x400);
    glTexCoord2f(0, 1); glVertex2f(x, (float)kBagTop + 0x400);
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

void TradePdaApp::onRender(int, int) const {
    for (int side = 0; side < 2; ++side) {
        const bool open = side == bag_;
        background(side, side ? 0x200 : 0.f, 0x200);
        // (the headings: PDAText 0x174 over what he can sell, 0x173 over what he can buy)
        text(side ? 0x200 + 0x1E : 0x1E, 0x9D - 0x40, 1.4f, open ? kWhite : kGrey,
             game_.pdaText((uint16_t)(0x52F + (side ? 0x173 : 0x174))));
        for (int i = 0; i < TradeInventory::kSlots; ++i) {
            if (box_.open && open) break;   // the box is over the bag
            const TradeManager::Offer& o = game_.trade.offer((TradeManager::Side)side, (uint32_t)i);
            const TradeItem& item = game_.trade.item(o);
            const float x = (float)(kBagX[side] + i % kColumns * kCellW), y = (float)(kBagY + i / kColumns * kCellH);
            const float alpha = !o.quantity ? 0.3f : open ? 1.f : 0.6f;
            if (open && i == cursor_ && cursorShown()) Hud_Rect(x - 0x24, y - 0x28, kCellW - 8.f, kCellH - 8.f, 0xFFFFFF30u);
            sprite(item.sprite, x - 0x24 + 0x20, y - 0x28 + 0x1E, 1.f, alpha);
            text(x, y - 0x1C, 1.2f, o.quantity ? kWhite : kGrey, game_.mainText(item.nameId));
            if (!o.quantity) continue;
            text(x - 0x24 + 0x37, y - 0x28 + 0x1E + 0x40, 1.4f, kWhite, Hud_Utf8To16(std::to_string(o.quantity)));
            // cTradeApp::SetProfitLoss: up or down against what he paid
            if (side == TradeManager::kPlayerOffers && o.slot && o.slot->quantity && o.slot->price != o.price)
                sprite(o.slot->price > o.price ? 0xA : 0xB, x + 0x82 - 0x24, y - 0x28 + 0x35, 1.f, alpha);
        }
    }
    text(0x1C, 0x2CC - 0x10, 1.5f, kWhite, format(game_.mainText(0x100), {(uint32_t)game_.money}));
    const TradeInventory& bag = game_.trade.player();
    text(512.f, 0x2CC - 0x10, 1.5f, kWhite,
         Hud_Utf8To16(std::to_string(bag.currStorage()) + "/" + std::to_string(bag.maxStorage())), true);
    sprite(kExitSprite, kExitX, kExitY, 1.f);
    if (box_.open) renderBox();
}

void TradePdaApp::renderBox() const {   // cTradeQuantity::Launch's texts and its buttons
    const TradeManager::Offer& o = boxOffer();
    const TradeItem& item = game_.trade.item(o);
    const bool selling = bag_ == TradeManager::kPlayerOffers;
    const float x = (float)kBoxX[bag_], y = (float)kBoxY;
    auto pdaText = [this](int index) { return game_.pdaText((uint16_t)(0x52F + index)); };
    auto right = [&](float at, uint32_t c, const std::u16string& s) {   // (150 wide from 200, to the right)
        text(x + 350 - Hud_TextWidth(ascii(s), 1.f), at, 1.f, c, s);
    };
    auto dollars = [&](uint32_t n) { return format(pdaText(0), {n}); };
    Hud_Rect(x + 80, y + 90, 300, 410, 0x101418E8u);
    sprite(item.sprite, x + 0x5C, y + 0x75, 1.f);
    text(x + 200, y + 100, 1.4f, kWhite, game_.mainText(item.nameId), true);
    const int tier = item.tier == 2 ? 2 : item.tier == 1 ? 1 : 0;
    text(x + 101, y + 210, 1.f, kWhite, game_.mainText(0x454 + tier));
    text(x + 101, y + 230, 1.f, kWhite, game_.mainText(0x4A3 + tier));
    text(x + 158, y + 187, 1.f, kWhite, pdaText(selling ? 0x174 : 0x173));
    // what the price is measured against, the price and the difference (0x17E: "-$"): good for the player or bad
    const int difference = (int)(selling ? box_.price - box_.reference : box_.reference - box_.price);
    const uint32_t colour = difference < 0 ? kBad : kGood;
    text(x + 101, y + 280, 1.f, kWhite, pdaText(selling ? 0x175 : 0x176));
    right(y + 280, kWhite, dollars(box_.reference));
    text(x + 101, y + 300, 1.f, kWhite, pdaText(selling ? 0x177 : 0x178));
    right(y + 300, kWhite, dollars(box_.price));
    text(x + 101, y + 320, 1.f, kWhite, pdaText(selling ? 0x179 : 0x17A));
    right(y + 320, colour, format(pdaText(difference < 0 ? 0x17E : 0), {(uint32_t)std::abs(difference)}));
    text(x + 246, y + 181 - 16, 1.8f, kWhite, Hud_Utf8To16(std::to_string(box_.value)), true);
    // cTradeQuantity::UpdateCostDisplay, cTradeQuantity::UpdateProfitLoss
    const uint32_t n = (uint32_t)(int)box_.value;
    text(x + 101, y + 390, 1.f, kWhite, format(pdaText(n == 1 ? 0x185 : 0x17D), {n, box_.price, n * box_.price}));
    const int line = selling ? difference < 0 ? 0x6AB : 0x6AA : difference < 0 ? 0x6AF : 0x6AE;
    text(x + 101, y + 414, 1.f, colour, format(game_.pdaText((uint16_t)line), {(uint32_t)std::abs(difference) * n}));
    const float alpha = box_.refusal != kNone ? 0.4f : 1.f;
    for (const Button* b : {&kPlus, &kMinus, &kConfirm, &kCancel})
        sprite(b->sprite, x + b->x + b->dx, y + b->y + b->dy, b->scale, b == &kCancel ? 1.f : alpha);
    text(x + 135, y + 460, 1.f, kWhite, pdaText(0x182));
    text(x + 274, y + 460, 1.f, kWhite, pdaText(0x183));
}
