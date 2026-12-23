// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "script/emailapp.h"
#include "game.h"
#include "hud.h"
#include "script/menupad.h"
#include "os/datafile.h"
#include "os/gamefs.h"
#include "sound.h"
#include <SDL.h>
#include <algorithm>
#include <cstdlib>
#include <glad/gl.h>
#include <stb_image.h>

namespace {
// The app's own space is 480 wide (cEmailApp's constructor places its list boxes in it)
constexpr float kUnit = 1024.f / 480.f;
constexpr int kListY = 0x22, kRowH = 44, kRows = 6;                  // the list
constexpr int kBodyX = 0x32, kBodyY = 0x78, kLineH = 16, kLines = 11;   // the open mail
constexpr float kButtonY = 316.f, kFilterX = 0xC4, kDeleteX = 0x104, kButton = 24.f;
constexpr uint32_t kWhite = 0xFFFFFFFFu, kDim = 0xB0C0D0FFu;
constexpr uint16_t kFilterNames[EmailPdaApp::kFilters] = {0xEB, 0xEC, 0xED};   // (the names in the filters' table)

std::string plain(const std::u16string& s) {   // (to measure it: no colour codes)
    std::string out;
    for (char16_t c : s) if (c >= 0x20 && c < 0xFE00) out += c < 0x80 ? (char)c : 'n';
    return out;
}
float textWidth(const std::u16string& s) { return Hud_TextWidth(plain(s), 1.f); }

std::u16string trimmed(const GxtFile& f, int i) {
    return i >= 0 && i < (int)f.count() ? f.get(i).substr(0, f.get(i).find(u'\0')) : std::u16string();
}

std::u16string lower(std::u16string s) {
    for (char16_t& c : s) if (c >= u'A' && c <= u'Z') c = (char16_t)(c + 32);
    return s;
}

std::u16string format(const std::u16string& s, std::initializer_list<std::u16string> strings) {
    std::u16string out;
    size_t next = 0;
    for (char16_t c : s) {
        if (c != 0xFEFF) { out += c; continue; }
        if (next < strings.size()) out += strings.begin()[next++];
    }
    return out;
}

const char* bodyFile(int sender) {   // cEmailApp::LoadEmailBodyText (null: the subjects' own file)
    if ((uint32_t)(sender - 3) <= 0x35) return sender > 0x1D ? "emjunk2" : "emjunk";
    if ((uint32_t)(sender - 0x3F7) <= 0x4F) return "em_dea";
    switch (sender) {
    case 0x3A3: return "emken";
    case 0x3A4: return "emkor";
    case 0x3A5: return "emchan";
    case 0x3A6: return "emzhou";
    case 0x3A7: return "emhest";
    case 0x3A9: return "emmob";
    case 0x3AB: return "embike";
    case 0x3ED: return "emxin";
    default: return nullptr;
    }
}
}

EmailPdaApp::EmailPdaApp(int id, Game& game) : pda::PdaApp(id), game_(game) {
    texts_.load(game_.dataDir + "/e_email.gxt");
    loadSheet();
    setFilter(kInbox);
}

EmailPdaApp::~EmailPdaApp() { if (sheet_) glDeleteTextures(1, &sheet_); }

