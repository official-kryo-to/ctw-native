# Modding guide

Make mods for the Chinatown Wars PC port. Each mod is one folder and can contain textures,
a C or C++ DLL, or both. The mod menu itself, `ModMenu.dll`, is also a mod: without it the game runs plain.

- [1. Set up the mods folder](#1-set-up-the-mods-folder)
- [2. Adding textures to a mod](#2-adding-textures-to-a-mod)
- [3. Texture replacements and layers](#3-texture-replacements-and-layers)
- [4. Adding code to a mod](#4-adding-code-to-a-mod)
- [5. The mod API](#5-the-mod-api)
- [6. Windows and menus with ctw_ui.h](#6-windows-and-menus-with-ctw_uih)
- [7. Sharing a mod](#7-sharing-a-mod)
- [8. Troubleshooting](#8-troubleshooting)
- [9. How it fits together](#9-how-it-fits-together)

## 1. Set up the mods folder

The game folder looks like this:

```text
GTACTW.exe
data/            the game's files (from your own copy)
mods/            mods go here
```

Mods need the mod menu. Put `ModMenu.dll` directly in `mods/`, then each mod in its own folder:

```text
mods/
  ModMenu.dll
  CheatExample/    mod.ini, cheat_example.dll
  Enhancements/    mod.ini, enhancements.dll
  Multiplayer/     mod.ini, multiplayer.dll
  Trumpify/        mod.ini, textures/*.png
```

Start the game and press **F4** for the mod menu. To combine artwork and gameplay changes, put both
`textures/*.png` and the DLL in the same folder and set `dll = your_mod.dll` in its `mod.ini`.
They share one enable switch. The menu lists your mods on the left (with a search box) and shows the selected mod's
switch, description and options on the right.

| Example | What it shows |
| --- | --- |
| `Enhancements` | PC extras, one feature per source file: a third-person camera (**V**), PSP-style lighting and optional imported LCS 3D people. Remembers its options. |
| `CheatExample` | Cheats, a spawn menu for vehicles and weapons (F7) and a free camera (F8). |
| `Multiplayer` | Play together: configurable rooms for 2–32 players in one city over UDP (**F9** to host or join, **T** to chat). See [Playing together](#playing-together). |
| `Trumpify` | Transparent texture layers over the city's adverts. |

The Porter lets you choose the premade mods and installs `ModMenu.dll` when mods are enabled. They also come from building
this kit (see [section 4](#4-adding-code-to-a-mod)).

## 2. Adding textures to a mod

**Step 1 - get the textures.** Run the game once with:

```text
GTACTW.exe --export-textures textures
```

This writes every texture of the game as `textures/<number>.png` (about 1,800 files, 320 MB) and quits. The number
is the texture's id; mods use it to say which texture they change. The exported files are for looking at and
editing on your own PC - see [section 7](#7-sharing-a-mod) before sharing anything.

**Step 2 - find the texture you want.** Open the folder with an image viewer that shows thumbnails. Most city
textures are *atlases*: one big image holding many walls, windows and signs. The water is `4180.png`.

**Step 3 - make the mod folder.**

```text
mods/MyFirstMod/mod.ini
mods/MyFirstMod/textures/4180.png
```

`mod.ini`:

```text
name = My First Mod
author = your name
version = 1.0
description = Pink water.
```

**Step 4 - paint.** Open `4180.png` in any image editor, change it and save it into `mods/MyFirstMod/textures/`.
Start the game: the water is yours. Switch the mod off in the F4 menu to compare.

## 3. Texture replacements and layers

A file `textures/<id>.png` does one of two things, depending on whether it has transparency:

| PNG | What happens |
| --- | --- |
| **Fully opaque** | It *replaces* the texture. Any size works (UVs are relative), so you can make it sharper than the original. |
| **Has transparent pixels** | It is a *layer* drawn over the game's texture. Where it is transparent, the game's artwork shows. It is stretched to the texture's size, so make it the same size as the exported texture. |

Layers are the easy way to change part of an atlas: open the exported atlas in your editor, add a new layer, paint
on it (for example a new picture over one billboard), hide or delete the original layer and save as PNG with
transparency. Only your own pixels end up in the file. `examples/trumpify` is made exactly like this: 61 layers
that each put one picture on the adverts of an atlas.

Tips:

- Keep the exported texture's width and height for layers; for replacements, keep its aspect ratio.
- Two mods that change the same texture: the one loaded last (alphabetical folder order) wins.

## 4. Adding code to a mod

A mod can include a Windows DLL alongside its textures. You need the same tools as the game (see the main README): CMake, Ninja and a
MinGW-w64 compiler. Build the kit to check your setup:

```text
cmake -S ctw-modkit -B ctw-modkit/build -G Ninja
cmake --build ctw-modkit/build          # ModMenu.dll and the examples in ctw-modkit/build/mods/
```

Make a folder `examples/hello` with `hello.c`:

```c
#include "ctw_mod.h"

static const CtwApi* api;
static int enabled = 1;

static void hud(void* user) {
    (void)user;
    if (enabled) api->draw_text(20, 60, 1.0f, 0xFFFFFFFF, "Hello from my mod!");
}

CTW_MOD_EXPORT int ctw_mod_init(CtwMod* mod, const CtwApi* a) {
    api = a;
    api->menu_add_toggle(mod, "Show greeting", &enabled);   // F4 -> Hello
    api->on_draw_hud(mod, hud, 0);
    return 0;                                                // anything else: do not load
}
```

and `mod.ini` with `dll = hello.dll`. Add one line to `CMakeLists.txt`:

```cmake
ctw_mod(hello Hello)      # packages mod.ini, textures/*.png and every .c/.cpp file in examples/hello
```

A bigger mod can split its code across several files in the same folder; `examples/enhancements` keeps each
feature in its own file and lists them in `enhancements.c`.

Build again and copy `build/mods/Hello/` into the game's `mods/` folder. A mod may also export
`ctw_mod_shutdown()`, called before the game exits. A mod switched off in the menu loses its texture changes and gets no more code callbacks; its DLL
is unloaded at the next start.

## 5. The mod API

Everything is in `include/ctw_mod.h`; the table below groups it. Positions are world units (z up), angles degrees,
colours `0xRRGGBBAA`, screen coordinates pixels from the top left.

| Group | Functions |
| --- | --- |
| General | `log`, `mod_dir`, `frame_count`, `time_seconds` |
| Mod menu | `menu_add_toggle`, `menu_add_slider`, `menu_add_button`, `menu_add_choice`, `menu_add_label` (v5), `menu_is_open` |
| Saved settings (v5) | `get_setting`, `set_setting`: numbers kept in the mod's own `settings.ini` between sessions |
| Events | `on_tick` (30 per second), `on_frame_begin` (every drawn frame, before the world: cameras), `on_draw_hud` (every drawn frame), `on_key` (return 1 to take the key) |
| Drawing | `draw_text`, `draw_rect`, `text_width`, `line_height`, `screen_width`, `screen_height`, `set_clip`, `draw_vehicle` |
| Keyboard | `key_down`, `key_pressed`, `set_game_input` (0: the player ignores the keyboard, for your own text fields), `set_player_control` (v17, 0: the player stands still while your camera or tool has the controls; the mouse stays captured) |
| Mouse | `get_mouse`, `mouse_down`, `mouse_clicked`, `mouse_wheel`, `set_mouse_captured`, `mouse_delta`, `mouse_is_captured` (v17) |
| Text | `text_input` (typed text this frame, `\b` = backspace) |
| Time, weather | `get/set_time_of_day`, `get/set_clock_running`, `get/set_weather` |
| Player | `get/set_player_position`, `get_player_heading`, `get/set_speed_scale` |
| Camera | `get/set_camera_height`, `get_camera`, `set_free_camera`, `get/set_render_distance` |
| Vehicles | `vehicle_count`, `vehicle_name`, `vehicle_spawnable`, `spawn_vehicle`, `draw_vehicle` (a picture) |
| Simulation | `get/set_game_speed` (0 pauses; HUD, mouse and `time_seconds` keep running) |
| Textures | `override_texture_png` (replace or layer, like `textures/`), `patch_texture_png` (a picture over part of a texture) |
| Live vehicles (v4) | `live_vehicle_count`, `live_vehicle_at`, `get_vehicle_state`, `spawn_vehicle_at`, `remove_vehicle` |
| Vehicle editing (v4) | `set_vehicle_transform`, `set_vehicle_velocity`, `set_vehicle_palette`, `set_vehicle_persistent`, `set_vehicle_engine`, `set_vehicle_door`, `damage_vehicle`, `repair_vehicle` |
| Player (v4) | `get_player_state`, `set_player_heading`, `set_player_appearance`, `player_enter_vehicle`, `player_exit_vehicle` |
| World / traffic (v4) | `get_ground`, `line_hits_world_boxes`, `get/set_traffic_density` |
| Radio (v4) | `radio_station_count`, `radio_station_name`, `radio_station_available`, `get/set_radio_station`, `get/set_radio_volume` |
| Events / lifecycle (v4) | `on_game_event`, `on_enabled_changed`, `consume_mouse_wheel`, `get_capabilities` |
| Pedestrians (v5) | `ped_count`, `get_ped_state` (`CtwPedState`: id, type, position, heading, knocked down, male), `get/set_ped_density`; event `CTW_EVENT_PED_KNOCKED_DOWN` |
| Custom cameras (v5) | `set_control_yaw` (on-foot movement relative to your camera), `set_camera_fov`, `world_line` (nearest wall/ground hit with its distance) |
| Character models (v7/v8/v9) | `load_character_model`, `release_character_model`, `draw_character_model`, `on_character_render`: skinned mobile DFF/ANPK/PVR resources and interpolated player/pedestrian poses; v8 adds dimensions, elapsed clips and fallen-body grounding; v9 adds native attachment frames, vehicle identity, continuous reaction/recovery clocks and `draw_character_model_attached` for animated-joint anchors |
| Camera shake (v6) | `get_camera_shake`: interpolated world-space explosion offset for a custom camera |
| Prop physics (v12) | `set_prop_physics`, `get_prop_physics`: hit street furniture comes loose and tumbles instead of the original's fixed tilt |
| Multiplayer (v13) | Puppets, characters your mod moves (`spawn_puppet`, `set_puppet_state` with `CtwPuppetState`: position, heading, velocity, walk/run/sprint, dead, the vehicle it drives, the weapon it holds and whether its gun fires (harmlessly: sound, flash and trace); `remove_puppet`). The game never hurts a puppet: `take_puppet_damage` returns what the player did to it. Also `world_to_screen`, `get_player_vitals` (health, armour, movement, fire held), `damage_player`, `get/set_vehicle_pose` (position, quaternion, velocity), `add_pause_button` (a button on the game's own pause screen) and `set_radar_blip` / `remove_radar_blip` (a coloured dot on the radar) |
| Look (v5) | `set_render_style` (`CtwRenderStyle`: street light and headlight pools at night, tint, sepia, saturation, contrast, brightness, vignette; `NULL` = the game's own) |

Keys are SDL scancodes (<https://wiki.libsdl.org/SDL2/SDL_Scancode>). Read the mouse and typed text inside
`on_draw_hud`. `examples/cheat_example` uses most of this: study it next.

**Versions.** `api->version` is 16 for this game. Functions are only ever added at the end of `CtwApi`, so a mod built
for an older version keeps working; if your mod needs a newer function, check `api->version` or `api->size` in
`ctw_mod_init` and return non-zero to refuse loading on an older game.

Use `CTW_MOD_HAS(api, function_name)` to check both table size and a non-null function pointer. The mod menu also
runs on older games: on a v6 game the character functions are NULL; on a v5 game `get_camera_shake` is NULL; on a v4 game the v5 game functions are NULL
(settings and menu items still work), and on a v3
game it advertises a v3 table. No-op functions
are not advertised for unported systems. `get_capabilities()` reports which gameplay systems have loaded data.

**Live handles.** A model id (from `vehicle_count`) selects a vehicle type. A `CtwVehicle` identifies one actual
vehicle: it is never an array index, 0 is invalid, and removed handles are never reused in the same session.
Enumeration indices can change when cars are removed. Store the handle, then check each getter's result:

```c
CtwVehicle car = api->live_vehicle_at(0);
CtwVehicleState state = {0};
state.size = sizeof state;
if (api->get_vehicle_state(car, &state)) {
    state.position[2] += 2.f;
    api->set_vehicle_transform(car, state.position, state.heading);
}
```

Set `size` on `CtwVehicleState`, `CtwPlayerState` and `CtwGround` before reading them. Their shared definitions
are in `ctw_types.h`. Positions are world units (z up), velocity is units/second, and headings are degrees
counter-clockwise from north. Positions must be finite and within +/-32768 units; velocity components must be
within +/-512 units/second. Mutations return 1 on success or 0 on invalid/unavailable input; spawn returns a
handle or 0. `line_hits_world_boxes` returns -1 for invalid/missing data, 0 clear or 1 hit, and tests world boxes
only (not triangles, cylinders or moving entities).

Spawn places vehicles on the ground near the supplied z; transform uses the exact position, makes the vehicle
upright and stops it. Transform/velocity edits detach a traffic car from its rail controller. Occupied cars and
active enter/exit targets cannot be removed. Repair restores a living car's health and removes smoke/fire; it
does not resurrect a wreck. Enter/exit requests use the existing animations and distance/speed restrictions.
Turning the engine off suppresses propulsion while preserving steering and braking, and stops engine audio/lights.
Traffic density is 0..4 (1 normal); 0 stops new moving traffic while existing and parked cars remain. Radio
volume is 0..10, and tuning requires a living player in a car with a radio (bikes have none).

**Events and cleanup.** `on_game_event` reports spawn, removal, destruction, player enter/exit and tuning.
Callbacks run on a game tick; events created inside a callback wait until the following tick, so callbacks may
spawn/remove entities safely. Event data lasts for the callback only, and a removal event's handle has expired.
Disabled or failed mods receive no gameplay events. `on_enabled_changed` runs when F4 toggles your mod,
including on disable: use it to release input, restore settings or remove entities you created. World edits
are not automatically undone. `examples/cheat_example` uses handles, repair and cleanup.

Read mouse input during `on_draw_hud`. Call `consume_mouse_wheel()` when your UI uses scrolling.
`ctw_ui.h` sliders, choices and scroll areas do this automatically.

**Custom cameras.** `set_free_camera` replaces the view; call it in `on_frame_begin` every drawn frame with the pose
you want. Positions read there are the interpolated ones that frame shows, so the camera never trails the target. For a
camera the player walks with (third person, over the shoulder), also call `set_control_yaw(1, yaw)` so WASD moves
relative to it, and `world_line(target, eye, &fraction)` to pull the camera in front of walls. Undo all three, the
field of view and mouse capture when your camera stops and in `on_enabled_changed`; when the plugin system shuts
down the game resets them itself. Hand the view back while the player is dead so the game's death camera runs.
Several mods can ask for the free camera: the one that asked last has the view (a fly-around camera started over a
third-person view), and the others get it back when it lets go. Keep calling `set_free_camera` every frame while
your camera is on; while another mod has the view your calls wait, and `mouse_delta` and `mouse_wheel` give you
nothing.

**Sharing the keyboard and the mouse.** Each mod has its own `set_game_input`, `set_player_control` and
`set_mouse_captured` request: the keyboard is the game's while no enabled mod has taken it, the player moves while
none has taken the controls, and the mouse is captured while any of them wants mouse look. A capture request is
not granted while something needs the cursor: the game's pause screen, radio, weapon wheel, developer menu (F3)
and touch minigames, the mod menu, or a window drawn with `ctw_ui_panel` (`claim_mouse_rect`). Ask
`mouse_is_captured()` (v17) before you turn or zoom a camera, and use `set_player_control(0)` rather than
`set_game_input(0)` to stop the player for a camera: the second is for typing and frees the cursor.

**Door clips for 3D characters.** At a car's door the pose's frame is the car's own and its anchor is where a body
stands beside the car for the whole clip, while `position` follows CTW's overhead slide into the seat.
`draw_character_model_root_motion` (v17) draws a clip from that anchor with the clip's own steps.

For explosion shake, check `CTW_MOD_HAS(api, get_camera_shake)`, read its world-space offset in `on_frame_begin`
and add it once to the camera eye after wall/ground checks. Reading does not advance simulation or random numbers.
The game's normal view already includes shake; do not add it to that view again. Enhancements uses this function
for third person and still runs without shake on older hosts.

**Saved settings.** `get_setting(mod, "key", default)` returns the saved number or the default;
`set_setting(mod, "key", value)` stores one. The menu writes them to `mods/<YourMod>/settings.ini` about once a
second, when the menu closes and when the game exits. Keys may contain letters, digits, `_` and `.`.

**Remaining limits.** The SDK exposes the playable prototype, but full original-game modding
still depends on unfinished ports. Pedestrians have read-only state and density controls; weapons/combat, wanted
levels, missions and save/load are not implemented. Rigid object spawning, custom audio and general model/material/shader interfaces remain missing.
The v7/v8/v9 character API supports mobile skinned DFF models, ANPK clips and ETC1 PVR textures; it does not import arbitrary
FBX/glTF assets. These limits are
tracked in [STATUS.md](../STATUS.md); access to the source does not make those missing systems complete.
See [third-person character support](THIRD_PERSON_ASSETS.md) for the local LCS importer, character API and remaining
animation/appearance limitations.

### Playing together

The `Multiplayer` example uses the v15 shared-world and vehicle presentation functions. It puts a **MULTIPLAYER** button on the
game's own pause screen (Esc; or press **F9**), which opens a window with four tabs:

- **Online**: the public games on CTW Online, and joining a private one by its six-letter code. Nothing to set up
  on the router: everything goes through the CTW Online relay. The mod uses the project's service; a group can run
  its own on a free Cloudflare account and set `online=` in `multiplayer.ini` (see [online/](../online/README.md)).
- **Nearby**: games hosted on the same network, found by themselves.
- **Address**: a host's address and UDP port, for virtual networks (Tailscale, ZeroTier, Radmin VPN) or a
  forwarded port.
- **Host**: name the game and host it; it is on the network at once and, with CTW Online, online too (listed
  publicly, or private and joined by its code).

The **Maximum players** slider on Host chooses the room size, including the host: 16 by default, from 2 to a
hard limit of 32. Changes take effect when hosting or restarting. The setting is saved as `max_players=16` in
`mods/Multiplayer/multiplayer.ini`; `CTW_MULTIPLAYER_MAX_PLAYERS=32` overrides it for a shortcut. Larger rooms need
more host upload bandwidth and processing time. The game and relay both enforce the room size.

Everyone sees the others walk, drive, ride and shoot with their names and health over them, and each player as a
lettered dot of their own colour on the radar (A-Z, then AA-AF, matching the player list); hits on another player
are taken by that player's own game (with "was killed by" in the chat), **T** opens the chat and joiners take the
host's time of day and weather. The host owns traffic, parked cars, pedestrians, police and explosions; joiners
receive those same entities and send their damage and driving updates to the host. Occupants share one vehicle
ID and distinct seats, with the driver controlling its motion. Snapshots stream in bounded batches and stale
updates are rejected; explosion and damage retries apply once. Cars spawned by a joiner's mod are assigned a host
ID and adopted without replacing the original car. Police visibility and NPC damage are shared; pursuit and arrest
AI currently follows the host's player and wanted level. Mission progress remains local.
Lights, brake/reverse lamps, indicators, door angles, wheel slip, bike lean and burnout effects follow the driver's
state. Remote vehicles use a short interpolation buffer; passenger cameras and name tags follow the same rendered
vehicle instead of jumping to packet positions. Individual smoke/spark particles are generated locally from the
shared effect state. Tyre trails use accepted source geometry with ordered retries. NPC money/weapon drops and
ambient pickups are shared; the first successful collector receives the reward once and the pickup disappears for
everyone. All players need the updated game and mod: protocol v5 refuses older multiplayer versions.
See the [synchronization coverage and remaining gaps](examples/multiplayer/SYNC.md).

The DS and PSP versions had two-player games over local wireless with six modes (two races, Stash Dash, Defend
the Base, Liberty City Survivor and Gang Bang); the mobile version this port comes from has none of them (only an
unused PDA button), so this mod is free roam together.

A shortcut can start straight into a game: set `CTW_MULTIPLAYER` to `host`, `join <address>` or `online <code>`
(and optionally `CTW_MULTIPLAYER_NAME`, or `CTW_ONLINE_URL` for another CTW Online) before starting the game.
Messages are described in `examples/multiplayer/protocol.h`. A mod can add its own pause-screen buttons with
`add_pause_button` and radar dots with `set_radar_blip` (v13), with `set_radar_blip_label` (v14) for letters. Each
player's state carries the view their game tests "on screen" with (`get_view`); the host sets it on their puppet
(`set_puppet_view`, v16), so cars and people another player can see behave as seen, and nothing appears in front of
them.

## 6. Windows and menus with ctw_ui.h

`include/ctw_ui.h` is optional, plain C and header-only: windows, buttons, check boxes, sliders, option pickers,
tags, notices, scrolling lists, text fields and wrapped text, drawn with the mod API. The mod menu, the Multiplayer
window and the Cheat Example's spawn menu are built with it.

It is the Porter's interface, copied: Kryoto's design tokens (`CTW_UI_BACKGROUND`, `CTW_UI_CARD`, `CTW_UI_PRIMARY`,
`CTW_UI_BORDER`, `CTW_UI_MUTED_FG` and the status colours, from `porter/src/styles.css`) and its components
(`ctw_ui_label`, `ctw_ui_caption`, `ctw_ui_button_ex` with the outline, primary, ghost and danger pills in three
sizes, `ctw_ui_check`, `ctw_ui_tag`, `ctw_ui_notice`, `ctw_ui_card`), in the same CSS pixel sizes and set in the
same typeface. `draw_ui_text` and `ui_text_width` (API v16) draw that typeface; on an older game the same layout
uses the game's font. The earlier calls keep working (a switch is now a check box, and scale 1 text is `text-xs`).

Two things keep windows tidy:

- **Use the sizes it gives.** `ctw_ui_row_h`, `ctw_ui_slider_h`, `ctw_ui_title_h` and `ctw_ui_footer_h` are the
  Porter's heights; `ctw_ui_button_w` sizes a button to its label. Inside a window, keep the card's 24-pixel padding.
- **Windows have a place.** `ctw_ui_side_area` gives a window a rectangle on the right that stays clear of the
  game's clock, its help line and the open mod menu.

```c
#include "ctw_ui.h"
static const CtwApi* api;
static CtwMod* self;         /* both kept from ctw_mod_init */
static CtwUi ui;
static CtwUiScroll list;

static void hud(void* user) {
    ctw_ui_begin(&ui, api);
    CtwUiRect r = ctw_ui_side_area(api, 420.f);                      /* at most 420 pixels wide */
    if (ctw_ui_panel(&ui, r.x, r.y, r.w, r.h, "My window", NULL)) { /* close clicked */ }
    float y = r.y + ctw_ui_title_h(&ui) + 24.f;
    ctw_ui_label(&ui, r.x + 24.f, y, "Actions");
    y += 16.f + 12.f;
    const float bw = ctw_ui_button_w(&ui, CTW_UI_MD, "Click me");
    if (ctw_ui_button_ex(&ui, r.x + 24.f, y, bw, ctw_ui_row_h(&ui), CTW_UI_PRIMARY_BUTTON, CTW_UI_MD, 0, "Click me"))
        api->log(self, "clicked");
    y += ctw_ui_row_h(&ui) + 16.f;
    ctw_ui_scroll_begin(&ui, 1, &list, r.x + 24.f, y, r.w - 48.f, r.y + r.h - ctw_ui_footer_h(&ui) - y, content_height);
    /* draw rows at y - list.pos */
    ctw_ui_scroll_end(&ui);
    ctw_ui_footer(&ui, r.x, r.y, r.w, r.h, CTW_UI_DIM, "F9: close");
}
```

## 7. Sharing a mod

- Zip the mod's folder (`mods/MyMod/`). Players unzip it into their `mods/` folder.
- **Never share files from the game.** Exported textures are the game's artwork: a replacement PNG made from one is
  not yours to share. Layers that only contain your own pixels are fine, and so are replacements you drew yourself.
- Only use artwork you have the right to distribute. Mod DLLs are normal programs: players should only install
  mods they trust.

## 8. Troubleshooting

- **F4 does nothing.** `ModMenu.dll` must be directly in `mods/`, not in a subfolder.
- **A mod is missing from the menu.** It needs its own folder with a `mod.ini`. `mods/log.txt` says what loaded and
  why something failed.
- **"needs a newer game" or ERROR in the menu.** The mod was built for a newer API; update the game.
- **A texture does not change.** Check the number (see section 2) and that the file is a real PNG.

## 9. How it fits together

```text
include/ctw_mod.h       the mod interface (all a mod needs)
include/ctw_types.h     shared gameplay handles, state structs, capabilities and event types
include/ctw_ui.h        optional UI helpers
include/ctw_plugin.h    the game's plugin interface, used by ModMenu.dll only
modmenu/                source of ModMenu.dll
examples/               Enhancements, Cheat Example, Multiplayer and Trumpify
```

The game loads every DLL directly in `mods/` as a *plugin* (`ctw_plugin_init`, see `ctw_plugin.h`). `ModMenu.dll`
is that plugin: it reads `mods/*/mod.ini`, applies each folder's textures, loads its optional DLL and gives it the mod API on top of
the plugin interface. Keep `include/ctw_plugin.h` identical to `port/game/ctw_plugin.h`.
