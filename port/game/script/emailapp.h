// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// Gui::cEmailApp, the PDA's email app: the mails, the newest first, and the one that is open.
//
//   mouse     a mail opens it; the two buttons below are the filter and delete (restore, among the deleted ones)
//   keyboard, pad   up / down choose a mail or scroll the open one, Enter opens, left / right change the filter, Delete
//             or E deletes or restores, Escape goes back; the pad has the original's bar for the two buttons (menupad.h)
#pragma once
#include "gfx/spriteset.h"
#include "pda.h"
#include "script/emails.h"
#include "text/gxt.h"
#include <cstdint>
#include <string>
#include <vector>

class EmailPdaApp : public pda::PdaApp {
public:
    enum Filter { kInbox, kDeletedMails, kImportant, kFilters };   // eFilterType's first three
    struct Line { std::u16string text; int sprite = -1; float x = 0; };

    EmailPdaApp(int id, Game& game);
    ~EmailPdaApp() override;
    EmailPdaApp(const EmailPdaApp&) = delete;
    EmailPdaApp& operator=(const EmailPdaApp&) = delete;
    void onInput(const pda::Touch& t) override;
    void onRender(int w, int h) const override;
    bool key(int scancode);   // true when the app took the key

    const std::vector<int>& list() const { return list_; }   // Emails::email's indices, as they are listed
    int selected() const { return selected_; }
    int openMail() const { return open_; }                   // the open one's index, -1: the list is shown
    bool asking() const { return asking_; }
    const std::vector<Line>& body() const { return body_; }
    int filter() const { return filter_; }
    void scroll(int rows);                                   // PC extra: the wheel and a finger
    void setFilter(int filter);                              // cEmailApp::InitialiseEmails
    void openSelected();
    void deleteOrRestore();                                  // asks first

    // cEmailApp::FormatEmailBody: the lines a mail's text makes, by the width of what is on one
    static std::vector<Line> wrap(const std::u16string& text, float (*width)(const std::u16string&),
                                  const std::vector<SpriteDef>& sprites);

private:
    std::u16string emailText(int index) const;               // EmailText (e_email.gxt)
    std::u16string heading(const Email& e) const;            // cEmailApp::GenerateEmailFromSubjectText
    std::u16string bodyText(const Email& e);
    void answer(bool yes);
    void loadSheet();
    void sprite(int index, float x, float y) const;

    Game& game_;
    std::vector<int> list_;
    int filter_ = kInbox, selected_ = 0, top_ = 0, open_ = -1, scroll_ = 0;
    bool asking_ = false;
    pda::MenuFinger finger_;
    std::vector<Line> body_;
    GxtFile texts_;
    SpriteSet sprites_;   // SS_Email
    unsigned sheet_ = 0;
    int sheetW_ = 0, sheetH_ = 0;
};
