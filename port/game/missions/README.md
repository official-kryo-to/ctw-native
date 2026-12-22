# Missions

One file per mission: `NAME.cpp` (the binary's namespace, e.g. `kena03.cpp`) defines

```cpp
std::unique_ptr<Mission> Mission_Create_kena03();
```

The build finds it by its name: nothing else has to be edited for `--mission kena03`, the dev menu (F3) and
`Mission_Create` to know it. Its test is `tests/auto/kena03_test.cpp`. What scripts call (Ped, Vehicle, World, HUD, ...)
is in `port/game/script/`. `python scripts/re/gaps.py kena03` lists the mission's routines and which of its calls the
port still lacks.

## Beginning and ending

`actstructure.h` knows all 99 missions by the original's id: `id()` must return it (`0x3B3` for KEN_A03). The save's
slot, the missions it waits for, the reward and the contact's halo follow from the id. A mission is offered as soon as
the file exists and the missions before it are passed.

- Launched from a halo, a mission begins with the cutscene's state on (no controls, bars, a camera that does not
  follow, a stopped clock). Call `script::EndCutscene(game, 0, true)` (`script/world.h`) where the original calls `EndCutscene`, or give the player the controls.
- End with `missionPassed(game)` or `missionFailed(game, reason)`, last, after letting go of what the script made. Do
  not set the save's slot, pay, clear the wanted level or show the lines: they do.
- A contact's first mission brings his positions: a row in `kContacts` (`actstructure.cpp`).
