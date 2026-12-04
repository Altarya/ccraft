#ifndef PLAYER_MOVEMENT_H
#define PLAYER_MOVEMENT_H

#include "physics.h"

#define PM_MAX_PLANES 16

typedef struct PlayerMovementConfig {
    float radius;
    float height;

    float run_speed;
    float walk_speed;
    float sprint_speed;

    float ground_acceleration;
    float air_acceleration;
    float air_speed_cap;

    float friction;
    float stop_speed;
    float surface_friction;

    float gravity;
    float jump_velocity;

    float max_walkable_slope;
    float ground_probe_distance;

    bool auto_bhop;
} PlayerMovementConfig;

typedef struct PlayerMovement {
    b3WorldId world;
    b3QueryFilter query_filter;

    // World position of the capsule's bottom sphere center.
    b3Vec3 position;

    // World-space velocity, in metres per second.
    b3Vec3 velocity;

    // Capsule coordinates relative to position.
    b3Capsule capsule;

    PlayerMovementConfig config;

    bool grounded;
    bool crouching;
    bool surfing;
    bool jump_was_held;

    float current_speed_limit;
} PlayerMovement;

void playerMovementInit(
    PlayerMovement *movement,
    b3WorldId world,
    b3QueryFilter query_filter,
    b3Vec3 position
);

void playerMovementUpdate(
    PlayerMovement *movement,
    float delta_time,
    float move_forward,
    float move_right,
    b3Vec3 camera_forward,
    b3Vec3 camera_right,
    bool jump_held,
    bool jump_pressed,
    bool crouching,
    bool walking,
    bool sprinting
);

void playerMovementSetPosition(
    PlayerMovement *movement,
    b3Vec3 position
);

#endif