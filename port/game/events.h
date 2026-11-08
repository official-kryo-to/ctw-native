// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The script event system: cCallBack, cCallBackList and cEventManager (gEventManager).
//
// A cCallBack is a weak proxy to its target and an event: when delivered, the target's OnEvent (vtable +0x10) runs
// the member the event names. The port's callback holds the target's weak token (ScriptCallbackOwner, mission.h)
// and the function itself; a stopped or destroyed target's token has expired, which is the original's proxy with a
// null target. The event word's top two bits are its priority (cEntity::WhenDead sets 3, WhenDamaged 1).
//
// Nothing runs a script callback where the event happens: cEventManager::Event copies the list into a ring of 32
// and cEventManager::Process, once a frame in cGame::Process (after cSequenceManager::Update and the frame counter's
// increment, before cProcessManager::Process moves the entities), calls them, the lists of the highest priority
// first. TimerImpl::Wait is cEventManager::Event(callback, frames): due when the frame counter reaches it, called in
// the same Process after the queued lists.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

struct CallBack {   // cCallBack
    std::weak_ptr<const void> proxy;   // +0: the target's cWeakProxy (expired: its target is null)
    std::function<void()> fn;          // what the target's OnEvent(+8 & 0x3FFFFFFF) runs
    uint32_t priority = 0;             // +8 >> 30
    bool valid() const { return fn && !proxy.expired(); }
};

// cCallBackList: +0 the first node (1-based in the nodes pool, 14 bits), bit 14 while it is processed,
// bit 15 a Clear asked for meanwhile; +2 the priority of the callback added last (0xFF when empty). Add puts the new
// node first.
class CallBackList {
public:
    CallBackList() = default;
    explicit CallBackList(const CallBack& cb) { add(cb); }
    CallBackList(const CallBackList& o) { *this = o; }
    // (the port's owners move: the nodes go to the new owner as they are, where a copy would turn their order round)
    CallBackList(CallBackList&& o) noexcept : flags_(o.flags_), priority_(o.priority_) { o.flags_ = 0; o.priority_ = 0xFF; }
    CallBackList& operator=(CallBackList&& o) noexcept {
        if (this != &o) { clear(); flags_ = o.flags_; priority_ = o.priority_; o.flags_ = 0; o.priority_ = 0xFF; }
        return *this;
    }
    ~CallBackList() { clear(); }
    CallBackList& operator=(const CallBackList& o);   // the list assignment from a list
    CallBackList& operator=(const CallBack& cb);      // the list assignment from a callback
    void add(const CallBack& cb);                     // cCallBackList::Add
    void clear();                                     // cCallBackList::Clear
    // cCallBackList::ProcessList: the nodes whose target is gone come out; with call, the others are called first
    void processList(bool call) const;
    bool empty() const { return (flags_ & 0x3FFF) == 0; }
    uint8_t priority() const { return priority_; }
    int size() const;   // the nodes, live or not (for the tests)

private:
    mutable uint16_t flags_ = 0;
    uint8_t priority_ = 0xFF;
};

class EventManager {   // cEventManager
public:
    void init() { preReset(); postReset(); }        // cEventManager::Init (cGame::Init)
    void preReset();                                // cEventManager::PreReset
    void postReset();                               // cEventManager::PostReset
    void event(const CallBackList& list);           // cEventManager::Event(cCallBackList const&)
    void event(const CallBack& cb, uint32_t frames);   // cEventManager::Event(cCallBack const&, uint)
    void wait(int frames, const CallBack& cb) { event(cb, frames > 1 ? (uint32_t)frames : 1u); }   // TimerImpl::Wait
    void process();                                 // cEventManager::Process
    uint32_t frameCounter = 0;   // gGameFrameCounter: cGame::Process adds one before Process
    int queued() const { return count_; }
    int delayed() const { return delayedCount_; }

private:
    struct Delayed { uint32_t frame = 0; CallBack cb; };   // sDelayedEvent: +0 due, +8 proxy, +0x10 event
    CallBackList ring_[32];          // +0 (32 lists)
    // +8: 128 sDelayedEvent. The counts are bytes the listing does not bound: the port's arrays take every byte value
    Delayed delayed_[256];
    uint8_t read_ = 0, write_ = 0, count_ = 0, delayedCount_ = 0;   // +0x10 .. +0x13
};

EventManager& gEventManager();   // gEventManager: the one the game and its scripts queue their events on