void EmailPdaApp::loadSheet() {
    GameFs fs;
    std::vector<uint8_t> defs, png;
    if (!fs.open(game_.dataDir) || !fs.read("SS_Email.bin", defs) || !sprites_.parse(defs) ||
        !Data_ReadAll(game_.dataDir + "/ss_email.png", png)) return;
    int channels;
    unsigned char* pixels = stbi_load_from_memory(png.data(), (int)png.size(), &sheetW_, &sheetH_, &channels, 4);
    if (!pixels) return;
    glGenTextures(1, &sheet_);
    glBindTexture(GL_TEXTURE_2D, sheet_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, sheetW_, sheetH_, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    stbi_image_free(pixels);
}

std::u16string EmailPdaApp::emailText(int index) const { return trimmed(texts_, index); }

std::u16string EmailPdaApp::heading(const Email& e) const {
    return emailText(0x94) + u" " + game_.mainText(e.sender) + u"\n" + emailText(0x95) + u" " +
           emailText(e.subject - 0x52F).substr(0, 0x3F);
}

// Not ported: a filter for each sender, and the fades between the list and a mail (cEmailApp::TransitionEmailContentsOff)
void EmailPdaApp::setFilter(int filter) {
    filter_ = filter;
    list_.clear();
    for (int i = game_.emails.count() - 1; i >= 0; --i) {
        const uint8_t flags = game_.emails.email(i).flags;
        const bool shown = !(flags & Email::kDeleted) ? filter == kInbox : filter == kDeletedMails;
        if (shown || (filter == kImportant && (flags & 0xA) == 2)) list_.push_back(i);
    }
    selected_ = top_ = 0;
    open_ = -1;
}

// Not ported: the mails' links to a contact (cEmailApp::AddContactHyperLink: the app's way to the map)
// Not ported: to another of the PDA's apps (cEmailApp::HyperLink_OnClick)
// Not ported: to the turf map (cEmailApp::AddTurfMapHyperLink)
// Not ported: to a dealer on the map (cEmailApp::DealerTipHyperLink_OnClick)
// Not ported: to the second half's unlocking (cEmailApp::AddUnlockSecondHalfLink)
// Not ported: Ammu-Nation's offers and deliveries in its mails (cEmailApp::AddDynamicAmmozoneInfo_Purchase)
// Not ported: the daily trade report (cEmailApp::SetupTradeEmail)
void EmailPdaApp::openSelected() {   // cEmailApp::EmailList_ClickAction
    if (selected_ >= (int)list_.size()) return;
    open_ = list_[selected_];
    scroll_ = 0;
    body_ = wrap(bodyText(game_.emails.email(open_)), textWidth, sprites_.sprites());
    const Email& e = game_.emails.email(open_);
    if (e.sender == 0x3F9 && e.subject == 0x5CD) {   // the dealer's name under his tip
        body_.push_back({u" "});
        body_.push_back({game_.mainText(e.sender)});
    }
    for (int i = 0; i < 3; ++i) body_.push_back({u" "});
    game_.emails.markRead(open_);
}

// The third mission's tip-off is about coke (0x452) in Meadows Park (0x9C), the tip
// cEmailApp::FormatDealerTipEmails makes for it.
// Not ported: any other dealer's tip (SaveGameImpl::GetDealerTip: the stock market's, which the port does not have)
std::u16string EmailPdaApp::bodyText(const Email& e) {
    const char* file = bodyFile(e.sender);
    static GxtFile own;   // (EmailBodyText: sender 0x3A2's are in the file the mail read before it used)
    if (file) own.load(game_.dataDir + "/e_" + file + ".gxt");
    const std::u16string text = trimmed(file || e.sender == 0x3A2 ? own : texts_, e.body - 0x52F);
    if (e.sender != 0x3F9 || e.subject != 0x5CD || e.body != 0x56B) return text;
    if (game_.mission && game_.mission->id() == 0x3B3) game_.trade.setActivePdaTutorial(0xC);
    return format(text, {lower(game_.mainText(TradeManager::kCoke)), game_.mainText(0x9C)});
}

std::vector<EmailPdaApp::Line> EmailPdaApp::wrap(const std::u16string& s, float (*width)(const std::u16string&),
                                                 const std::vector<SpriteDef>& sprites) {
    std::vector<Line> out;
    std::u16string line;
    size_t space = 0;   // where the line may break
    auto at = [&s](size_t i) { return i < s.size() ? s[i] : u'\0'; };
    for (size_t i = 0; i < s.size(); ++i) {
        const char16_t c = s[i];
        if (c & 0x4000 || c == 0x20) space = line.size();
        if (c == 0xA) {
            out.push_back({line.empty() ? u" " : line});
            line.clear();
            if (at(i + 1) == 0x20) ++i;
        } else if (c == 0x803C) {   // cEmailApp::FormatEmailBody_SpriteTag: <picture,L C or R,palette>
            std::string tag;
            for (++i; i < s.size() && s[i] != 0x803E; ++i) tag += (char)(s[i] & 0x7F);
            const size_t comma = tag.find(',');
            const std::string name = tag.substr(0, comma);
            const char side = comma != std::string::npos && comma + 1 < tag.size() ? tag[comma + 1] : 'L';
            const int picture = name == "pda_embadger" ? 0xB : name == "pda_emammozone" ? 0xA
                              : name == "pda_emtradestats" ? 0xD : name == "pda_erockstar" ? 0xC : -1;
            if (picture < 0) continue;
            const float w = picture < (int)sprites.size() ? sprites[picture].w : 0.f;
            out.push_back({u" "});
            out.push_back({u" ", picture, side == 'L' ? -20.f : side == 'R' ? 0x17C - w
                                        : side == 'C' ? 0xBE - (float)((int)w >> 1) : 0.f});
            out.push_back({u" "});
        } else if ((int)width(line) >= 0x17D && !line.empty()) {
            // the last break, which may be an earlier line's (none, or past this line's end: the line ends here, where
            // the original would go round for ever, or lose letters)
            const size_t cut = space && space <= line.size() ? space : line.size();
            i = i - line.size() + cut;
            if (at(i) != 0x20) --i;
            line.resize(cut);
            out.push_back({line});
            line.clear();
        } else
            line += c;
    }
    return out;   // (what has no line end after it is not shown)
}

void EmailPdaApp::deleteOrRestore() {   // cEmailApp::DeleteOrRestore_OnClick
    if (asking_ || list_.empty()) return;
    TheSound().playHud(0x145, 0x7F);
    asking_ = true;
}

void EmailPdaApp::answer(bool yes) {   // cEmailApp::MessageBox_DeleteEmailCallback
    asking_ = false;
    if (!yes || selected_ >= (int)list_.size()) return;
    game_.emails.toggleDeleted(list_[selected_], filter_ == kDeletedMails);
    const int row = selected_, top = top_;
    setFilter(filter_);   // the list without it: the next one is chosen, or the last
    selected_ = std::max(0, std::min(row, (int)list_.size() - 1));
    top_ = std::min(top, selected_);
}

bool EmailPdaApp::key(int k) {
    const bool enter = k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_KP_ENTER || k == SDL_SCANCODE_SPACE;
    const bool back = k == SDL_SCANCODE_ESCAPE || k == SDL_SCANCODE_BACKSPACE;
    const int dy = k == SDL_SCANCODE_UP || k == SDL_SCANCODE_W ? -1 : k == SDL_SCANCODE_DOWN || k == SDL_SCANCODE_S ? 1 : 0;
    if (asking_) {
        if (enter || back) answer(enter);
        return true;
    }
    if (k == SDL_SCANCODE_DELETE || k == SDL_SCANCODE_E) { deleteOrRestore(); return true; }
    if (open_ >= 0) {
        if (back) { open_ = -1; return true; }
        if (dy) scroll_ = std::max(0, std::min(scroll_ + dy, (int)body_.size() - kLines));
        return dy || enter;
    }
    if (enter) { openSelected(); return true; }
    if (dy) {
        selected_ = std::max(0, std::min(selected_ + dy, (int)list_.size() - 1));
        top_ = std::max(std::min(top_, selected_), selected_ - kRows + 1);
        return true;
    }
    if (k == SDL_SCANCODE_LEFT || k == SDL_SCANCODE_A) { setFilter((filter_ + kFilters - 1) % kFilters); return true; }
    if (k == SDL_SCANCODE_RIGHT || k == SDL_SCANCODE_D) { setFilter((filter_ + 1) % kFilters); return true; }
    return false;
}

void EmailPdaApp::scroll(int rows) {
    if (asking_) return;
    if (open_ >= 0) { scroll_ = std::max(0, std::min(scroll_ + rows, (int)body_.size() - kLines)); return; }
    top_ = std::max(0, std::min(top_ + rows, (int)list_.size() - kRows));
    selected_ = std::max(top_, std::min(selected_, top_ + kRows - 1));
}

void EmailPdaApp::onInput(const pda::Touch& touch) {
    int rows;
    const bool press = finger_.process(touch, (open_ >= 0 ? kLineH : kRowH) * kUnit, rows);
    if (rows) scroll(rows);
    if (!press) return;
    const pda::MenuFinger& t = finger_;
    const float x = t.x / kUnit, y = t.y / kUnit;
    if (asking_) {
        if (y >= 180 && y < 215 && x >= 140 && x < 340) answer(x < 240);
        return;
    }
    if (y >= kButtonY - kButton) {
        if (std::abs(x - kFilterX) < kButton) setFilter((filter_ + 1) % kFilters);
        else if (std::abs(x - kDeleteX) < kButton) deleteOrRestore();
        return;
    }
    if (open_ >= 0) {   // the lower half scrolls on, the upper half back
        key(y > kBodyY + kLines * kLineH / 2 ? SDL_SCANCODE_DOWN : SDL_SCANCODE_UP);
        return;
    }
    const int row = (int)(y - kListY) / kRowH;
    if (y < kListY || row >= kRows || top_ + row >= (int)list_.size()) return;
    selected_ = top_ + row;
    openSelected();
}

void EmailPdaApp::sprite(int index, float x, float y) const {   // (the PNG is twice the sheet's own size)
    if (!sheet_ || index < 0 || index >= (int)sprites_.sprites().size()) return;
    const SpriteDef& d = sprites_.sprites()[index];
    const float w = d.w + 1.f, h = d.h + 1.f;
    const float x0 = (x - d.offX) * kUnit, y0 = (y - d.offY) * kUnit, x1 = x0 + w * kUnit, y1 = y0 + h * kUnit;
    const float u0 = d.x * 2.f / sheetW_, v0 = d.y * 2.f / sheetH_, u1 = (d.x + w) * 2.f / sheetW_, v1 = (d.y + h) * 2.f / sheetH_;
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, sheet_);
    glColor4f(1, 1, 1, 1);
    glBegin(GL_QUADS);
    glTexCoord2f(u0, v0); glVertex2f(x0, y0);
    glTexCoord2f(u1, v0); glVertex2f(x1, y0);
    glTexCoord2f(u1, v1); glVertex2f(x1, y1);
    glTexCoord2f(u0, v1); glVertex2f(x0, y1);
    glEnd();
    glDisable(GL_TEXTURE_2D);
}

