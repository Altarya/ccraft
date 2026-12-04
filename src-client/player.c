
#include "player.h"

#include <float.h>
#include <math.h>
#include <string.h>

/*
 * Project Borealis / HL2-style movement.
 *
 * Coordinate system:
 *   X = right
 *   Y = up
 *   Z = forward/back
 *
 * Units:
 *   metres, seconds, metres/second
 */

#define PM_EPSILON                 0.0001f
#define PM_STANDING_HEIGHT         1.3716f
#define PM_CROUCHING_HEIGHT        0.9144f
#define PM_STAND_CLEARANCE_MARGIN  0.01f

#define PM_PI 3.14159265358979323846f

typedef struct PMContactContext {
    b3CollisionPlane planes[PM_MAX_PLANES];
    int count;
} PMContactContext;

typedef struct PMOverlapContext {
    bool blocked;
} PMOverlapContext;

/* ---------------------------------------------------------
 * Vector helpers
 * --------------------------------------------------------- */

static b3Vec3 pmVec3(float x, float y, float z)
{
    return (b3Vec3){x, y, z};
}

static b3Vec3 pmAdd(b3Vec3 a, b3Vec3 b)
{
    return pmVec3(
        a.x + b.x,
        a.y + b.y,
        a.z + b.z
    );
}

static b3Vec3 pmSub(b3Vec3 a, b3Vec3 b)
{
    return pmVec3(
        a.x - b.x,
        a.y - b.y,
        a.z - b.z
    );
}

static b3Vec3 pmScale(b3Vec3 v, float s)
{
    return pmVec3(
        v.x * s,
        v.y * s,
        v.z * s
    );
}

