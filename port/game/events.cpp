// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "events.h"
#include <utility>

namespace {
// The nodes pool: +0 the callback's proxy, +8 its event (the port: the function), +0xC the priority, +0xE
// the next node (1-based, 0 the end). cPool::Free puts a node first on the free list and Allocate takes the first.
struct Node { CallBack cb; uint16_t priority = 0; uint16_t next = 0; };
// (never destroyed: a list in a static object may be cleared after the pool's own static would have gone)
std::vector<Node>& gNodes = *new std::vector<Node>;
std::vector<uint16_t>& gFree = *new std::vector<uint16_t>;

uint16_t allocate() {   // cPool::Allocate (the port's pool grows; the 14-bit index is the limit)
    if (!gFree.empty()) { const uint16_t i = gFree.back(); gFree.pop_back(); return i; }
    gNodes.emplace_back();
    return (uint16_t)gNodes.size();
}
Node& node(uint16_t i) { return gNodes[i - 1u]; }
void release(uint16_t i) {   // cWeakProxy::Release + cPool::Free
    node(i) = Node{};
    gFree.push_back(i);
}
}

EventManager& gEventManager() {   // gEventManager
    static EventManager* manager = new EventManager;
    return *manager;
}

// cCallBackList::Add
void CallBackList::add(const CallBack& cb) {
    priority_ = (uint8_t)cb.priority;
    if (!(flags_ & 0x4000)) processList(false);   // (not while it is processed)
    const uint16_t i = allocate();
    Node& n = node(i);
    n.cb = cb;
    n.cb.priority = 0;          // +8: the event without its priority bits
    n.priority = (uint16_t)cb.priority;
    n.next = flags_ & 0x3FFF;
    flags_ = (uint16_t)((flags_ & 0xC000) | (i & 0x3FFF));
    priority_ = (uint8_t)cb.priority;
}

// cCallBackList::Clear
void CallBackList::clear() {
    if (flags_ & 0x4000) {   // being processed: ProcessList clears it when done
        flags_ |= 0x8000;
        return;
    }
    flags_ |= 0x4000;
    for (uint16_t i = flags_ & 0x3FFF; i;) {
        const uint16_t next = node(i).next;
        release(i);
        i = next;
    }
    flags_ &= 0x8000;
    priority_ = 0xFF;
}

// cCallBackList::ProcessList
void CallBackList::processList(bool call) const {
    const uint16_t head = flags_ & 0x3FFF;
    flags_ |= 0x4000;
    if (!head) {
        flags_ &= 0x8000;
        if (flags_ & 0x8000) flags_ &= 0x3FFF;
        return;
    }
    uint16_t prev = 0;
    for (uint16_t i = head; i;) {
        const uint16_t next = node(i).next;
        if (call && node(i).cb.valid()) {
            auto fn = node(i).cb.fn;   // OnEvent on the target (vtable +0x10)
            fn();
        }
        if (node(i).cb.valid()) { prev = i; i = next; continue; }
        if (prev) node(prev).next = next;
        else flags_ = (uint16_t)((flags_ & 0xC000) | (next & 0x3FFF));
        release(i);
        i = next;
    }
    const uint16_t was = flags_;
    flags_ = (uint16_t)(was & ~0x4000);
    if (!(was & 0x8000)) return;
    // a Clear while it ran: the nodes go now. (The listing frees the chain from the head it started with and keeps
    // that head index, on nodes whose first word is then the pool's free link: the port frees the list's nodes and
    // leaves it empty. Only the event manager's own copies and an entity's clean-up list are processed with calls,
    // and nothing clears those meanwhile.)
    flags_ |= 0x4000;
    for (uint16_t i = flags_ & 0x3FFF; i;) {
        const uint16_t next = node(i).next;
        release(i);
        i = next;
    }
    flags_ = 0;
}

// the list assignment from a list
CallBackList& CallBackList::operator=(const CallBackList& o) {
    if (this == &o) return *this;
    clear();
    // every live node of the other list, from its first: each goes first here, so the order turns round
    for (uint16_t i = o.flags_ & 0x3FFF; i;) {
        const Node& n = node(i);
        const uint16_t next = n.next;
        if (!n.cb.proxy.expired()) {
            CallBack copy = n.cb;
            copy.priority = 0;   // (+8 & 0x3FFFFFFF)
            add(copy);
        }
        i = next;
    }
    priority_ = o.priority_;
    return *this;
}

// the list assignment from a callback
CallBackList& CallBackList::operator=(const CallBack& cb) {
    clear();
    add(cb);
    priority_ = (uint8_t)cb.priority;
    return *this;
}

int CallBackList::size() const {
    int n = 0;
    for (uint16_t i = flags_ & 0x3FFF; i; i = node(i).next) ++n;
    return n;
}

// cEventManager::PreReset
void EventManager::preReset() {
    for (Delayed& d : delayed_) d = Delayed{};
    for (CallBackList& l : ring_) l.clear();
}

// cEventManager::PostReset
void EventManager::postReset() { read_ = write_ = count_ = delayedCount_ = 0; }

// cEventManager::Event(cCallBackList const&)
void EventManager::event(const CallBackList& list) {
    list.processList(false);
    if (list.empty()) return;
    ring_[write_] = list;
    write_ = (uint8_t)((write_ + 1) & 0x1F);
    ++count_;
}

// cEventManager::Event(cCallBack const&, uint)
void EventManager::event(const CallBack& cb, uint32_t frames) {
    if (cb.proxy.expired()) return;
    Delayed& d = delayed_[delayedCount_];
    d.frame = frameCounter + frames;
    d.cb = cb;   // (+0x10: the whole event word, priority bits too)
    ++delayedCount_;
}

// cEventManager::Process
void EventManager::process() {
    struct Entry { uint32_t slot, priority; } entries[256] = {};
    for (uint8_t n = count_; n;) {
        for (uint8_t k = 0; k < n; ++k) {   // this round's lists, from the oldest
            entries[k] = {read_, ring_[read_].priority()};
            read_ = (uint8_t)((read_ + 1) & 0x1F);
        }
        for (uint32_t i = 0; i + 1 < n; ++i)   // the higher priority first (unsigned, swapped in place)
            for (uint32_t j = i + 1; j < n; ++j)
                if (entries[i].priority < entries[j].priority) std::swap(entries[i], entries[j]);
        count_ = 0;
        for (uint8_t k = 0; k < n; ++k) {
            CallBackList& l = ring_[entries[k].slot];
            l.processList(true);
            l.clear();
        }
        n = count_;   // the events those raised, in another round
    }
    if (!delayedCount_) return;
    const uint32_t now = frameCounter;
    uint32_t keep = 0, removed = 0;
    uint8_t count = delayedCount_;
    for (uint32_t i = 0; i < (count = delayedCount_); ++i) {
        Delayed& d = delayed_[i];
        if (!d.cb.proxy.expired()) {
            if ((int32_t)(now - d.frame) < 0) {   // not due (B.MI): moved down over the ones taken out
                if (keep != i) {
                    delayed_[keep].frame = d.frame;
                    delayed_[keep].cb = d.cb;
                    d.cb = CallBack{};
                }
                ++keep;
                continue;
            }
            auto fn = d.cb.fn;   // OnEvent(+0x10 & 0x3FFFFFFF)
            if (fn) fn();
        }
        delayed_[i].cb = CallBack{};
        ++removed;
    }
    delayedCount_ = (uint8_t)(count - removed);
}
