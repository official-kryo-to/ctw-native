// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
/*
 * GTA: Chinatown Wars PC port - plugin interface (the game's side of the contract)
 *
 * The game itself has no mod menu. On start it loads every DLL placed directly in its "mods" folder as a plugin
 * and calls ctw_plugin_init with the function table below. The mod menu (ModMenu.dll, from the mod kit) is such a
 * plugin: it finds the mods in mods/<ModName>/ folders and gives them the mod API.
 *
 * This header is shared between the game and the mod kit: keep the copies identical
 * (port/game/ctw_plugin.h and ctw-modkit/include/ctw_plugin.h).
 * Versioning: functions are only ever appended to CtwHostApi; check `size` before using a later addition.
 */
#ifndef CTW_PLUGIN_H
#define CTW_PLUGIN_H

#include <stdint.h>
#include <stddef.h>
#include "ctw_types.h"

#define CTW_PLUGIN_API_VERSION 17
#define CTW_HOST_HAS(api, member) ((api) && (api)->size >= offsetof(CtwHostApi, member) + sizeof((api)->member) && (api)->member)

#ifdef _WIN32
#define CTW_PLUGIN_EXPORT __declspec(dllexport)
#else
#define CTW_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#ifndef CTW_CALLBACK_DEFINED
#define CTW_CALLBACK_DEFINED
typedef void (*CtwCallback)(void* user);
#endif
typedef int (*CtwKeyCallback)(int scancode, void* user);   /* return 1 to swallow the key */