static float pmDot(b3Vec3 a, b3Vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static float pmLengthSquared(b3Vec3 v)
{
    return pmDot(v, v);
}

static float pmLength(b3Vec3 v)
{
    return sqrtf(pmLengthSquared(v));
}

static b3Vec3 pmNormalize(b3Vec3 v)
{
    float length = pmLength(v);

    if (length < PM_EPSILON) {
        return pmVec3(0.0f, 0.0f, 0.0f);
    }

    return pmScale(v, 1.0f / length);
}

static b3Vec3 pmHorizontal(b3Vec3 v)
{
    return pmVec3(v.x, 0.0f, v.z);
}

static float pmClamp(float value, float min, float max)
{
    if (value < min) return min;
    if (value > max) return max;

    return value;
}

static b3Vec3 pmClampLength(b3Vec3 v, float max_length)
{
    float length = pmLength(v);

    if (length > max_length && length > PM_EPSILON) {
        return pmScale(v, max_length / length);
    }

    return v;
}

/* ---------------------------------------------------------
 * Collision queries
 * --------------------------------------------------------- */

static bool pmCollectPlanes(
    b3ShapeId shape,
    const b3PlaneResult *results,
    int plane_count,
    void *context
)
{
    (void)shape;

    PMContactContext *contacts = context;

    for (int i = 0; i < plane_count; ++i) {
        if (contacts->count >= PM_MAX_PLANES) {
            return false;
        }

        b3CollisionPlane *plane =
            &contacts->planes[contacts->count++];

        plane->plane = results[i].plane;
        plane->pushLimit = FLT_MAX;
        plane->push = 0.0f;
        plane->clipVelocity = true;
    }

    return true;
}

static void pmGetContacts(
    PlayerMovement *movement,
    PMContactContext *contacts,
    bool ground_probe
)
{
    memset(contacts, 0, sizeof(*contacts));

    b3Capsule capsule = movement->capsule;

    if (ground_probe) {
        capsule.center1.y -=
            movement->config.ground_probe_distance;

        capsule.center2.y -=
            movement->config.ground_probe_distance;
    }

    b3World_CollideMover(
        movement->world,
        movement->position,
        &capsule,
        movement->query_filter,
        pmCollectPlanes,
        contacts
    );
}

/* ---------------------------------------------------------
 * Ground detection
 * --------------------------------------------------------- */

static bool pmFindGround(
    PlayerMovement *movement,
    PMContactContext *contacts
)
{
    const float min_ground_normal = cosf(
        movement->config.max_walkable_slope *
        (PM_PI / 180.0f)
    );

    bool grounded = false;
    bool surfing = false;

    for (int i = 0; i < contacts->count; ++i) {
        b3Vec3 normal =
            contacts->planes[i].plane.normal;

        float up_dot = pmDot(
            normal,
            pmVec3(0.0f, 1.0f, 0.0f)
        );

        if (up_dot >= min_ground_normal) {
            grounded = true;
        } else if (up_dot > 0.01f) {
            surfing = true;
        }
    }

    movement->surfing = surfing && !grounded;

    return grounded;
}

/* ---------------------------------------------------------
 * Crouching / standing clearance
 * --------------------------------------------------------- */

static bool pmOverlapCallback(
    b3ShapeId shape,
    void *context
)
{
    (void)shape;

    PMOverlapContext *overlap = context;

    overlap->blocked = true;

    // Stop querying as soon as an obstruction is found.
    return false;
}

static bool pmCanStand(PlayerMovement *movement)
{
    /*
     * Construct the standing capsule without modifying
     * the actual movement capsule.
     *
     * The capsule is anchored at the same lower endpoint,
     * so standing does not move the player's feet.
     */
    b3Capsule standing = movement->capsule;

    standing.center2.y =
        PM_STANDING_HEIGHT -
        movement->config.radius * 2.0f;

    /*
     * Shrink the query radius slightly.
     *
     * This prevents ordinary touching contacts, especially
     * with the floor and nearby walls, from being treated
     * as obstructions.
     */
    standing.radius = fmaxf(
        0.0f,
        standing.radius - PM_STAND_CLEARANCE_MARGIN
    );

    b3Vec3 points[2] = {
        standing.center1,
        standing.center2
    };

    b3ShapeProxy proxy = {
        .points = points,
        .count = 2,
        .radius = standing.radius
    };

    PMOverlapContext overlap = {0};

    b3World_OverlapShape(
        movement->world,
        movement->position,
        &proxy,
        movement->query_filter,
        pmOverlapCallback,
        &overlap
    );

    return !overlap.blocked;
}

static void pmUpdateCrouching(
    PlayerMovement *movement,
    bool crouching
)
{
    if (crouching) {
        movement->crouching = true;
    } else if (movement->crouching) {
        /*
         * The player is currently crouching and wants
         * to stand. Only allow it if the standing capsule
         * has sufficient clearance.
         */
        movement->crouching = !pmCanStand(movement);
    }

    float target_height = movement->crouching
        ? PM_CROUCHING_HEIGHT
        : PM_STANDING_HEIGHT;

    movement->capsule.center2.y =
        target_height -
        movement->config.radius * 2.0f;
}

/* ---------------------------------------------------------
 * Friction
 * --------------------------------------------------------- */

static void pmApplyFriction(
    PlayerMovement *movement,
    float delta_time
)
{
    b3Vec3 horizontal =
        pmHorizontal(movement->velocity);

    float speed = pmLength(horizontal);

    if (speed < PM_EPSILON) {
        movement->velocity.x = 0.0f;
        movement->velocity.z = 0.0f;
        return;
    }

    float control = fmaxf(
        speed,
        movement->config.stop_speed
    );

    float drop =
        control *
        movement->config.friction *
        movement->config.surface_friction *
        delta_time;

    float new_speed = fmaxf(0.0f, speed - drop);

    float scale = new_speed / speed;

    movement->velocity.x *= scale;
    movement->velocity.z *= scale;
}

/* ---------------------------------------------------------
 * Source-style acceleration
 * --------------------------------------------------------- */

static void pmAccelerate(
    PlayerMovement *movement,
    b3Vec3 wish_direction,
    float wish_speed,
    float acceleration,
    float delta_time,
    bool air
)
{
    if (wish_speed <= PM_EPSILON) {
        return;
    }

    float current_speed = pmDot(
        pmHorizontal(movement->velocity),
        wish_direction
    );

    float target_speed = wish_speed;

    /*
     * Air speed cap limits the speed gained along the
     * input direction, not total horizontal velocity.
     */
    if (air) {
        target_speed = fminf(
            target_speed,
            movement->config.air_speed_cap
        );
    }

    float add_speed = target_speed - current_speed;

    if (add_speed <= 0.0f) {
        return;
    }

    float acceleration_speed =
        acceleration *
        wish_speed *
        movement->config.surface_friction *
        delta_time;

    acceleration_speed = fminf(
        acceleration_speed,
        add_speed
    );

    movement->velocity = pmAdd(
        movement->velocity,
        pmScale(wish_direction, acceleration_speed)
    );
}

/* ---------------------------------------------------------
 * Jumping
 * --------------------------------------------------------- */

static void pmJump(PlayerMovement *movement)
{
    /*
     * Preserve horizontal velocity for bunnyhopping.
     */
    movement->velocity.y =
        movement->config.jump_velocity;

    movement->grounded = false;
    movement->surfing = false;
}

/* ---------------------------------------------------------
 * Capsule movement
 * --------------------------------------------------------- */

static void pmMoveCapsule(
    PlayerMovement *movement,
    float delta_time
)
{
    b3Vec3 translation = pmScale(
        movement->velocity,
        delta_time
    );

    /*
     * Sweep the capsule through the world.
     */
    float fraction = b3World_CastMover(
        movement->world,
        movement->position,
        &movement->capsule,
        translation,
        movement->query_filter,
        NULL,
        NULL
    );

    fraction = pmClamp(fraction, 0.0f, 1.0f);

    movement->position = pmAdd(
        movement->position,
        pmScale(translation, fraction)
    );

    /*
     * Collect collision planes at the new position.
     */
    PMContactContext contacts;

    pmGetContacts(
        movement,
        &contacts,
        false
    );

    if (contacts.count > 0) {
        /*
         * Resolve remaining overlap.
         */
        b3PlaneSolverResult result = b3SolvePlanes(
            pmVec3(0.0f, 0.0f, 0.0f),
            contacts.planes,
            contacts.count
        );

        movement->position = pmAdd(
            movement->position,
            result.delta
        );

        /*
         * Clip velocity against collision planes.
         */
        movement->velocity = b3ClipVector(
            movement->velocity,
            contacts.planes,
            contacts.count
        );
    }

    /*
     * Recheck ground state after movement.
     */
    pmGetContacts(
        movement,
        &contacts,
        true
    );

    movement->grounded = pmFindGround(
        movement,
        &contacts
    );

    /*
     * A player moving upward must not be considered
     * grounded just because the short ground probe still
     * reaches the floor.
     */
    if (movement->velocity.y > PM_EPSILON) {
        movement->grounded = false;
    }

    /*
     * Stop downward velocity when grounded.
     */
    if (movement->grounded && movement->velocity.y < 0.0f) {
        movement->velocity.y = 0.0f;
    }
}

/* ---------------------------------------------------------
 * Initialization
 * --------------------------------------------------------- */

void playerMovementInit(
    PlayerMovement *movement,
    b3WorldId world,
    b3QueryFilter query_filter,
    b3Vec3 position
)
{
    memset(movement, 0, sizeof(*movement));

    movement->world = world;
    movement->query_filter = query_filter;
    movement->position = position;

    movement->config = (PlayerMovementConfig) {
        .radius = 0.3048f,
        .height = PM_STANDING_HEIGHT,

        .run_speed = 3.619f,
        .walk_speed = 2.8575f-1.0f,
        .sprint_speed = 6.096f,

        .ground_acceleration = 10.0f,
        .air_acceleration = 10.0f,
        .air_speed_cap = 0.5715f,

        .friction = 4.0f,
        .stop_speed = 1.905f,
        .surface_friction = 1.0f,

        .gravity = 11.43f,
        //.jump_velocity = 3.048f, // Default Source jump height
        .jump_velocity = 3.048f*1.8f, // Doubled up due to cube height
        //You still need to crouch jump to get over blocks sometimes, maybe fine?

        .max_walkable_slope = 45.57f,
        .ground_probe_distance = 0.06f,

        .auto_bhop = true
    };

    movement->current_speed_limit =
        movement->config.run_speed;

    movement->capsule.center1 =
        pmVec3(0.0f, 0.0f, 0.0f);

    movement->capsule.center2 = pmVec3(
        0.0f,
        movement->config.height -
            movement->config.radius * 2.0f,
        0.0f
    );

    movement->capsule.radius =
        movement->config.radius;

    movement->crouching = false;
    movement->grounded = false;
    movement->surfing = false;
    movement->jump_was_held = false;
}

/* ---------------------------------------------------------
 * Main update
 * --------------------------------------------------------- */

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
)
{
    if (delta_time <= 0.0f) {
        return;
    }

    /*
     * Update capsule dimensions before collision queries.
     */
    pmUpdateCrouching(
        movement,
        crouching
    );

    /*
     * Determine ground state before applying input.
     */
    PMContactContext contacts;

    pmGetContacts(
        movement,
        &contacts,
        true
    );

    movement->grounded = pmFindGround(
        movement,
        &contacts
    );

    /*
     * Do not consider the player grounded while rising.
     */
    if (movement->velocity.y > PM_EPSILON) {
        movement->grounded = false;
    }

    /*
     * Select movement speed.
     */
    if (walking) {
        movement->current_speed_limit =
            movement->config.walk_speed;
    } else if (sprinting) {
        movement->current_speed_limit =
            movement->config.sprint_speed;
    } else {
        movement->current_speed_limit =
            movement->config.run_speed;
    }

    /*
     * Construct horizontal camera-relative input.
     */
    camera_forward = pmNormalize(
        pmHorizontal(camera_forward)
    );

    camera_right = pmNormalize(
        pmHorizontal(camera_right)
    );

    b3Vec3 wish_velocity = pmAdd(
        pmScale(camera_forward, move_forward),
        pmScale(camera_right, move_right)
    );

    float input_length = pmLength(wish_velocity);

    if (input_length > 1.0f) {
        wish_velocity = pmScale(
            wish_velocity,
            1.0f / input_length
        );

        input_length = 1.0f;
    }

    b3Vec3 wish_direction = pmNormalize(
        wish_velocity
    );

    float wish_speed =
        movement->current_speed_limit * input_length;

    /*
     * Jump input.
     *
     * Holding jump automatically jumps on landing
     * when auto_bhop is enabled.
     */
    bool wants_jump =
        jump_pressed ||
        (movement->config.auto_bhop && jump_held);

    if (movement->grounded && wants_jump) {
        pmJump(movement);
    }

    /*
     * Ground movement.
     */
    if (movement->grounded) {
        pmApplyFriction(
            movement,
            delta_time
        );

        pmAccelerate(
            movement,
            wish_direction,
            wish_speed,
            movement->config.ground_acceleration,
            delta_time,
            false
        );
    } else {
        /*
         * Air acceleration.
         */
        pmAccelerate(
            movement,
            wish_direction,
            wish_speed,
            movement->config.air_acceleration,
            delta_time,
            true
        );

        /*
         * Apply gravity.
         */
        movement->velocity.y -=
            movement->config.gravity * delta_time;
    }

    /*
     * Prevent pathological velocity values.
     */
    movement->velocity.x = pmClamp(
        movement->velocity.x,
        -100.0f,
        100.0f
    );

    movement->velocity.y = pmClamp(
        movement->velocity.y,
        -100.0f,
        100.0f
    );

    movement->velocity.z = pmClamp(
        movement->velocity.z,
        -100.0f,
        100.0f
    );

    /*
     * Perform collision-constrained movement.
     */
    pmMoveCapsule(
        movement,
        delta_time
    );

    movement->jump_was_held = jump_held;
}

/* ---------------------------------------------------------
 * Position control
 * --------------------------------------------------------- */

void playerMovementSetPosition(
    PlayerMovement *movement,
    b3Vec3 position
)
{
    movement->position = position;

    movement->velocity =
        pmVec3(0.0f, 0.0f, 0.0f);

    movement->grounded = false;
    movement->surfing = false;
    movement->crouching = false;
    movement->jump_was_held = false;

    /*
     * Restore the standing capsule after teleporting.
     */
    movement->capsule.center1 =
        pmVec3(0.0f, 0.0f, 0.0f);

    movement->capsule.center2 = pmVec3(
        0.0f,
        PM_STANDING_HEIGHT -
            movement->config.radius * 2.0f,
        0.0f
    );

    movement->capsule.radius =
        movement->config.radius;
}
