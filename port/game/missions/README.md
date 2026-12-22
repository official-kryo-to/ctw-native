# Missions

One file per mission: `NAME.cpp` (the binary's namespace, e.g. `kena03.cpp`) defines

```cpp
std::unique_ptr<Mission> Mission_Create_kena03();
```

The build finds it by its name: nothing else has to be edited for `--mission kena03`, the dev menu (F3) and
`Mission_Create` to know it. Its test is `tests/auto/kena03_test.cpp`. What scripts call (Ped, Vehicle, World, HUD, ...)
is in `port/game/script/`. `python scripts/re/gaps.py kena03` lists the mission's routines and which of its calls the
port still lacks.
