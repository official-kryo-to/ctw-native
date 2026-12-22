// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "script/emails.h"
#include "random.h"
#include "savegame.h"
#include "sound.h"
#include <cstring>
#include <utility>

// The script section: the mails from +0x68 (their number +0x79D), those that wait from +0x2D8, ten bytes each: a mail
// and its minutes (their number +0x79E)
namespace {
constexpr int kEmails = 0x68, kCount = 0x79D, kDelayed = 0x2D8, kDelayedCount = 0x79E, kDelayedSize = 10;
constexpr int kJunkNext = 0xC3, kJunkOrder = 0xC4, kJunkMails = 48;   // the code section: the spam's shuffled order
constexpr uint16_t kFirstDealer = 0x3F7, kDealers = 0x50;
static_assert(sizeof(Email) == 8, "a mail in the save");
}

int Emails::count() const { return save_.scriptSection()[kCount]; }
int Emails::delayedCount() const { return save_.scriptSection()[kDelayedCount]; }
Email& Emails::email(int i) const { return *reinterpret_cast<Email*>(save_.scriptSection() + kEmails + i * 8); }

int Emails::find(uint32_t subject) const {
    for (int i = 0; i < count(); ++i)
        if (email(i).subject == subject) return i;
    return -1;
}

void Emails::add(uint32_t sender, uint32_t subject, uint32_t body, uint32_t hours, bool keep, bool high, bool contact) {
    if (count() >= kMost) erase(0);   // (the original writes on into the mails that wait)
    email(count()) = {(uint16_t)sender, (uint16_t)subject, (uint16_t)body, (uint8_t)hours,
                      (uint8_t)(Email::kUnread | (high ? Email::kHighPriority : 0) | (keep ? Email::kKeep : 0) |
                                (contact ? Email::kContact : 0))};
    ++save_.scriptSection()[kCount];
}

void Emails::erase(int i) {   // SaveGameImpl::RemoveEmailData(int)
    for (; i < count() - 1; ++i) email(i) = email(i + 1);
    --save_.scriptSection()[kCount];
}

// Not ported: the help that points at a high priority mail (cContextHelp::DisplayEmailReceived: ContextHelp's hints)
bool Emails::send(uint32_t sender, uint32_t subject, uint32_t body, uint32_t hours, bool keep, bool high, bool contact) {
    add(sender, subject, body, hours, keep, high, contact);
    setAlert(1);
    if (high) setHighPriority(true);
    return true;
}

bool Emails::hasBeenRead(uint32_t subject) const {
    const int i = find(subject);
    return i >= 0 && !(email(i).flags & Email::kUnread);
}

bool Emails::remove(uint32_t sender, uint32_t subject, uint32_t body) {   // SaveGameImpl::RemoveEmailData
    for (int i = 0; i < count(); ++i) {
        const Email& e = email(i);
        if (e.sender != sender || e.subject != subject || e.body != body) continue;
        if (e.flags & Email::kUnread) setAlert(-1);
        erase(i);
        return true;
    }
    return false;
}

bool Emails::sendDelayed(uint32_t minutes, uint32_t sender, uint32_t subject, uint32_t body, uint32_t hours, bool keep,
                         bool high, bool contact) {
    uint8_t* script = save_.scriptSection();
    if (delayedCount() >= kMostDelayed) {   // no room: the one due first comes now
        int first = 0;
        for (int i = 0; i < delayedCount(); ++i)
            if (script[kDelayed + first * kDelayedSize + 8] > script[kDelayed + i * kDelayedSize + 8]) first = i;
        deliver(first);
    }
    uint8_t* d = script + kDelayed + delayedCount() * kDelayedSize;   // SaveGameImpl::AddDelayedEmailData
    const Email e{(uint16_t)sender, (uint16_t)subject, (uint16_t)body, (uint8_t)hours,
                  (uint8_t)(Email::kUnread | (high ? Email::kHighPriority : 0) | (keep ? Email::kKeep : 0) |
                            (contact ? Email::kContact : 0))};
    std::memcpy(d, &e, 8);
    d[8] = (uint8_t)minutes;
    ++script[kDelayedCount];
    return true;
}

void Emails::deliver(int i) {
    uint8_t* script = save_.scriptSection();
    Email e;
    std::memcpy(&e, script + kDelayed + i * kDelayedSize, 8);
    if (e.flags & Email::kHighPriority) setHighPriority(true);
    add(e.sender, e.subject, e.body, e.hours, e.flags & Email::kKeep, e.flags & Email::kHighPriority,
        e.flags & Email::kContact);
    setAlert(1);
    for (; i < delayedCount() - 1; ++i)   // SaveGameImpl::RemoveDelayedEmailData
        std::memmove(script + kDelayed + i * kDelayedSize, script + kDelayed + (i + 1) * kDelayedSize, kDelayedSize);
    --script[kDelayedCount];
}

void Emails::markRead(int i) {   // cEmailApp::TransitionEmailContentsOn
    Email& e = email(i);
    if (!(e.flags & Email::kUnread)) return;
    setAlert(-1);
    e.flags &= 0xFE;
    if (e.flags & Email::kHighPriority) {
        bool another = false;
        for (int k = 0; k < count(); ++k) another |= (email(k).flags & 3) == 3;
        if (!another) setHighPriority(false);
    }
    if (read_) read_();   // cEmailManager::FireEmailReadCallback
}

