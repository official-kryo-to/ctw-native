// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
/* Shared C data types. Keep identical to port/game/ctw_types.h. */
#ifndef CTW_TYPES_H
#define CTW_TYPES_H
#include <stdint.h>

/* Runtime vehicle handle, independent of its model id and array index. 0 = invalid.
   Handles expire on removal and are never reused during a game session. */
typedef uint32_t CtwVehicle;

enum CtwVehicleFlags {
    CTW_VEHICLE_DEAD = 1, CTW_VEHICLE_ENGINE_ON = 2, CTW_VEHICLE_PERSISTENT = 4,
    CTW_VEHICLE_BIKE = 8, CTW_VEHICLE_PLAYER = 16, CTW_VEHICLE_PHYSICS = 32
};
enum CtwPlayerFlags { CTW_PLAYER_DEAD = 1, CTW_PLAYER_IN_VEHICLE = 2, CTW_PLAYER_ENTERING_EXITING = 4 };
enum CtwCapabilities {
    CTW_CAP_LIVE_VEHICLES = 1, CTW_CAP_PLAYER_APPEARANCE = 2, CTW_CAP_WORLD_QUERIES = 4,
    CTW_CAP_TRAFFIC = 8, CTW_CAP_RADIO = 16, CTW_CAP_GAME_EVENTS = 32, CTW_CAP_PEDESTRIANS = 64
};

/* Set size = sizeof(your struct) before a get_* call. Undersized outputs are rejected.
   Positions: world units, z up. Velocities: units/second. Headings: degrees CCW from +y.
   Game-owned strings remain valid until their subsystem is reloaded/shut down. */
typedef struct CtwVehicleState {
    uint32_t size;
    CtwVehicle vehicle;
    int32_t model_id;               /* vehicle catalogue id (vehicle_count), not a model resource id */
    float position[3], velocity[3], heading;
    int32_t health;                 /* 0..255; a dead wreck cannot be repaired */
    int32_t palette;                /* 0..26 */
    uint32_t flags;
    int32_t radio_station;
} CtwVehicleState;

typedef struct CtwPlayerState {
    uint32_t size;
    float position[3], velocity[3], heading;
    int32_t body_set, palette_upper, palette_legs;
    uint32_t flags;
    CtwVehicle vehicle;
} CtwPlayerState;

/* A random pedestrian. Ids are never reused in a game session; the list index can change between ticks. */
enum CtwPedFlags { CTW_PED_KNOCKED_DOWN = 1, CTW_PED_MALE = 2 };
typedef struct CtwPedState {
    uint32_t size;
    uint32_t id;
    int32_t ped_type, ped_subtype;  /* pedinfo.bin type (1 civilian, 10 cop, gangs...) and subtype */
    float position[3], heading;
    uint32_t flags;
} CtwPedState;

/* How the picture is drawn (a PC addition). All fields at their neutral value (zero, or one for the scales) is
   the game's own look. */
typedef struct CtwRenderStyle {
    uint32_t size;
    float light_pools;              /* 0..2: street lights light the ground under them at night */
    float headlight_pools;          /* 0..2: car headlights light the road ahead at night */
    float tint[3];                  /* multiplied into the picture; 1, 1, 1 = none */
    float sepia;                    /* 0..1 */
    float saturation;               /* 0..2, 1 = unchanged */
    float contrast;                 /* 0.5..2, 1 = unchanged */
    float brightness;               /* -0.5..0.5, 0 = unchanged */
    float vignette;                 /* 0..1: darker corners */
} CtwRenderStyle;

typedef struct CtwGround {
    uint32_t size;
    float height, normal[3];
    int32_t surface;                /* 0 solid, 2 water */
} CtwGround;

enum CtwGameEventType {
    CTW_EVENT_VEHICLE_SPAWNED = 1, CTW_EVENT_VEHICLE_REMOVED = 2,
    CTW_EVENT_VEHICLE_DESTROYED = 3, CTW_EVENT_PLAYER_ENTERED_VEHICLE = 4,
    CTW_EVENT_PLAYER_EXITED_VEHICLE = 5, CTW_EVENT_RADIO_CHANGED = 6,
    CTW_EVENT_PED_KNOCKED_DOWN = 7   /* vehicle = the car, value = the ped's id */
};
typedef struct CtwGameEvent {
    uint32_t size, type;
    CtwVehicle vehicle;
    int32_t model_id;
    int32_t value;                  /* RADIO_CHANGED: station id; PED_KNOCKED_DOWN: ped id; otherwise 0 */
} CtwGameEvent;
typedef void (*CtwGameEventCallback)(const CtwGameEvent* event, void* user);
/* Rendered character pose. Transforms match the current interpolated frame.
   id=0 for the player; pedestrian ids are stable. Return 1 from the callback only after drawing.
   phases are 0..1 along each CTW sprite cycle; animation ids exclude the body-set offset. */
