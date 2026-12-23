// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "script/brief.h"
#include <memory>

BriefNode* BriefNode::getNext(bool all) const {
    if (child && (all || open)) return child;
    for (const BriefNode* n = this; n; n = n->parent) if (n->next) return n->next;
    return nullptr;
}

// cScriptTextTree::Add but for its CheckForMemory (see the header). A text the game's files do not have is empty here,
// null there: nothing is added.
void BriefTree::add(const std::u16string& text, bool removeDuplicates, bool help) {
    if (text.empty()) return;
    ++revision_;
    auto* node = new BriefNode;
    node->text = text;
    node->depth = depth_;
    if (!head_) {
        head_ = tail_ = node;
    } else if (newBranch_) {
        node->help = help;
        node->parent = tail_;
        tail_->child = node;
        tail_ = node;
        newBranch_ = false;
    } else {
        BriefNode* after = tail_;
        for (; closing_; --closing_) {     // out of the closed branches, as far as there are any
            if (!after->parent) { closing_ = 0; break; }
            after = after->parent;
        }
        node->help = help;
        node->prev = after;
        node->parent = after->parent;
        after->next = node;
        tail_ = node;
    }
    if (!removeDuplicates) return;         // cScriptTextTree::RemoveDuplicates: the same one said before, in this branch
    for (BriefNode* n = tail_->prev; n; n = n->prev) if (n->text == text) { remove(n); return; }
}

void BriefTree::newBranch() {              // cScriptTextTree::NewBranch
    closing_ = 0;
    newBranch_ = true;
    ++depth_;
}

void BriefTree::closeBranch() {            // cScriptTextTree::CloseBranch
    newBranch_ = false;
    ++closing_;
    if (depth_) --depth_;
}

void BriefTree::free(BriefNode* first) {
    while (first) {
        std::unique_ptr<BriefNode> gone(first);
        free(gone->child);
        first = gone->next;
    }
}

void BriefTree::clear() {                  // cScriptTextTree::Clear: the branch being opened or closed is not touched
    ++revision_;
    free(head_);
    head_ = tail_ = nullptr;
}

void BriefTree::remove(const std::u16string& text) {
    for (BriefNode* n = tail_; n; n = n->prev) if (n->text == text) { remove(n); return; }
}

void BriefTree::remove(BriefNode* node) {
    ++revision_;
    free(node->child);                     // cScriptTextTree::RemoveAllChildren
    if (node->parent && node->parent->child == node) node->parent->child = node->next;
    if (head_ == node) head_ = node->next;
    if (tail_ == node) tail_ = node->prev ? node->prev : node->parent;
    if (node->prev) node->prev->next = node->next;
    if (node->next) node->next->prev = node->prev;
    delete node;
}

int BriefTree::numItems() const {          // cScriptTextTree::NumItems
    int n = 0;
    for (const BriefNode* i = head_; i; i = i->getNext(true)) ++n;
    return n;
}

void MissionBrief::setTitle(const std::u16string& text) {
    clear();                               // HUDText::SetMissionBriefTitle does it once more
    primary_ = false;
    title_ = true;
    tree_.add(text, true, false);
    tree_.newBranch();
}

void MissionBrief::setPrimaryObjective(const std::u16string& text) {
    if (text.empty()) return;
    if (primary_) tree_.closeBranch();
    tree_.add(text, false, false);
    tree_.newBranch();
    primary_ = true;
}

void MissionBrief::say(const std::u16string& text, bool help) {
    if (tree_.sameAsLastItem(text)) return;
    if (!tree_.head()) tree_.add(noMission, true, false);
    if (!title_) tree_.closeBranch();
    tree_.add(text, true, help);
}

void MissionBrief::result(const std::u16string& line, const std::u16string& reason) {
    if (primary_) tree_.closeBranch();
    tree_.add(line, false, false);
    tree_.newBranch();
    primary_ = true;
    tree_.add(reason, true, false);
}
