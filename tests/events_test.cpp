// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// cEventManager / cCallBackList / cCallBack with synthetic callbacks: the frame an event is delivered in, the order
// within it, and what a stopped or destroyed target does to a queued event. No game data.
#include "events.h"
#include <cstdio>
#include <cstdlib>
#include <string>

static int failures;
static void check(bool ok, const char* message) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); ++failures; }
}

// a script process's proxy: the callbacks bound to it expire when it is stopped (a new proxy) or destroyed
struct Target {
    std::shared_ptr<const int> proxy = std::make_shared<const int>(0);
    CallBack make(std::function<void()> fn, uint32_t priority = 0) const {
        CallBack cb;
        cb.proxy = proxy;
        cb.fn = std::move(fn);
        cb.priority = priority;
        return cb;
    }
    void stop() { proxy = std::make_shared<const int>(0); }
};

static void frame(EventManager& m) { ++m.frameCounter; m.process(); }

int main() {
    {   // nothing runs where the event is raised: only in the next Process, the higher priority lists first
        EventManager m; m.init();
        Target t;
        std::string order;
        CallBackList low(t.make([&] { order += 'a'; }, 0));
        CallBackList high(t.make([&] { order += 'b'; }, 3));
        CallBackList mid(t.make([&] { order += 'c'; }, 1));
        m.event(low); m.event(high); m.event(mid);
        check(order.empty() && m.queued() == 3, "an event raised runs nothing until the manager processes");
        frame(m);
        check(order == "bca", "the lists of the highest priority run first");
        check(m.queued() == 0, "the ring is empty after Process");
        m.event(high);
        m.event(high);
        frame(m);
        check(order == "bcabb", "a list can raise again and again: Event queues a copy");
    }
    {   // callbacks of a list run in the order they were added; a stopped target's callback is dropped
        EventManager m; m.init();
        Target t, u;
        std::string order;
        CallBackList list;
        list.add(t.make([&] { order += '1'; }));
        list.add(u.make([&] { order += '2'; }));
        list.add(t.make([&] { order += '3'; }));
        u.stop();
        m.event(list);
        frame(m);
        check(order == "13", "a stopped target's callback does not run and callbacks keep the order they were added in");
        check(list.size() == 2, "the stopped target's node left the raising list");
        order.clear();
        { Target gone; list.add(gone.make([&] { order += 'x'; })); }
        m.event(list);
        frame(m);
        check(order == "13", "a destroyed target's callback does not run");
    }
    {   // an event raised by a callback is delivered in a further round of the same Process
        EventManager m; m.init();
        Target t;
        std::string order;
        CallBackList second(t.make([&] { order += 'B'; }));
        CallBackList first(t.make([&] { order += 'A'; m.event(second); }));
        m.event(first);
        frame(m);
        check(order == "AB", "an event raised while processing is delivered in the same Process");
    }
    {   // TimerImpl::Wait: due when the frame counter reaches it, after the queued lists, at least one frame ahead
        EventManager m; m.init();
        Target t;
        std::string order;
        m.wait(3, t.make([&] { order += 'w'; }));
        m.wait(0, t.make([&] { order += 'z'; }));
        m.wait(-7, t.make([&] { order += 'n'; }));
        CallBackList list(t.make([&] { order += 'e'; }));
        frame(m);
        check(order == "zn", "a wait of less than one frame is due the next frame");
        m.event(list);
        frame(m);
        check(order == "zne", "a queued list runs");
        frame(m);
        check(order == "zne" + std::string("w"), "a wait of three frames is due on the third frame");
        check(m.delayed() == 0, "a delivered wait leaves the delayed array");
        // a wait whose target is stopped meanwhile never runs; one made by a callback is due a frame after it
        Target s;
        std::string log;
        m.wait(2, s.make([&] { log += 's'; }));
        m.wait(1, t.make([&] { log += 'r'; s.stop(); m.wait(1, t.make([&] { log += 'q'; })); }));
        frame(m);
        check(log == "r", "a wait stopped by an earlier callback does not run");
        frame(m);
        check(log == "rq", "a wait made while processing is due the next frame");
        frame(m);
        check(log == "rq" && m.delayed() == 0, "the stopped wait is removed without running");
    }
    {   // a wait made for a target that is already gone is not kept
        EventManager m; m.init();
        CallBack dead;
        m.wait(1, dead);
        check(m.delayed() == 0, "a wait with no live target is not queued");
    }
    {   // Init drops what was queued
        EventManager m; m.init();
        Target t;
        int runs = 0;
        m.event(CallBackList(t.make([&] { ++runs; })));
        m.wait(1, t.make([&] { ++runs; }));
        m.init();
        frame(m);
        check(runs == 0 && m.queued() == 0 && m.delayed() == 0, "Init drops the queued and delayed events");
    }
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
