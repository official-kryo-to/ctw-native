// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The mission brief: HUDText's m_MissionBriefTree (cScriptTextTree), what the PDA's Brief page (BriefPdaApp) shows. The
// running mission's name on top, under it a branch for every main objective, and in those what the game has said since.
#pragma once
#include <cstdint>
#include <string>

// cTreeNode (its text, a cScriptText's string, is the node's own here)
struct BriefNode {
    std::u16string text;                   // +0
    BriefNode* next = nullptr;             // +8
    BriefNode* prev = nullptr;             // +0x10
    BriefNode* child = nullptr;            // +0x18
    BriefNode* parent = nullptr;           // +0x20
    bool open = false;                     // +0x28: the page shows what is in it
    uint8_t depth = 0;                     // +0x29
    bool help = false;                     // +0x2A
    // cTreeNode::GetNext: into the node (if it is open, or all are asked for), else past it
    BriefNode* getNext(bool all) const;
};

// cScriptTextTree
// Not ported: cScriptTextTree::CheckForMemory (the oldest objectives go when the original's text heap has no block of 400
// bytes left; the port's strings are not in such a heap, so they stay)
class BriefTree {
public:
    BriefTree() = default;
    ~BriefTree() { clear(); }
    BriefTree(const BriefTree&) = delete;
    BriefTree& operator=(const BriefTree&) = delete;
    BriefNode* head() const { return head_; }
    BriefNode* tail() const { return tail_; }
    void add(const std::u16string& text, bool removeDuplicates, bool help);
    void newBranch();                      // what is added next goes into the last one
    void closeBranch();                    // and out of it again
    void clear();
    bool sameAsLastItem(const std::u16string& text) const { return tail_ && tail_->text == text; }
    void remove(const std::u16string& text);   // the last one of its branch with that text
    int numItems() const;
    uint32_t revision() const { return revision_; }   // another after every change: the page is made again
private:
    void remove(BriefNode* node);
    static void free(BriefNode* first);    // it, those after it and all in them
    BriefNode* head_ = nullptr;            // +0
    BriefNode* tail_ = nullptr;            // +8
    bool newBranch_ = false;               // +0x10
    uint16_t closing_ = 0;                 // +0x12: the branches the next one is out of
    uint8_t depth_ = 0;                    // +0x14
    uint32_t revision_ = 1;
};

// HUDText's side of it
class MissionBrief {
public:
    const BriefTree& tree() const { return tree_; }
    std::u16string noMission;              // GlobalText(0x11E): the title when nothing has given one
    void clear() { tree_.clear(); }        // HUDText::ClearMissionBrief
    void setTitle(const std::u16string& text);              // HUDImpl::SetMissionBriefTitle
    void setPrimaryObjective(const std::u16string& text);   // from HUDText::SetPrimaryObjective
    // HUDText::AddHelpToBrief, and with help false the same lines of HUDText::DisplayObjective
    void say(const std::u16string& text, bool help);
    void result(const std::u16string& line, const std::u16string& reason);   // from HUDText::DisplayWinLose
    void remove(const std::u16string& text) { tree_.remove(text); }
private:
    BriefTree tree_;
    bool primary_ = false;                 // HUDText +3: a main objective's branch is open
    bool title_ = false;                   // HUDText +4: a mission has given its title
};