enum CtwCharacterFlags { CTW_CHARACTER_PLAYER=1, CTW_CHARACTER_ATTACHED=2, CTW_CHARACTER_DEAD=4, CTW_CHARACTER_RIDING=8, CTW_CHARACTER_FLIPPED=16, CTW_CHARACTER_ATTACHMENT_FRAME=32, CTW_CHARACTER_KNOCKED_DOWN=64, CTW_CHARACTER_FALL_FORWARD=128 };
typedef uint32_t CtwCharacterModel;
typedef struct CtwCharacterPose {
    uint32_t size, id, flags;
    int32_t ped_type, body_set, speed_level, upper_animation, legs_animation;
    float position[3], heading, upper_phase, legs_phase;
    /* v8 tail: elapsed simulation time since playOneShot, independent of sprite frame count.
       Read only when size includes this field. Pauses with the game. */
    float one_shot_seconds;
    /* v9 tail. Native right/forward/up, column-major, each axis three floats;
       native upper-body rider anchor. Valid only with ATTACHMENT_FRAME.
       Bone choice/fitting belongs to the replacement mod, not the game.
       At a car's door (animations 6 and 8 opening it, 0xC getting in, 0xE getting out) the basis is the car's own
       and the anchor is where a body stands beside the car for the whole clip: the door's spawn point, or where
       the ped ends up getting out. position still follows CTW's slide between the door and the seat. */
    float attachment_basis[9], attachment_anchor[3];
    int32_t reaction_state; /* -1 locomotion; 7/14 impact, 2 fallen, 5 rising, 1 recovery */
    float reaction_seconds; /* elapsed since impact, survives reaction-state transitions */
    float recovery_seconds; /* elapsed since rising, survives the final recovery state */
    CtwVehicle attachment_vehicle; /* vehicle frame owner; 0 when unattached */
} CtwCharacterPose;
/* Bounds of a skinned clip at an absolute time, in unscaled donor coordinates.
   min/max precede the renderer's floor adjustment. Missing clips return zero. */
typedef struct CtwCharacterBounds {
    uint32_t size;
    float minimum[3], maximum[3], duration;
} CtwCharacterBounds;
typedef int (*CtwCharacterCallback)(const CtwCharacterPose* pose, void* user);

/* Version 13: a puppet is a character a mod moves, such as another player in a multiplayer game. It looks like a
   pedestrian, walks to the position it is given and sits in the vehicle it is given; the game neither moves it on
   its own nor hurts it (take_puppet_damage reports what the player did to it). */
typedef uint32_t CtwPuppet;
enum CtwPuppetFlags { CTW_PUPPET_DEAD = 1, CTW_PUPPET_FIRING = 2 };
typedef struct CtwPuppetState {
    uint32_t size;                  /* sizeof(CtwPuppetState) */
    float position[3];              /* where its feet should be */
    float heading;                  /* degrees, as get_player_heading */
    float velocity[3];              /* units per second, for smooth movement between updates */
    int32_t move;                   /* 0 standing, 1 walking, 2 running, 3 sprinting */
    uint32_t flags;                 /* CtwPuppetFlags */
    CtwVehicle vehicle;             /* the vehicle it drives, 0 on foot */
    int32_t weapon;                 /* the weapon it holds (eWeaponType, 0 fists); FIRING: its gun shoots (harmlessly) */
} CtwPuppetState;

/* Version 14: shared-world replication. IDs belong to the host and remain stable for the session.
   Set size before every call. The transport must authenticate the authority before applying a state. */
enum CtwMultiplayerRole { CTW_MULTIPLAYER_OFF = 0, CTW_MULTIPLAYER_HOST = 1, CTW_MULTIPLAYER_CLIENT = 2 };
typedef struct CtwWorldVehicle {
    uint32_t size, id;
    int32_t model, palette, health;
    uint32_t flags;                  /* CtwVehicleFlags; bit 8 siren, 9..13 damaged flaps, 14..18 detached
                                       parts, 19..20 burst tyres, 21..30 remaining burn timer (game ticks). */
    float position[3], quaternion[4], velocity[3];
} CtwWorldVehicle;
typedef struct CtwWorldPed {
    uint32_t size, id;
    int32_t type, subtype, body, upper, legs, move, health, weapon;
    uint32_t flags;                  /* CtwPuppetFlags */
    float position[3], heading, velocity[3];
    uint32_t vehicle;                /* host vehicle ID, 0 on foot */
    int32_t seat;
} CtwWorldPed;
typedef struct CtwWorldExplosion {
    uint32_t size;
    int32_t type;                    /* 0..11, as Explosion::AddExplosion */
    float position[3], velocity[3], scale;
} CtwWorldExplosion;
/* Version 15: persistent vehicle presentation, independent of physics authority. */
typedef struct CtwVehicleVisual {
    /* flags: engine 1, siren 2, indicators 4/8, hazards 16, rail brake 32.
       controls: brake 2, reverse 4, burnout flames 0x100.
       tyres: front spin/rim-sparks/ground bits 0..2; rear bits 3..5. Angles use native fixed units.
       frame/source retain the originating vehicle's light pattern across differing local handles. */
    uint32_t size, flags, controls, tyres, burnout;
    int32_t steer, bike_lean, bike_pitch, bike_kick;
    uint32_t doors_open, door_angles[5], frame, source;
} CtwVehicleVisual;
/* Accepted tyre contact geometry, in native 1/4096 world units. Strip and sequence identify continuity. */
typedef struct CtwSkidPoint {
    uint32_t size, vehicle, wheel, strip, sequence, hold, owner;
    int32_t position[3], direction[3];
} CtwSkidPoint;
/* Host-assigned pickup identity and native fixed-point world position. */
typedef struct CtwWorldPickup {
    uint32_t size, id;
    int32_t type, amount, position[3];
    uint32_t in_vehicle;
} CtwWorldPickup;
/* The view a game decides "on screen" with (cBaseCam::CanSee): the eye in 1/4096 world units, yaw and pitch in
   1/65536 turns and the screen size its frustum was set up for. */
enum { CTW_TEXT_BOLD = 1, CTW_TEXT_UPPER = 2 };   /* draw_ui_text styles */
typedef struct CtwView {
    uint32_t size;
    int32_t eye[3];
    uint32_t yaw, pitch;
    int32_t width, height;
} CtwView;
#endif
