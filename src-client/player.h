#ifndef PLAYER_MOVEMENTHED
#define PLAYER_MOVEMENTHED

#include "physics.h"

#define PM_MAX_PLANES 16

typedef enum PlayerTraversalState {
    PLAYER_TRAVERSAL_NORMAL,
    PLAYER_TRAVERSAL_HANGING,
    PLAYER_TRAVERSAL_MANTLING
} PlayerTraversalState;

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

    float step_height;
    float jump_buffer_duration;

    bool auto_bhop;
} PlayerMovementConfig;

typedef struct PlayerMovement {
    b3WorldId world;
    b3QueryFilter query_filter;

    b3Vec3 position;

    b3Vec3 velocity;

    b3Capsule capsule;

    PlayerMovementConfig config;

    bool grounded;
    bool crouching;
    bool prone;
    bool surfing;
    bool jump_was_held;

    float current_speed_limit;
    float jump_buffer_remaining;

    PlayerTraversalState traversal_state;

    b3Vec3 ledge_normal;
    b3Vec3 ledge_target;
    b3Vec3 hang_position;

    b3Vec3 mantle_start;
    b3Vec3 mantle_control1;
    b3Vec3 mantle_control2;
    b3Vec3 mantle_target;

    float mantle_timer;
    float mantle_duration;

    b3Vec3 ground_normal;

    bool was_grounded;
} PlayerMovement;

extern PlayerMovement player;

void playerMovementInit(PlayerMovement *movement, b3WorldId world, b3QueryFilter query_filter, b3Vec3 position);
void playerMovementUpdate(PlayerMovement *movement, float delta_time, float move_forward, float move_right, b3Vec3 camera_forward, b3Vec3 camera_right, bool jump_held, bool jump_pressed, bool crouching, bool walking, bool sprinting, bool prone_toggle);
void playerMovementSetPosition(PlayerMovement *movement, b3Vec3 position);

#endif