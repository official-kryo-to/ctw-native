// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
/*
 * GTA: Chinatown Wars PC port - mod SDK (public interface)
 *
 * This header is all a mod needs. The game's source code is not part of the SDK: mods talk to the game only
 * through the function table below (plain C, so mods can be written in C, C++, or anything that can build a
 * DLL with the C calling convention).
 *
 * A mod is a folder inside the game's "mods" folder:
 *
 *   mods/<ModName>/mod.ini          required: name, author, version, description, optional dll=<file>
 *   mods/<ModName>/<file>.dll       optional: code (exports ctw_mod_init / ctw_mod_shutdown, see below)
 *   mods/<ModName>/textures/N.png   optional: game texture resource N. Opaque PNG: replaces it (any size).
 *                                   PNG with transparency: a layer over it (the game's art shows through).
 *
 * A folder can contain textures, a DLL, or both. Mods are loaded by the mod menu (ModMenu.dll in the game's
 * mods folder); switching them on/off happens in the mod menu (F4) and is remembered in
 * mods/enabled.ini. See README.md in the mod kit for the modding guide.
 *
 * Versioning: the game passes CTW_MOD_API_VERSION in api->version. New functions are only ever appended to the
 * end of CtwApi, so a mod built against an older header keeps working. Check api->size before using a function
 * that was added later than the version you need.
 */
#ifndef CTW_MOD_H
#define CTW_MOD_H

#include <stdint.h>
#include <stddef.h>
#include "ctw_types.h"

#define CTW_MOD_API_VERSION 17
#define CTW_MOD_HAS(api, member) ((api) && (api)->size >= offsetof(CtwApi, member) + sizeof((api)->member) && (api)->member)

#ifdef _WIN32
#define CTW_MOD_EXPORT __declspec(dllexport)
#else
#define CTW_MOD_EXPORT __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CtwMod CtwMod;   /* opaque handle identifying the calling mod */

#ifndef CTW_CALLBACK_DEFINED
#define CTW_CALLBACK_DEFINED
typedef void (*CtwCallback)(void* user);
#endif
typedef int (*CtwKeyCallback)(int scancode, void* user);   /* return 1 to swallow the key */
typedef void (*CtwEnabledCallback)(int enabled, void* user);