/* Colours are 0xRRGGBBAA. HUD coordinates are pixels, origin top-left of the window. */
typedef struct CtwHostApi {
    uint32_t version;   /* CTW_PLUGIN_API_VERSION of the running game */
    uint32_t size;      /* sizeof(CtwHostApi) in the running game */

    const char* (*mods_dir)(void);                        /* the game's mods folder, with a trailing slash */
    void (*log)(const char* text);                        /* appends a line to mods/log.txt */
    uint32_t (*frame_count)(void);                        /* game frames since start (30 per second) */

    float (*get_time_of_day)(void);                       /* hours, 0..24 */
    void (*set_time_of_day)(float hours);
    int (*get_clock_running)(void);
    void (*set_clock_running)(int running);
    int (*get_weather)(void);                             /* 0..7 */
    void (*set_weather)(int weather);

    void (*get_player_position)(float out_xyz[3]);        /* world units, z up */
    void (*set_player_position)(const float xyz[3]);
    float (*get_player_heading)(void);                    /* degrees, 0 = +y (north), counter-clockwise */

    float (*get_camera_height)(void);
    void (*set_camera_height)(float units);

    /* HUD drawing - only inside an on_draw_hud callback; text uses the game's own font */
    void (*draw_text)(float x, float y, float scale, uint32_t rgba, const char* utf8);
    void (*draw_rect)(float x, float y, float w, float h, uint32_t rgba);
    float (*text_width)(float scale, const char* utf8);
    float (*line_height)(float scale);
    int (*screen_width)(void);
    int (*screen_height)(void);

    int (*override_texture_png)(int resource_id, const char* png_path);   /* 1 = ok */
    void (*restore_texture)(int resource_id);                             /* undo an override */

    int (*key_down)(int scancode);                        /* SDL scancodes */
    int (*key_pressed)(int scancode);                     /* went down since the previous game frame */

    void (*on_tick)(CtwCallback fn, void* user);          /* every game frame */
    void (*on_draw_hud)(CtwCallback fn, void* user);      /* every rendered frame */
    void (*on_key)(CtwKeyCallback fn, void* user);        /* key presses, before the game sees them */
    void (*set_game_input)(int enabled);                  /* 0: the player ignores the keyboard (menus) */

    /* --- version 2 (check `size` before using) --- */
    int (*vehicle_count)(void);                           /* vehicle ids are 0 .. count-1 */
    const char* (*vehicle_name)(int id);                  /* the game's internal name, NULL for a bad id */
    int (*vehicle_spawnable)(int id);                     /* 1 = a car, bike or boat the player can drive */
    int (*spawn_vehicle)(int id);                         /* in front of the player (a boat: open water nearby); 1 = ok */
    void (*set_speed_scale)(float scale);                 /* player speed on foot and in a vehicle, 1 = normal */
    float (*get_speed_scale)(void);
    void (*set_game_speed)(float scale);                  /* simulation speed including the clock, 1 = normal */
    float (*get_game_speed)(void);
    void (*set_free_camera)(int enabled, const float eye_xyz[3], float yaw_deg, float pitch_deg);
    /* Draws a PNG over a rectangle of a game texture; x, y, w, h are fractions (0..1) of the texture.
       restore_texture undoes patches as well as overrides. */
    int (*patch_texture_png)(int resource_id, float x, float y, float w, float h, const char* png_path);

    /* --- version 3: mouse, text input and vehicle pictures. Read input inside on_draw_hud; it is collected
           once per rendered frame. --- */
    void (*get_mouse)(float* x, float* y);                /* HUD pixels */
    int (*mouse_down)(int button);                        /* 0 left, 1 middle, 2 right */
    int (*mouse_clicked)(int button);                     /* pressed since the previous rendered frame */
    float (*mouse_wheel)(void);                           /* notches this frame, + = away from the user */
    void (*set_mouse_captured)(int captured);             /* hide and lock the cursor (mouse look) */
    void (*mouse_delta)(float* dx, float* dy);            /* movement this frame while captured */
    const char* (*text_input)(void);                      /* UTF-8 typed this frame, '\b' = backspace */
    void (*draw_vehicle)(int id, float x, float y, float w, float h, float yaw_deg);   /* the model, in a HUD rectangle */
    void (*set_clip)(float x, float y, float w, float h); /* HUD drawing only inside this rectangle; w <= 0: everywhere */
    void (*get_camera)(float eye_xyz[3], float* yaw_deg, float* pitch_deg);   /* the camera being shown */
    double (*time_seconds)(void);                         /* real time, for smooth movement at any frame rate */
    void (*set_render_distance)(float units);             /* how far the city is loaded around the camera (120+) */
    float (*get_render_distance)(void);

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
    void (*on_game_event)(CtwGameEventCallback fn, void* user); /* queued, delivered on next tick; data valid during callback */
    void (*consume_mouse_wheel)(void); /* inside on_draw_hud: mark this frame's wheel as used by your UI */

    /* --- version 5: camera control for custom cameras. Check version and size. --- */
    /* On foot, WASD moves relative to this yaw (degrees, as get_camera) instead of the game camera's. */
    void (*set_control_yaw)(int enabled, float yaw_deg);
    void (*set_camera_fov)(float degrees);                /* vertical field of view, 20..120; 0 = the game's own */
    /* Nearest static world hit (buildings, props' shapes, ground) on the segment. -1 unavailable/invalid, 0 clear,
       1 hit; *fraction (optional) = 0..1 along the segment. */
    int (*world_line)(const float from[3], const float to[3], float* fraction);
    /* Random pedestrians (version 5): read-only for now. */
    int (*ped_count)(void);
    int (*get_ped_state)(int index, CtwPedState* out);
    float (*get_ped_density)(void);
    int (*set_ped_density)(float scale); /* 0..4; 0 stops new pedestrians, existing ones walk on */
    /* Called at the start of every rendered frame, before the world is drawn (input for the frame is ready).
       Place custom cameras here; positions read here are the interpolated ones the frame shows. No HUD drawing. */
    void (*on_frame_begin)(CtwCallback fn, void* user);
    /* The look of the picture (see CtwRenderStyle); NULL restores the game's own. 0 if the style is invalid. */
    int (*set_render_style)(const CtwRenderStyle* style);
    /* Version 6: world-space explosion shake, interpolated for the current drawn frame. Does not advance
       simulation/RNG. Add once to a custom camera's eye after collision checks; normal game cameras include it. */
    void (*get_camera_shake)(float out_xyz[3]);
    /* Version 7: optional skinned character resources. Load/release on the game thread with a GL context.
       load returns 0 on invalid/missing resources. draw uses normalized phase (0..1), preserves GL state,
       and returns 0 for an unavailable animation/model. Models are released at plugin shutdown.
       on_character_render runs at the character's world draw; return 0 to retain the original sprites. */
    CtwCharacterModel (*load_character_model)(const char* dff, const char* ifp, const char* textures);
    void (*release_character_model)(CtwCharacterModel model);
    int (*draw_character_model)(CtwCharacterModel model, const CtwCharacterPose* pose, float scale, const char* animation, float phase, int loop);
    void (*on_character_render)(CtwCharacterCallback fn, void* user);
    /* Version 8: donor dimensions and absolute animation time. ground_pose
       places the lowest skinned vertex on pose.position.z (fallen bodies).
       Use zero for locomotion, jumping and vehicle attachments. */
    int (*get_character_bounds)(CtwCharacterModel model, const char* animation, float seconds, CtwCharacterBounds* bounds);
    int (*draw_character_model_at_time)(CtwCharacterModel model, const CtwCharacterPose* pose, float scale, const char* animation, float seconds, int loop, int ground_pose);
    /* v9: align an animated bone id to the pose's native attachment anchor and
       full basis. Bone id -1 anchors the rest-pose floor, preserving animated
       vertical motion. Phase is normalized clip time. Requires the v9 pose tail. */
    int (*draw_character_model_attached)(CtwCharacterModel model, const CtwCharacterPose* pose, float scale, const char* animation, float phase, int loop, int bone_id);
    /* Version 10: the player's weapons, by eWeaponType (0 fists .. 24). */
    int (*weapon_type_count)(void);
    const char* (*weapon_name)(int type);            /* the game's name (e_main.gxt), NULL for a bad type */
    int (*weapon_givable)(int type);                 /* 1 = give_weapon accepts it */
    int (*give_weapon)(int type, int ammo);          /* to the player; ammo <= 0: the game's default amount; 1 = ok */
    int (*get_player_weapon)(int* type, int* ammo, int* clip);   /* the held weapon; ammo -1 = infinite; 1 = ok */
    /* The game's weapon picture (the weapon wheel's icon) fitted into the box, HUD pixels; 0 if unavailable. */
    int (*draw_weapon_icon)(int type, float x, float y, float w, float h);
    /* PC aiming (off by default; the original fires along the player's facing): fire at this world point and
       turn the upper body to it. enabled 0 restores the original. */
    void (*set_aim_override)(int enabled, const float target[3]);
    /* The world point under a screen pixel (the drawn camera's ray, static world or the player's height). */
    int (*screen_to_world)(float x, float y, float out[3]);
    /* Version 11: switch the held weapon like the game's next / previous weapon buttons (on foot). 1 = ok. */
    int (*cycle_weapon)(int direction);              /* > 0 next, < 0 previous */
    /* Version 12: PC prop physics. 1: every breakable prop that is hit hard enough to smash comes loose and tumbles
       (hydrants, lamps, signs, benches...) instead of staying in place as in the original; 0 (default) restores the
       original. get_prop_physics returns the current mode. */
    void (*set_prop_physics)(int full);
    int (*get_prop_physics)(void);
    /* Version 13: multiplayer. Puppets (CtwPuppetState) are characters the plugin moves; they last until removed
       (or the game is left) and are never hurt here: take_puppet_damage returns what the player has done to one
       since the last call. spawn_puppet returns 0 on failure. */
    CtwPuppet (*spawn_puppet)(const float xyz[3], float heading, int body_set, int palette_upper, int palette_legs);
    int (*set_puppet_state)(CtwPuppet puppet, const CtwPuppetState* state);
    int (*remove_puppet)(CtwPuppet puppet);
    int (*take_puppet_damage)(CtwPuppet puppet);
    /* The HUD pixel a world point is drawn at; 0 when it is behind the camera. */
    int (*world_to_screen)(const float xyz[3], float out_xy[2]);
    /* The player's health and armour (0..127), how fast he moves on foot (0 standing .. 3 sprinting) and whether he
       holds the fire button (1). */
    int (*get_player_vitals)(int* health, int* armour, int* move, int* firing);
    /* Hurt the player as a shot does (armour first; it can kill). 1 = ok. */
    int (*damage_player)(int amount);
    /* A vehicle's full pose: position, rotation (quaternion x, y, z, w) and velocity. Setting it keeps the vehicle
       under physics with that motion (for vehicles a remote player drives); not the player's own vehicle. */
    int (*get_vehicle_pose)(CtwVehicle vehicle, float xyz[3], float quat[4], float velocity[3]);
    int (*set_vehicle_pose)(CtwVehicle vehicle, const float xyz[3], const float quat[4], const float velocity[3]);
    /* A button on the game's pause screen (Esc), such as Multiplayer: pressing it resumes the game and calls fn.
       Returns its id (0: none); set_pause_button_visible shows or hides it. */
    int (*add_pause_button)(const char* label, CtwCallback fn, void* user);
    void (*set_pause_button_visible)(int id, int visible);
    /* A dot on the radar (another player, say) in colour 0xRRGGBBAA, held at the radar's edge when far away. Setting
       an id again moves it; remove_radar_blip takes it off. Ids are the plugin's own (1..65535). */
    int (*set_radar_blip)(int id, const float xyz[3], uint32_t rgba);
    void (*remove_radar_blip)(int id);
    /* Version 14: host-owned city entities and shared vehicle seats. Index getters return 0 at end.
       Client mode removes local ambient entities and disables their independent simulation/generation.
       OFF releases replicas. Apply/remove functions must only receive authenticated host state. */
    int (*set_multiplayer_world)(int role);
    int (*get_world_vehicle)(int index, CtwWorldVehicle* out);
    int (*set_world_vehicle)(const CtwWorldVehicle* state);
    CtwVehicle (*world_vehicle_handle)(uint32_t id);
    uint32_t (*world_vehicle_id)(CtwVehicle vehicle);
    int (*remove_world_vehicle)(uint32_t id);
    int (*get_world_ped)(int index, CtwWorldPed* out); /* excludes player puppets */
    int (*set_world_ped)(const CtwWorldPed* state);
    int (*remove_world_ped)(uint32_t id);
    int (*take_world_explosion)(CtwWorldExplosion* out); /* drains locally generated effects */
    int (*add_world_explosion)(const CtwWorldExplosion* state); /* replay, without recapture */
    int (*get_player_seat)(void); /* -1 on foot; 0 driver; 1..3 passenger */
    int (*set_player_seat)(CtwVehicle vehicle, int seat); /* authenticated seat assignment; vehicle 0 exits */
    int (*set_puppet_seat)(CtwPuppet puppet, int seat);
    int (*set_radar_blip_label)(int id, const char* label); /* 0..2 ASCII letters/digits; NULL/empty clears */
    int (*take_world_ped_damage)(uint32_t id); /* drains damage dealt locally to an NPC replica */
    int (*damage_world_ped)(uint32_t id, int amount); /* host only; validated transport damage 1..255 */
    int (*vehicle_seat_count)(CtwVehicle vehicle); /* 0 invalid; available seats including the driver */
    int (*adopt_world_vehicle)(CtwVehicle local, uint32_t host_id); /* client: map an existing car to its accepted host ID */
    int (*get_vehicle_visual)(CtwVehicle vehicle, CtwVehicleVisual* out);
    int (*set_vehicle_visual)(CtwVehicle vehicle, const CtwVehicleVisual* state);
    int (*get_puppet_position)(CtwPuppet puppet, float xyz[3]); /* rendered position inside HUD callbacks */
    CtwVehicle (*get_player_vehicle_task)(int* seat); /* enter/exit target, 0 when no task */
    /* This rendered frame, (x, y, w, h) in screen pixels is your UI: a mouse button pressed there is yours, the game
     * does not fire or throw with it until it is released. Call it each frame from on_hud. */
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
    /* version 17 */
    /* 0: the player ignores movement and action input while a camera or tool is in charge. set_game_input(0) is for
     * a keyboard UI and also frees the cursor; this leaves a requested mouse capture in place. */
    void (*set_player_control)(int enabled);
    /* 1 while the cursor is hidden and locked for mouse look. A capture request is not granted while a game panel
     * (pause, radio, weapon wheel, developer menu, a touch minigame) or a window claimed with claim_mouse_rect
     * needs the cursor. */
    int (*mouse_is_captured)(void);
    /* Like draw_character_model_attached with bone -1, but the clip keeps its own root motion: for a clip that
     * carries the body from one place to another (a door clip that steps into the seat). The pose's frame anchor is
     * where the clip starts; the basis is the frame the clip was made in. */
    int (*draw_character_model_root_motion)(CtwCharacterModel model, const CtwCharacterPose* pose, float scale, const char* animation, float phase, int loop);
} CtwHostApi;

/* Exported by a plugin DLL. Return 0 from ctw_plugin_init to stay loaded. */
typedef int (*CtwPluginInitFn)(const CtwHostApi* host);
typedef void (*CtwPluginShutdownFn)(void);

#ifdef __cplusplus
}
#endif

#endif /* CTW_PLUGIN_H */
