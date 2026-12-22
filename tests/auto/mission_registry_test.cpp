// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
// The generated mission list (port/CMakeLists.txt, from port/game/missions): each file's mission is made by its name,
// the two older missions still are, and an unknown name makes none.
#include "mission.h"
#include <cstdio>
#include <set>

static int failures;
static void check(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
}

int main() {
    std::set<int> ids;
    for (const char* name : {"kena01", "kena02"}) {
        const auto mission = Mission_Create(name);
        check(mission != nullptr, name);
        if (mission) ids.insert(mission->id());
    }
    check(ids.size() == 2, "the two older missions have their own ids");
    for (const MissionFile& file : Mission_Files()) {
        const auto mission = Mission_Create(file.name);
        check(mission != nullptr, file.name);
        if (mission) check(ids.insert(mission->id()).second, "a mission id used twice");
    }
    check(Mission_Create("nosuchmission") == nullptr, "an unknown name makes no mission");
    return failures ? 1 : 0;
}