/* Colours are 0xRRGGBBAA. HUD coordinates are pixels, origin top-left of the window. */
typedef struct CtwApi {
    uint32_t version;   /* CTW_MOD_API_VERSION of the running game */
    uint32_t size;      /* sizeof(CtwApi) in the running game */

    /* --- general ------------------------------------------------------------------------------------- */
    void (*log)(CtwMod* mod, const char* text);           /* writes to the game log (mods/log.txt) */
    const char* (*mod_dir)(CtwMod* mod);                  /* this mod's folder, with a trailing slash */
    uint32_t (*frame_count)(void);                        /* game frames since start (30 per second) */

    /* --- time of day / weather ------------------------------------------------------------------------- */
    float (*get_time_of_day)(void);                       /* hours, 0..24 */
    void (*set_time_of_day)(float hours);
    int (*get_clock_running)(void);
    void (*set_clock_running)(int running);
    int (*get_weather)(void);                             /* 0..7 */
    void (*set_weather)(int weather);

    /* --- player ----------------------------------------------------------------------------------------- */
    void (*get_player_position)(float out_xyz[3]);        /* world units, z up */
    void (*set_player_position)(const float xyz[3]);
    float (*get_player_heading)(void);                    /* degrees, 0 = +y (north) */

    /* --- camera ----------------------------------------------------------------------------------------- */
    float (*get_camera_height)(void);                     /* follow-camera height above the player */
    void (*set_camera_height)(float units);

    /* --- mod menu (F4): options appear under this mod's name ------------------------------------------ */
    void (*menu_add_toggle)(CtwMod* mod, const char* label, int* value);
    void (*menu_add_slider)(CtwMod* mod, const char* label, float* value, float min, float max, float step);
    void (*menu_add_button)(CtwMod* mod, const char* label, CtwCallback fn, void* user);

    /* --- events ------------------------------------------------------------------------------------------ */
    void (*on_tick)(CtwMod* mod, CtwCallback fn, void* user);       /* every game frame (30 per second) */
    void (*on_draw_hud)(CtwMod* mod, CtwCallback fn, void* user);   /* every rendered frame, HUD drawing allowed */

    /* --- HUD drawing (only inside an on_draw_hud callback) ------------------------------------------- */
    void (*draw_text)(float x, float y, float scale, uint32_t rgba, const char* utf8);
    void (*draw_rect)(float x, float y, float w, float h, uint32_t rgba);
    int (*screen_width)(void);
    int (*screen_height)(void);

    /* --- assets ----------------------------------------------------------------------------------------- */
    int (*override_texture_png)(CtwMod* mod, int resource_id, const char* png_path);   /* 1 = ok */

    /* --- input (SDL scancodes: https://wiki.libsdl.org/SDL2/SDL_Scancode) ----------------------------- */
    int (*key_down)(int scancode);                        /* held right now */
    int (*key_pressed)(int scancode);                     /* went down since the previous game frame */

    /* --- version 2 (check api->size before using) ------------------------------------------------------ */
    void (*on_key)(CtwMod* mod, CtwKeyCallback fn, void* user);     /* key presses; return 1 to take the key */
    void (*set_game_input)(int enabled);                  /* 0: the player ignores the keyboard (your own UI) */
    float (*text_width)(float scale, const char* utf8);
    float (*line_height)(float scale);

    int (*vehicle_count)(void);                           /* vehicle ids are 0 .. count-1 */
    const char* (*vehicle_name)(int id);                  /* the game's internal name, NULL for a bad id */
    int (*vehicle_spawnable)(int id);                     /* 1 = a car, bike or boat the player can drive */
    int (*spawn_vehicle)(int id);                         /* in front of the player (or their vehicle; a boat: open water nearby); 1 = ok */

    void (*set_speed_scale)(float scale);                 /* player speed on foot and in a vehicle, 1 = normal */
    float (*get_speed_scale)(void);
    void (*set_game_speed)(float scale);                  /* simulation speed including the clock, 1 = normal */
    float (*get_game_speed)(void);

    /* Replaces the game camera while enabled; call every frame with the pose you want. Angles in degrees:
       yaw 0 = looking along +y (north), pitch negative = looking down. */
    void (*set_free_camera)(int enabled, const float eye_xyz[3], float yaw_deg, float pitch_deg);
    /* Draws a PNG over a rectangle of a game texture (x, y, w, h are fractions 0..1 of the texture). Undone when the
       mod is switched off. Transparent PNG pixels keep the game's artwork. */
    int (*patch_texture_png)(CtwMod* mod, int resource_id, float x, float y, float w, float h, const char* png_path);

    /* --- version 3: mouse, text input, clipping, vehicle pictures (see ctw_ui.h for ready-made widgets) ----- */
    /* Input is collected once per rendered frame: read it inside an on_draw_hud callback. */
    void (*get_mouse)(float* x, float* y);                /* HUD pixels */
    int (*mouse_down)(int button);                        /* 0 left, 1 middle, 2 right */
    int (*mouse_clicked)(int button);                     /* pressed since the previous rendered frame */
    float (*mouse_wheel)(void);                           /* notches this frame, + = away from the user */
    void (*set_mouse_captured)(int captured);             /* hide and lock the cursor for mouse look */
    void (*mouse_delta)(float* dx, float* dy);            /* movement this frame while captured */
    const char* (*text_input)(void);                      /* UTF-8 typed this frame, '\b' = backspace */
    void (*draw_vehicle)(int id, float x, float y, float w, float h, float yaw_deg);   /* a vehicle picture */
    void (*set_clip)(float x, float y, float w, float h); /* HUD drawing only inside this rectangle; w <= 0 = off */
    void (*get_camera)(float eye_xyz[3], float* yaw_deg, float* pitch_deg);   /* the camera being shown */
    int (*menu_is_open)(void);                            /* the F4 mod menu is showing (it uses the mouse) */
    double (*time_seconds)(void);                         /* real time, for smooth movement at any frame rate */
    void (*set_render_distance)(float units);             /* how far the city is loaded around the camera (120+) */
    float (*get_render_distance)(void);                   /* the game's own is 120 */

    /* --- version 4: gameplay. Check version, size and get_capabilities. Mutations return
       1 on success, 0 for invalid data/handles or an unavailable subsystem. Spawn returns 0 on failure.
       Call on the game thread, in callbacks. Positions must be finite within +/-32768 units,
       velocity components within +/-512 units/s. State getters require out->size. --- */
    uint32_t (*get_capabilities)(void);
    int (*live_vehicle_count)(void);
    CtwVehicle (*live_vehicle_at)(int index);
    int (*get_vehicle_state)(CtwVehicle vehicle, CtwVehicleState* out);
    CtwVehicle (*spawn_vehicle_at)(int model_id, const float xyz[3], float heading, int palette);
    int (*remove_vehicle)(CtwVehicle vehicle); /* refuses occupied cars and active enter/exit targets */
    int (*set_vehicle_transform)(CtwVehicle vehicle, const float xyz[3], float heading); /* upright, stops motion */
    int (*set_vehicle_velocity)(CtwVehicle vehicle, const float xyz[3]); /* detaches traffic's rail controller */
    int (*set_vehicle_palette)(CtwVehicle vehicle, int palette);
    int (*set_vehicle_persistent)(CtwVehicle vehicle, int persistent); /* bypass distance cleanup */
    int (*set_vehicle_engine)(CtwVehicle vehicle, int running);
    int (*set_vehicle_door)(CtwVehicle vehicle, int seat, int open); /* seats 0..3 */
    int (*damage_vehicle)(CtwVehicle vehicle, int amount); /* original damage/fire/death behavior */
    int (*repair_vehicle)(CtwVehicle vehicle); /* living cars only; clears smoke/fire */
    int (*get_player_state)(CtwPlayerState* out);
    int (*set_player_heading)(float heading); /* on foot, outside enter/exit animations */
    int (*set_player_appearance)(int body_set, int palette_upper, int palette_legs);
    int (*player_enter_vehicle)(CtwVehicle vehicle); /* starts normal animation; within 10 units */
    int (*player_exit_vehicle)(void); /* starts normal exit/braking; rejects excessive speed */
    int (*get_ground)(const float xyz[3], CtwGround* out);
    int (*line_hits_world_boxes)(const float from[3], const float to[3]); /* -1 unavailable/invalid, 0 clear, 1 hit; boxes only */
    float (*get_traffic_density)(void);
    int (*set_traffic_density)(float scale); /* 0..4; 0 stops new moving traffic, existing cars continue */
    int (*radio_station_count)(void); /* includes radio off */
    const char* (*radio_station_name)(int station);
    int (*radio_station_available)(int station);
    int (*get_radio_station)(void);
    int (*set_radio_station)(int station); /* requires a car with a radio */
    int (*get_radio_volume)(void); /* 0..10 */
    int (*set_radio_volume)(int volume);
    void (*on_game_event)(CtwMod* mod, CtwGameEventCallback fn, void* user); /* enabled mods only; queued, next tick; data valid during callback */
    void (*consume_mouse_wheel)(void); /* inside on_draw_hud: mark this frame's wheel as used by your UI */
    void (*on_enabled_changed)(CtwMod* mod, CtwEnabledCallback fn, void* user); /* toggled in F4; called even when disabling, for cleanup */

    /* --- version 5: custom cameras, saved settings and more menu items. The three camera functions need a
       version 5 game: check them with CTW_MOD_HAS (they are NULL on an older game). --- */
    /* On foot, WASD moves relative to this yaw (degrees, as get_camera) instead of the game camera's. Turn it off
       when your camera stops. */
    void (*set_control_yaw)(int enabled, float yaw_deg);
    void (*set_camera_fov)(float degrees);                /* vertical field of view, 20..120; 0 = the game's own */
    /* Nearest static world hit (buildings, street furniture shapes, ground) on a segment of at most 256 units.
       -1 unavailable/invalid, 0 clear, 1 hit; *fraction (optional) = 0..1 along the segment. */
    int (*world_line)(const float from[3], const float to[3], float* fraction);
    /* Numbers kept between game sessions in this mod's folder (settings.ini). Keys: letters, digits, '_' and '.'. */
    float (*get_setting)(CtwMod* mod, const char* key, float fallback);
    void (*set_setting)(CtwMod* mod, const char* key, float value);
    /* A row that steps through `count` options (the strings are copied); *value is the chosen index. */
    void (*menu_add_choice)(CtwMod* mod, const char* label, int* value, const char* const* options, int count);
    void (*menu_add_label)(CtwMod* mod, const char* text);  /* a heading between this mod's options */
    /* Random pedestrians (version 5): read-only for now. */
    int (*ped_count)(void);
    int (*get_ped_state)(int index, CtwPedState* out);
    float (*get_ped_density)(void);
    int (*set_ped_density)(float scale); /* 0..4; 0 stops new pedestrians, existing ones walk on */
    /* Called at the start of every rendered frame, before the world is drawn (input for the frame is ready).
       Place custom cameras here; positions read here are the interpolated ones the frame shows. No HUD drawing. */
    void (*on_frame_begin)(CtwMod* mod, CtwCallback fn, void* user);
    /* The look of the picture: light pools, colour grade (see CtwRenderStyle). NULL restores the game's own. */
    int (*set_render_style)(const CtwRenderStyle* style);
    /* Version 6: the game's explosion-shake offset in world units, interpolated for this drawn frame.
       Read in on_frame_begin; add once to a custom eye after wall/ground checks. Reading does not consume
       random numbers. Do not add to get_camera's normal game view, which already includes shake. */
    void (*get_camera_shake)(float out_xyz[3]);
    /* Version 7: optional skinned character resources. Load/release on the game thread with a GL context.
       load returns 0 on invalid/missing resources. draw uses normalized phase (0..1), preserves GL state,
       and returns 0 for an unavailable animation/model. Models are released at plugin shutdown.
       on_character_render runs at the character's world draw; return 0 to retain the original sprites. */
    CtwCharacterModel (*load_character_model)(const char* dff, const char* ifp, const char* textures);
    void (*release_character_model)(CtwCharacterModel model);
    int (*draw_character_model)(CtwCharacterModel model, const CtwCharacterPose* pose, float scale, const char* animation, float phase, int loop);
    void (*on_character_render)(CtwMod* mod, CtwCharacterCallback fn, void* user);
    /* Version 8: donor dimensions and absolute animation time. ground_pose
       places the lowest skinned vertex on pose.position.z (fallen bodies).
       Use zero for locomotion, jumping and vehicle attachments. */
    int (*get_character_bounds)(CtwCharacterModel model, const char* animation, float seconds, CtwCharacterBounds* bounds);
    int (*draw_character_model_at_time)(CtwCharacterModel model, const CtwCharacterPose* pose, float scale, const char* animation, float seconds, int loop, int ground_pose);
    /* v9: native frame attachment; same semantics as the host function. */
    int (*draw_character_model_attached)(CtwCharacterModel model, const CtwCharacterPose* pose, float scale, const char* animation, float phase, int loop, int bone_id);
    /* Version 10: the player's weapons, by eWeaponType (0 fists .. 24). */
    int (*weapon_type_count)(void);
    const char* (*weapon_name)(int type);            /* the game's name, NULL for a bad type */
    int (*weapon_givable)(int type);                 /* 1 = give_weapon accepts it */
    int (*give_weapon)(int type, int ammo);          /* to the player; ammo <= 0: the game's default amount; 1 = ok */
    int (*get_player_weapon)(int* type, int* ammo, int* clip);   /* the held weapon; ammo -1 = infinite; 1 = ok */
    int (*draw_weapon_icon)(int type, float x, float y, float w, float h);   /* the game's weapon picture; 0 = none */
    void (*set_aim_override)(int enabled, const float target[3]);   /* PC aiming: fire at this world point */
    int (*screen_to_world)(float x, float y, float out[3]);        /* the world point under a screen pixel */
    /* --- version 11 ------------------------------------------------------------------------------------- */
    int (*cycle_weapon)(int direction);   /* the next (> 0) or previous (< 0) weapon, on foot; 1 = ok */
    /* --- version 12 ------------------------------------------------------------------------------------- */
    void (*set_prop_physics)(int full);   /* 1: hit props come loose and tumble; 0: the original (default) */
    int (*get_prop_physics)(void);
    /* --- version 13: multiplayer ------------------------------------------------------------------------ */
    /* Puppets are characters your mod moves, such as other players (see CtwPuppetState in ctw_types.h). They
       walk to the position you give, sit in the vehicle you give and stay until removed; the game never hurts
       them, but take_puppet_damage returns what the player did to one since you last asked. */
    CtwPuppet (*spawn_puppet)(const float xyz[3], float heading, int body_set, int palette_upper, int palette_legs);
    int (*set_puppet_state)(CtwPuppet puppet, const CtwPuppetState* state);
    int (*remove_puppet)(CtwPuppet puppet);
    int (*take_puppet_damage)(CtwPuppet puppet);
    int (*world_to_screen)(const float xyz[3], float out_xy[2]);   /* HUD pixels; 0 = behind the camera */
    int (*get_player_vitals)(int* health, int* armour, int* move, int* firing); /* 0..127, 0..127, 0..3 sprinting, fire held */
    int (*damage_player)(int amount);                               /* armour first, can kill; 1 = ok */
    /* position, rotation (quaternion x, y, z, w) and velocity; set: not the player's own vehicle */
    int (*get_vehicle_pose)(CtwVehicle vehicle, float xyz[3], float quat[4], float velocity[3]);
    int (*set_vehicle_pose)(CtwVehicle vehicle, const float xyz[3], const float quat[4], const float velocity[3]);
    /* A button on the game's own pause screen (Esc), shown while your mod is on: pressing it resumes the game and
       calls fn. Use it for things that belong to the game rather than to cheats, such as a multiplayer menu. */
    void (*add_pause_button)(CtwMod* mod, const char* label, CtwCallback fn, void* user);
    /* A dot on the radar in colour 0xRRGGBBAA (other players, places), held at the radar's edge when far away; set
       it again to move it. Your mod's dots go when it is switched off. Ids are your own (1..65535). */
    void (*set_radar_blip)(CtwMod* mod, int id, const float xyz[3], uint32_t rgba);
    void (*remove_radar_blip)(CtwMod* mod, int id);
    /* --- version 14: host-owned city entities and shared vehicle seats ---------------------------------- */
    /* See CtwWorldVehicle/Ped/Explosion in ctw_types.h. Client mode disables independent ambient simulation;
       OFF releases replicas. Apply/remove functions must only receive authenticated host state. */
    int (*set_multiplayer_world)(int role);
    int (*get_world_vehicle)(int index, CtwWorldVehicle* out);
    int (*set_world_vehicle)(const CtwWorldVehicle* state);
    CtwVehicle (*world_vehicle_handle)(uint32_t id);
    uint32_t (*world_vehicle_id)(CtwVehicle vehicle);
    int (*remove_world_vehicle)(uint32_t id);
    int (*get_world_ped)(int index, CtwWorldPed* out);
    int (*set_world_ped)(const CtwWorldPed* state);
    int (*remove_world_ped)(uint32_t id);
    int (*take_world_explosion)(CtwWorldExplosion* out);
    int (*add_world_explosion)(const CtwWorldExplosion* state);
    int (*get_player_seat)(void); /* -1 on foot, 0 driver, 1..3 passenger */
    int (*set_player_seat)(CtwVehicle vehicle, int seat); /* authenticated assignment; vehicle 0 exits */
    int (*set_puppet_seat)(CtwPuppet puppet, int seat);
    /* Label an existing dot: 0..2 ASCII letters/digits, lowercase becomes uppercase; NULL/empty clears. */
    void (*set_radar_blip_label)(CtwMod* mod, int id, const char* label);
    int (*take_world_ped_damage)(uint32_t id);
    int (*damage_world_ped)(uint32_t id, int amount);
    int (*vehicle_seat_count)(CtwVehicle vehicle); /* 0 invalid; available seats including the driver */
    int (*adopt_world_vehicle)(CtwVehicle local, uint32_t host_id); /* client: map an existing car to its accepted host ID */
    int (*get_vehicle_visual)(CtwVehicle vehicle, CtwVehicleVisual* out);
    int (*set_vehicle_visual)(CtwVehicle vehicle, const CtwVehicleVisual* state);
    int (*get_puppet_position)(CtwPuppet puppet, float xyz[3]);
    CtwVehicle (*get_player_vehicle_task)(int* seat);
    /* This rendered frame, (x, y, w, h) in screen pixels is your UI: a mouse button pressed there is yours and does
     * not fire or throw in the game until it is released. ctw_ui_panel claims its window for you. */
    void (*claim_mouse_rect)(float x, float y, float w, float h);
    int (*take_world_skid)(CtwSkidPoint* out);
    int (*add_world_skid)(const CtwSkidPoint* point);
    int (*get_world_pickup)(int index, CtwWorldPickup* out);
    int (*set_world_pickup)(const CtwWorldPickup* state);
    int (*remove_world_pickup)(uint32_t id);
    uint32_t (*take_world_pickup_claim)(void);
    int (*claim_world_pickup)(uint32_t id, const int32_t position[3], int in_vehicle, CtwWorldPickup* out);
    int (*grant_world_pickup)(const CtwWorldPickup* state);
    int (*take_puppet_world_damage)(CtwPuppet puppet);
    /* The view this game's on-screen tests use. A host also tests another player's view (set on their puppet;
     * NULL forgets it): cars and people one of them can see behave as seen, and nothing appears in their sight. */
    int (*get_view)(CtwView* out);
    int (*set_puppet_view)(CtwPuppet puppet, const CtwView* view);
    /* The interface typeface (Kryoto's, as the Porter is set): px is the font size in pixels, tracking the letter
     * spacing in em, style CTW_TEXT_BOLD | CTW_TEXT_UPPER. y is the top of a line box 1.5 px high. */
    void (*draw_ui_text)(float x, float y, float px, float tracking_em, int style, uint32_t rgba, const char* utf8);
    float (*ui_text_width)(float px, float tracking_em, int style, const char* utf8);
    /* --- version 17: check with CTW_MOD_HAS --- */
    /* 0: the player ignores movement and action input while your camera or tool is in charge (a fly-around camera).
     * set_game_input(0) is for your keyboard UI and also frees the cursor; this keeps your mouse capture. Each mod
     * has its own request: the player moves only when no enabled mod has it off. */
    void (*set_player_control)(int enabled);
    /* 1 while your mouse look is in effect: the cursor is hidden and locked, and no other mod's camera has the view.
     * It is 0 while a game panel, a mod window or the mod menu needs the cursor: do not turn, zoom or read held
     * camera keys then. */
    int (*mouse_is_captured)(void);
    /* Like draw_character_model_attached with bone -1, but the clip keeps its own root motion: for a clip that
     * carries the body from one place to another (a door clip that steps into the seat). The pose's frame anchor is
     * where the clip starts; the basis is the frame the clip was made in. */
    int (*draw_character_model_root_motion)(CtwCharacterModel model, const CtwCharacterPose* pose, float scale, const char* animation, float phase, int loop);
} CtwApi;

/*
 * Exported by the mod DLL:
 *   ctw_mod_init      called once after loading; keep `api` and `mod`, register menu items and events here.
 *                     Return 0 on success, anything else to refuse loading.
 *   ctw_mod_shutdown  optional; called before the game exits or the mod is unloaded.
 */
typedef int (*CtwModInitFn)(CtwMod* mod, const CtwApi* api);
typedef void (*CtwModShutdownFn)(void);

#ifdef __cplusplus
}
#endif

#endif /* CTW_MOD_H */