void EmailPdaApp::onRender(int, int) const {
    auto text = [](float x, float y, uint32_t colour, const std::u16string& s, float scale) {
        const size_t line = s.find(u'\n');
        Hud_Text16(x * kUnit, y * kUnit, scale, colour, s.substr(0, line));
        if (line != std::u16string::npos) Hud_Text16(x * kUnit, (y + kLineH) * kUnit, scale, colour, s.substr(line + 1));
    };
    if (open_ >= 0 && open_ < game_.emails.count()) {
        text(kBodyX, 0x32, kWhite, heading(game_.emails.email(open_)), 1.8f);
        for (int i = scroll_; i < (int)body_.size() && i < scroll_ + kLines; ++i) {
            const float y = (float)(kBodyY + (i - scroll_) * kLineH);
            if (body_[i].sprite >= 0) sprite(body_[i].sprite, kBodyX + body_[i].x, y - 20.f);
            text(kBodyX, y, kWhite, body_[i].text, kUnit);
        }
    } else {
        for (int i = top_; i < (int)list_.size() && i < top_ + kRows; ++i) {
            const Email& e = game_.emails.email(list_[i]);
            const float y = (float)(kListY + (i - top_) * kRowH);
            if (i == selected_ && Menu_FocusShown()) Hud_Rect(8 * kUnit, (y + 1) * kUnit, 464 * kUnit, (kRowH - 2) * kUnit, 0xFFFFFF30u);
            const bool unread = e.flags & Email::kUnread;
            sprite(e.flags & Email::kHighPriority ? unread ? 5 : 9 : unread ? 6 : 15, 0x15, y + 0xC);
            text(0x3D, y + 6, unread ? kWhite : kDim, heading(e), 1.6f);
        }
        if (list_.empty()) text(0x3D, kListY + 20.f, kWhite, emailText(0x9B), 1.6f);
    }
    text(0x14, kButtonY - 6, kDim, game_.mainText(kFilterNames[filter_]), 1.4f);
    if (const PadWidgetBar& bar = game_.menuPad.bar(); bar.open())
        Hud_Rect(((bar.index() ? kDeleteX : kFilterX) - kButton) * kUnit, (kButtonY - kButton) * kUnit, 2 * kButton * kUnit,
                 2 * kButton * kUnit, 0xF2C23060u);
    sprite(1, kFilterX, kButtonY);
    sprite(filter_ == kDeletedMails ? 0x10 : 0, kDeleteX, kButtonY);
    if (!asking_) return;
    const int question = filter_ == kDeletedMails ? 0x99 : 0x97;   // cPda::ShowMessageBox
    Hud_Rect(60 * kUnit, 110 * kUnit, 360 * kUnit, 110 * kUnit, 0x101418F4u);
    text(76, 120, kWhite, emailText(question), 1.8f);
    text(76, 150, kWhite, emailText(question + 1), 1.2f);
    text(170, 190, kWhite, game_.mainText(0xDD), 1.8f);
    text(280, 190, kWhite, game_.mainText(0xDE), 1.8f);
    const std::string keys = Menu_Tip("Enter / Esc", "{A} / {B}", "");
    text(200, 172, kDim, Hud_Utf8To16(keys), 1.f);
}
