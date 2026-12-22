// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The PDA's emails (PDAImpl's and SaveGameImpl's emails, Gui::cEmailManager), kept in the save's script section, and
// the new mail icon beside the radar (Gui::cTaskBar's email alert). Game::emails; Gui::cEmailApp reads them
// (script/emailapp.h). Senders are global text ids; subjects and bodies are ids from 0x52F up in e_email.gxt and in the
// sender's own e_em*.gxt.
#pragma once
#include <cstdint>
#include <functional>

class Game;
class SaveGame;

struct Email {   // sEmailData
    enum Flags : uint8_t { kUnread = 1, kHighPriority = 2, kKeep = 4, kDeleted = 8, kContact = 0x10 };
    uint16_t sender, subject, body;
    uint8_t hours;   // left until it goes by itself (not with kKeep)
    uint8_t flags;
};

class Emails {
public:
    static constexpr int kMost = 78, kMostDelayed = 3;
    explicit Emails(SaveGame& save) : save_(save) {}

    // For scripts
    bool send(uint32_t sender, uint32_t subject, uint32_t body, uint32_t hours, bool keep, bool highPriority,
              bool contact);                                              // PDAImpl::SendEmail
    bool sendDelayed(uint32_t minutes, uint32_t sender, uint32_t subject, uint32_t body, uint32_t hours, bool keep,
                     bool highPriority, bool contact);                    // PDAImpl::SendDelayedEmail
    bool hasBeenSent(uint32_t subject) const { return find(subject) >= 0; }   // PDAImpl::HasEmailBeenSent
    bool hasBeenRead(uint32_t subject) const;                             // PDAImpl::HasEmailBeenRead
    bool remove(uint32_t sender, uint32_t subject, uint32_t body);        // PDAImpl::RemoveEmail
    void setReadCallback(std::function<void()> f) { read_ = std::move(f); }   // PDAImpl::SetEmailReadCallback
    bool unreadHighPriority() const { return high_; }                     // PDAImpl::IsUnreadHighPriorityEmail

    int count() const;                                  // SaveGameImpl::NumEmails (the newest is the last)
    Email& email(int i) const;                          // SaveGameImpl::EmailData
    int find(uint32_t subject) const;                   // SaveGameImpl::FindEmailBySubject
    void markRead(int i);                               // the app shows it
    void toggleDeleted(int i, bool restore);

    void newGame();                                     // cEmailManager::GenerateRandomList
    void processEndOfHour();                            // cEmailManager::ProcessEndOfHour
    void process(uint32_t time);                        // each frame: the mails that wait, the icon and its sound

    void setAlert(int change);                          // cTaskBar::SetEmailAlert (0: count them again)
    int unread() const { return unread_; }
    bool iconVisible() const { return icon_ && visible_; }
    int iconSprite() const { return high_ ? 0x63 : 0x62; }   // in SS_AlwaysLoaded

private:
    void add(uint32_t sender, uint32_t subject, uint32_t body, uint32_t hours, bool keep, bool high, bool contact);
    void erase(int i);
    void setHighPriority(bool on);
    int delayedCount() const;
    void deliver(int i);                                // a delayed mail arrives
    void junkMail();                                    // cEmailManager::JunkMailSender
    void setFlashing(bool on) { if (on != flashing_) { flashing_ = on; flash_ = 0; } }

    SaveGame& save_;
    std::function<void()> read_;
    uint8_t junkHours_ = 0x30;      // cEmailManager +0
    uint8_t lastMinute_ = 0;        // +0x48
    // cTaskBar's alert
    uint8_t unread_ = 0;            // +0x153E
    bool high_ = false;             // +0x154A
    bool icon_ = false, sound_ = false;   // the button's sprite, +0x1548
    int8_t repeats_ = 0;            // +0x154E
    uint8_t tick_ = 0;              // +0x154D
    uint32_t frames_ = 0;           // +0xFD4
    bool visible_ = true, flashing_ = false;   // the sprite's +0x18, +0x19
    uint8_t flash_ = 0, speed_ = 2; // +0x1B, +0x1A
};