void Emails::toggleDeleted(int i, bool restore) {   // cEmailApp::DeleteOrRestoreEmail
    email(i).flags = (uint8_t)((email(i).flags & 0xF7) | (restore ? 0 : Email::kDeleted));
}

void Emails::newGame() {
    uint8_t* code = save_.codeSection();
    uint8_t* order = code + kJunkOrder;
    for (int i = 0; i < kJunkMails; ++i) order[i] = (uint8_t)i;
    for (int n = 0x64; n; --n) {
        const uint8_t a = (uint8_t)(Rand16NonCritical(0x2F) + 1), b = (uint8_t)(Rand16NonCritical(0x2F) + 1);
        std::swap(order[a], order[b]);
    }
    code[kJunkNext] = 1;
}

void Emails::processEndOfHour() {
    for (int i = 0; i < count(); ++i) {
        while (i < count()) {
            Email& e = email(i);
            if (e.flags & Email::kKeep || (uint32_t)(e.sender - kFirstDealer) < kDealers) break;
            if (e.hours > 1) { --e.hours; break; }
            if (e.flags & Email::kUnread) setAlert(-1);
            erase(i);
        }
    }
    junkMail();
}

// Spam, two days after the last: never more than three, a read one making room. (cEmailManager +0x49, which stops it,
// is set by the replays and the email tutorial only.)
void Emails::junkMail() {
    if (junkHours_ && --junkHours_) return;
    int held = 0, readOne = -1;
    for (int i = 0; i < count(); ++i) {
        const Email& e = email(i);
        if (e.subject < 0x572 || e.subject > 0x5A1) continue;
        ++held;
        if (readOne < 0 && !(e.flags & Email::kUnread)) readOne = i;
    }
    if (held >= 3 && readOne >= 0) { erase(readOne); --held; }
    if (held > 2) return;
    uint8_t* code = save_.codeSection();
    const uint8_t next = code[kJunkNext];
    if (next > 0x2F) return;
    const uint32_t n = code[kJunkOrder + next];
    code[kJunkNext] = (uint8_t)(next + 1);
    setAlert(1);
    add(n + 5, n + 0x572, (n > 0x18 ? 0x516 : 0x538) + n, 0xA8, false, false, false);
    junkHours_ = 0x30;
}

void Emails::setHighPriority(bool on) {   // cTaskBar::SetEmailAlertHighPriority
    high_ = on;
    if (on) repeats_ = 4;
}

void Emails::setAlert(int change) {
    if (!change) { unread_ = 0; change = -1; }
    const int n = change + unread_;
    unread_ = (uint8_t)n;
    if (n < 0) {   // counted again
        unread_ = 0;
        bool high = false;
        for (int i = 0; i < count(); ++i) {
            const uint8_t flags = email(i).flags;
            if (!(flags & Email::kUnread)) continue;
            ++unread_;
            if (flags & Email::kHighPriority) { high = high_ = true; repeats_ = 4; }
        }
        if (!high) high_ = false;
    }
    if (!unread_) { icon_ = false; return; }
    if (!icon_) {
        icon_ = visible_ = sound_ = true;
        flashing_ = false;
        flash_ = 0;
        speed_ = 2;
        tick_ = 4;
    }
    if (change >= 1) {
        frames_ = 0;
        setFlashing(true);
        speed_ = 0x14;
    }
}

void Emails::process(uint32_t time) {
    // cEmailManager::ProcessDelayedEmails: the clock's minutes
    if (delayedCount()) {
        const uint32_t minute = (time & 0xFFF) * 60 >> 12;
        uint32_t passed = (minute < lastMinute_ ? minute + 60 : minute) - lastMinute_;
        if (passed > 1) passed = 0;
        for (int i = 0; i < delayedCount(); ++i) {
            uint8_t& left = save_.scriptSection()[kDelayed + i * kDelayedSize + 8];
            if (passed == left) deliver(i);
            else left = (uint8_t)(left - passed);
        }
        lastMinute_ = (uint8_t)minute;
    }
    if (!icon_) return;
    // cTaskBar::Process: once a little after the mail came, a high priority one four times more
    bool play = false;
    ++frames_;
    if (high_) {
        if (!flash_ && visible_ && ++tick_ >= 4) {
            tick_ = 0;
            sound_ = false;
            repeats_ = (int8_t)(repeats_ - 1);
            play = repeats_ >= 0;
        }
    } else if (sound_ && frames_ == 0xC) {
        sound_ = false;
        play = true;
    }
    if (play) TheSound().playHud(0x310, 0x7F);   // cAudioManager::PlayEmailSfx
    if (high_ || frames_ > speed_ * 25u) {
        setFlashing(true);
        frames_ = 0;
    } else if (frames_ > speed_ * 6u) {
        visible_ = true;
        setFlashing(false);
    }
    if (flashing_ && flash_++ > speed_) {   // cSprite::RefreshSprite
        flash_ = 0;
        visible_ = !visible_;
    }
}
