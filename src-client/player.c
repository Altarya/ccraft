#include "player.h"
#include "camera.h"
#include "portal.h"

PlayerMovement player;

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
#define PM_PRONE_HEIGHT            0.4572f
#define PM_PRONE_RADIUS            0.20f
#define PM_PRONE_SPEED             0.75f
#define PM_STAND_CLEARANCE_MARGIN  0.01f
#define PM_DEFAULT_STEP_HEIGHT     0.3429f
#define PM_DEFAULT_JUMP_BUFFER     0.12f
#define PM_STEP_PROGRESS_EPSILON   0.001f

#define PM_SHIMMY_SPEED            1.0f
#define PM_SHIMMY_MAX_STEP         0.10f
#define PM_SHIMMY_PROBE_ANGLE      0.52359877559f // 30 degrees
#define PM_LEDGE_REACH             1.85f
#define PM_LEDGE_MIN_HEIGHT        0.25f
#define PM_LEDGE_MAX_HEIGHT        1.55f
#define PM_LEDGE_WALL_NORMAL       0.70f
#define PM_LEDGE_TOP_NORMAL        0.70f
#define PM_LEDGE_HANG_OFFSET       0.08f
#define PM_LEDGE_CLEARANCE         0.04f
#define PM_MANTLE_DURATION         0.85f
#define PM_VAULT_MIN_HEIGHT        0.5f
#define PM_VAULT_MAX_HEIGHT        1.5f
#define PM_VAULT_REACH             0.90f
#define PM_VAULT_DURATION          0.68f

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

static b3Vec3 pmCubicBezier(
    b3Vec3 p0,
    b3Vec3 p1,
    b3Vec3 p2,
    b3Vec3 p3,
    float t
)
{
    float u = 1.0f - t;

    float a = u * u * u;
    float b = 3.0f * u * u * t;
    float c = 3.0f * u * t * t;
    float d = t * t * t;

    return pmAdd(
        pmAdd(
            pmScale(p0, a),
            pmScale(p1, b)
        ),
        pmAdd(
            pmScale(p2, c),
            pmScale(p3, d)
        )
    );
}

static void pmDebugRay(
    PlayerMovement *movement,
    b3Vec3 origin,
    b3Vec3 direction,
    float distance
)
{
    b3Vec3 translation = pmScale(
        pmNormalize(direction),
        distance
    );

    b3RayResult result = b3World_CastRayClosest(
        movement->world,
        origin,
        translation,
        movement->query_filter
    );

    SDL_Log(
        "Ray: origin=(%.2f, %.2f, %.2f) "
        "translation=(%.2f, %.2f, %.2f) "
        "hit=%d",
        origin.x, origin.y, origin.z,
        translation.x, translation.y, translation.z,
        result.hit
    );

    if (result.hit) {
        SDL_Log(
            "Hit: point=(%.2f, %.2f, %.2f) "
            "normal=(%.2f, %.2f, %.2f) "
            "fraction=%.3f",
            result.point.x,
            result.point.y,
            result.point.z,
            result.normal.x,
            result.normal.y,
            result.normal.z,
            result.fraction
        );
    }
}


static bool pmPortalTrySweep(
    PlayerMovement *movement,
    b3Vec3 *start,
    b3Vec3 *translation
)
{
    const b3Vec3 world_up = pmVec3(0.0f, 1.0f, 0.0f);

    b3Vec3 capsule_axis = pmSub(
        movement->capsule.center2,
        movement->capsule.center1
    );

    float half_segment = pmLength(capsule_axis) * 0.5f;

    b3Vec3 capsule_center_offset = pmScale(
        pmAdd(
            movement->capsule.center1,
            movement->capsule.center2
        ),
        0.5f
    );

    b3Vec3 center_start = pmAdd(
        *start,
        capsule_center_offset
    );

    b3Vec3 center_end = pmAdd(
        pmAdd(*start, *translation),
        capsule_center_offset
    );

    float earliest_fraction = FLT_MAX;

    const Portal *best_source = NULL;
    const Portal *best_destination = NULL;
    b3Vec3 best_crossing_position = pmVec3(0.0f, 0.0f, 0.0f);
    float best_source_extent = 0.0f;

    for (size_t i = 0; i < portalSystem.count; ++i) {
        const Portal *source = &portalSystem.portals[i];

        if (!source->active ||
            source->linked_id == PORTAL_NULL_ID) {
            continue;
        }

        const Portal *destination = portalGetConst(
            &portalSystem,
            source->linked_id
        );

        if (!destination || !destination->active) {
            continue;
        }

        b3Vec3 source_normal = portalGetNormal(source);

        float source_extent =
            movement->capsule.radius +
            half_segment * fabsf(pmDot(world_up, source_normal));

        b3Vec3 local_start = b3InvTransformWorldPoint(
            source->transform,
            (b3Pos){
                center_start.x,
                center_start.y,
                center_start.z
            }
        );

        b3Vec3 local_end = b3InvTransformWorldPoint(
            source->transform,
            (b3Pos){
                center_end.x,
                center_end.y,
                center_end.z
            }
        );

        float movement_z = local_end.z - local_start.z;

        // The capsule must approach the portal from its front.
        if (local_start.z <= source_extent ||
            movement_z >= -PM_EPSILON) {
            continue;
        }

        // Detect when the capsule's leading edge reaches the plane.
        float fraction =
            (local_start.z - source_extent) / -movement_z;

        if (fraction < 0.0f ||
            fraction > 1.0f ||
            fraction >= earliest_fraction) {
            continue;
        }

        float crossing_x =
            local_start.x +
            (local_end.x - local_start.x) * fraction;

        float crossing_y =
            local_start.y +
            (local_end.y - local_start.y) * fraction;

        b3Vec3 portal_right = b3RotateVector(
            source->transform.q,
            pmVec3(1.0f, 0.0f, 0.0f)
        );

        b3Vec3 portal_up = b3RotateVector(
            source->transform.q,
            pmVec3(0.0f, 1.0f, 0.0f)
        );

        // Account for the capsule's projected dimensions.
        float extent_x =
            movement->capsule.radius +
            half_segment * fabsf(pmDot(world_up, portal_right));

        float extent_y =
            movement->capsule.radius +
            half_segment * fabsf(pmDot(world_up, portal_up));

        if (fabsf(crossing_x) + extent_x >
                source->width * 0.5f ||
            fabsf(crossing_y) + extent_y >
                source->height * 0.5f) {
            continue;
        }

        earliest_fraction = fraction;
        best_source = source;
        best_destination = destination;
        best_source_extent = source_extent;

        best_crossing_position = pmAdd(
            *start,
            pmScale(*translation, fraction)
        );
    }

    if (!best_source || !best_destination) {
        return false;
    }

    const Portal *source = best_source;
    const Portal *destination = best_destination;

    // Transform the player's position at the crossing.
    b3Pos mapped_position = portalTransformPoint(
        source,
        destination,
        (b3Pos){
            best_crossing_position.x,
            best_crossing_position.y,
            best_crossing_position.z
        }
    );

    // Determine how far the capsule must be placed from the exit plane.
    b3Vec3 destination_normal = portalGetNormal(destination);

    float destination_extent =
        movement->capsule.radius +
        half_segment * fabsf(pmDot(world_up, destination_normal));

    /*
     * The mapped capsule is initially behind the destination plane.
     * Move it forward by both extents to place it fully outside.
     */
    float exit_offset =
        best_source_extent +
        destination_extent +
        0.01f;

    *start = pmAdd(
        pmVec3(
            mapped_position.x,
            mapped_position.y,
            mapped_position.z
        ),
        pmScale(destination_normal, exit_offset)
    );

    // Transform the unused portion of this frame's movement.
    b3Vec3 remaining_translation = pmScale(
        *translation,
        1.0f - earliest_fraction
    );

    *translation = portalTransformVector(
        source,
        destination,
        remaining_translation
    );

    // Preserve velocity and momentum through the portal.
    movement->velocity = portalTransformVector(
        source,
        destination,
        movement->velocity
    );

    // Rotate the camera's facing direction.
    b3Vec3 direction = pmVec3(
        camera.direction[0],
        camera.direction[1],
        camera.direction[2]
    );

    direction = portalTransformVector(
        source,
        destination,
        direction
    );

    direction = pmNormalize(direction);

    camera.yaw = atan2f(direction.x, direction.z);
    camera.pitch = asinf(pmClamp(direction.y, -1.0f, 1.0f));

    camera.velocityPitch = 0.0f;
    camera.roll = 0.0f;

    // Clear transient movement states after teleportation.
    movement->grounded = false;
    movement->was_grounded = false;
    movement->surfing = false;
    movement->jump_buffer_remaining = 0.0f;

    movement->traversal_state = PLAYER_TRAVERSAL_NORMAL;
    movement->mantle_timer = 0.0f;

    return true;
}

static void pmBeginMantle(PlayerMovement *movement)
{
    const b3Vec3 up = pmVec3(0.0f, 1.0f, 0.0f);

    b3Vec3 forward = pmScale(
        movement->ledge_normal,
        -1.0f
    );

    movement->traversal_state =
        PLAYER_TRAVERSAL_MANTLING;

    movement->mantle_start = movement->position;

    movement->mantle_target = movement->ledge_target;

    movement->mantle_control1 = pmAdd(
        movement->mantle_start,
        pmScale(up, 0.65f)
    );

    movement->mantle_control2 = pmAdd(
        movement->mantle_target,
        pmAdd(
            pmScale(up, 0.15f),
            pmScale(forward, 0.15f)
        )
    );

    movement->mantle_timer = 0.0f;
    movement->mantle_duration = PM_MANTLE_DURATION;

    cameraOnTraversalStart(movement->mantle_duration, false);

    /*
     * Always mantle using the standing capsule.
     */
    movement->crouching = false;

    movement->capsule.center2.y =
        PM_STANDING_HEIGHT -
        movement->config.radius * 2.0f;

    movement->velocity = pmVec3(0.0f, 0.0f, 0.0f);

    movement->grounded = false;
    movement->surfing = false;
}

static void pmUpdateMantle(
    PlayerMovement *movement,
    float delta_time
)
{
    movement->mantle_timer += delta_time;

    float t = pmClamp(
        movement->mantle_timer / movement->mantle_duration,
        0.0f,
        1.0f
    );

    /*
     * Smoothstep easing.
     */
    float eased = t * t * (3.0f - 2.0f * t);

    movement->position = pmCubicBezier(
        movement->mantle_start,
        movement->mantle_control1,
        movement->mantle_control2,
        movement->mantle_target,
        eased
    );

    if (t >= 1.0f) {
        movement->position = movement->mantle_target;

        movement->traversal_state =
            PLAYER_TRAVERSAL_NORMAL;

        movement->velocity = pmVec3(0.0f, 0.0f, 0.0f);

        movement->grounded = false;
        movement->surfing = false;
        movement->was_grounded = false;

        movement->ground_normal =
            pmVec3(0.0f, 1.0f, 0.0f);

        movement->mantle_timer = 0.0f;
    }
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

    float best_ground_dot = -1.0f;

    movement->ground_normal =
        pmVec3(0.0f, 1.0f, 0.0f);

    for (int i = 0; i < contacts->count; ++i) {
        b3Vec3 normal =
            contacts->planes[i].plane.normal;

        float up_dot = pmDot(
            normal,
            pmVec3(0.0f, 1.0f, 0.0f)
        );

        if (up_dot >= min_ground_normal) {
            grounded = true;

            if (up_dot > best_ground_dot) {
                best_ground_dot = up_dot;
                movement->ground_normal = normal;
            }
        } else if (up_dot > 0.01f) {
            surfing = true;
        }
    }

    movement->surfing = surfing && !grounded;

    return grounded;
}

static bool pmHasHoofSupportAt(
    PlayerMovement *movement,
    b3Vec3 position
)
{
    /*
     * Use a small sphere near the bottom of the player's
     * capsule. This checks support beneath the player's
     * center rather than support anywhere along the body.
     */
    b3Capsule hoof = {
        .center1 = pmVec3(
            0.0f,
            -movement->capsule.radius + 0.04f,
            0.0f
        ),
        .center2 = pmVec3(
            0.0f,
            -movement->capsule.radius + 0.04f,
            0.0f
        ),
        .radius = 0.06f
    };

    PMContactContext contacts = {0};

    b3World_CollideMover(
        movement->world,
        position,
        &hoof,
        movement->query_filter,
        pmCollectPlanes,
        &contacts
    );

    const float min_ground_normal = cosf(
        movement->config.max_walkable_slope *
        (PM_PI / 180.0f)
    );

    for (int i = 0; i < contacts.count; ++i) {
        float up_dot = contacts.planes[i].plane.normal.y;

        if (up_dot >= min_ground_normal) {
            return true;
        }
    }

    return false;
}

static bool pmTryStep(
    PlayerMovement *movement,
    b3Vec3 start,
    b3Vec3 horizontal_translation,
    b3Vec3 ordinary_position,
    float ordinary_progress
)
{
    if (movement->config.step_height <= 0.0f) {
        return false;
    }

    const float step_clearance = 0.02f;

    const b3Vec3 up = pmVec3(
        0.0f,
        movement->config.step_height + step_clearance,
        0.0f
    );

    const b3Vec3 down = pmVec3(
        0.0f,
        -(movement->config.step_height * 2.0f +
        movement->config.ground_probe_distance),
        0.0f
    );

    // First, make sure there is room above the player.
    float up_fraction = b3World_CastMover(
        movement->world,
        start,
        &movement->capsule,
        up,
        movement->query_filter,
        NULL,
        NULL
    );

    if (up_fraction < 0.999f) {
        return false;
    }

    b3Vec3 raised_position = pmAdd(start, up);

    // Move forward while elevated.
    float forward_fraction = b3World_CastMover(
        movement->world,
        raised_position,
        &movement->capsule,
        horizontal_translation,
        movement->query_filter,
        NULL,
        NULL
    );

    if (forward_fraction <= PM_EPSILON) {
        return false;
    }

    b3Vec3 forward_position = pmAdd(
        raised_position,
        pmScale(horizontal_translation, forward_fraction)
    );

    // Find the landing surface.
    float down_fraction = b3World_CastMover(
        movement->world,
        forward_position,
        &movement->capsule,
        down,
        movement->query_filter,
        NULL,
        NULL
    );

    if (down_fraction >= 0.999f) {
        return false;
    }

    b3Vec3 candidate_position = pmAdd(
        forward_position,
        pmScale(down, down_fraction)
    );

    // Validate that we actually climbed something.
    float height_gained =
        candidate_position.y - start.y;

    if (height_gained < PM_STEP_PROGRESS_EPSILON ||
        height_gained > movement->config.step_height +
                        movement->config.ground_probe_distance) {
        return false;
    }

    // Validate the landing surface.
    b3Vec3 previous_position = movement->position;
    movement->position = candidate_position;

    PMContactContext contacts;

    // Probe farther down specifically for step landing validation.
    memset(&contacts, 0, sizeof(contacts));

    b3Capsule probe = movement->capsule;

    probe.center1.y -= 0.15f;
    probe.center2.y -= 0.15f;

    b3World_CollideMover(
        movement->world,
        movement->position,
        &probe,
        movement->query_filter,
        pmCollectPlanes,
        &contacts
    );

    bool candidate_grounded = pmFindGround(
        movement,
        &contacts
    );

    movement->position = previous_position;

    if (!candidate_grounded) {
        return false;
    }

    // Compare horizontal progress against ordinary movement.
    b3Vec3 candidate_delta = pmHorizontal(
        pmSub(candidate_position, start)
    );

    b3Vec3 ordinary_delta = pmHorizontal(
        pmSub(ordinary_position, start)
    );

    float candidate_progress = pmLength(candidate_delta);

    (void)ordinary_progress;

    if (candidate_progress <=
        pmLength(ordinary_delta) + PM_STEP_PROGRESS_EPSILON) {
        return false;
    }

    movement->position = (b3Vec3){candidate_position.x, candidate_position.y+0.15f, candidate_position.z};
    movement->grounded = true;
    movement->surfing = false;

    if (movement->velocity.y < 0.0f) {
        movement->velocity.y = 0.0f;
    }

    return true;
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

static bool pmCanFitHeight(
    PlayerMovement *movement,
    float height
)
{
    b3Capsule test = movement->capsule;

    test.radius = fmaxf(
        0.0f,
        movement->config.radius -
            PM_STAND_CLEARANCE_MARGIN
    );

    test.center2.y =
        height - movement->config.radius * 2.0f;

    b3Vec3 points[2] = {
        test.center1,
        test.center2
    };

    b3ShapeProxy proxy = {
        .points = points,
        .count = 2,
        .radius = test.radius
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

static bool pmCanStand(PlayerMovement *movement)
{
    return pmCanFitHeight(
        movement,
        PM_STANDING_HEIGHT
    );
}

static void pmUpdateCrouching(
    PlayerMovement *movement,
    bool crouching
)
{
    if (movement->prone) {
        movement->crouching = false;

        movement->capsule.radius = PM_PRONE_RADIUS;

        movement->capsule.center2.y =
            PM_PRONE_HEIGHT -
            PM_PRONE_RADIUS * 2.0f;

        return;
    }

    movement->capsule.radius =
        movement->config.radius;

    if (crouching) {
        movement->crouching = true;
    }
    else if (movement->crouching) {
        /*
         * Only stand when there is enough clearance.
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

    b3Vec3 start = movement->position;

    bool portal_crossed = pmPortalTrySweep(
        movement,
        &start,
        &translation
    );

    /*
    * Prone edge protection.
    *
    * Clamp horizontal movement to the last position where
    * the player's feet still have ground beneath them.
    */
    if (!portal_crossed &&
        movement->prone &&
        movement->was_grounded &&
        movement->velocity.y <= PM_EPSILON)
    {
        b3Vec3 horizontal = pmHorizontal(translation);

        b3Vec3 target = pmAdd(start, horizontal);

        if (!pmHasHoofSupportAt(movement, target)) {
            float safe_fraction = 0.0f;
            float unsafe_fraction = 1.0f;

            /*
            * Binary-search the furthest supported position.
            */
            for (int i = 0; i < 8; ++i) {
                float test_fraction =
                    (safe_fraction + unsafe_fraction) * 0.5f;

                b3Vec3 test_position = pmAdd(
                    start,
                    pmScale(horizontal, test_fraction)
                );

                if (pmHasHoofSupportAt(
                    movement,
                    test_position
                )) {
                    safe_fraction = test_fraction;
                }
                else {
                    unsafe_fraction = test_fraction;
                }
            }

            translation.x = horizontal.x * safe_fraction;
            translation.z = horizontal.z * safe_fraction;
        }
    }

    float fraction = b3World_CastMover(
        movement->world,
        start,
        &movement->capsule,
        translation,
        movement->query_filter,
        NULL,
        NULL
    );

    fraction = pmClamp(fraction, 0.0f, 1.0f);

    b3Vec3 ordinary_position = pmAdd(
        start,
        pmScale(translation, fraction)
    );

    float ordinary_progress = pmLength(
        pmHorizontal(pmSub(ordinary_position, start))
    );

    /*
     * Try stepping only when:
     * - We started grounded.
     * - We are moving horizontally.
     * - The ordinary movement was obstructed.
     *
     * Do not step while surfing or jumping.
     */
    if (movement->was_grounded &&
        !movement->surfing &&
        fraction < 0.999f &&
        pmLengthSquared(pmHorizontal(translation)) > PM_EPSILON)
    {
        b3Vec3 horizontal_translation =
            pmHorizontal(translation);

        if (movement->velocity.y <= PM_EPSILON && pmTryStep(
            movement,
            start,
            horizontal_translation,
            ordinary_position,
            ordinary_progress
        )) {
            return;
        }
    }

    movement->position = ordinary_position;

    PMContactContext contacts;

    pmGetContacts(
        movement,
        &contacts,
        false
    );

    if (contacts.count > 0) {
        b3PlaneSolverResult result = b3SolvePlanes(
            pmVec3(0.0f, 0.0f, 0.0f),
            contacts.planes,
            contacts.count
        );

        movement->position = pmAdd(
            movement->position,
            result.delta
        );

        movement->velocity = b3ClipVector(
            movement->velocity,
            contacts.planes,
            contacts.count
        );
    }

    pmGetContacts(
        movement,
        &contacts,
        true
    );

    movement->grounded = pmFindGround(
        movement,
        &contacts
    );

    if (movement->velocity.y > PM_EPSILON) {
        movement->grounded = false;
    }

    if (movement->grounded && movement->velocity.y < 0.0f) {
        movement->velocity.y = 0.0f;
    }
}

static bool pmCapsuleClearAt(
    PlayerMovement *movement,
    b3Vec3 position,
    const b3Capsule *capsule
)
{
    b3Vec3 points[2] = {
        capsule->center1,
        capsule->center2
    };

    b3ShapeProxy proxy = {
        .points = points,
        .count = 2,
        .radius = fmaxf(
            0.0f,
            capsule->radius - PM_LEDGE_CLEARANCE
        )
    };

    PMOverlapContext overlap = {0};

    b3World_OverlapShape(
        movement->world,
        position,
        &proxy,
        movement->query_filter,
        pmOverlapCallback,
        &overlap
    );

    return !overlap.blocked;
}

static bool pmTryVault(
    PlayerMovement *movement,
    b3Vec3 forward
)
{
    const b3Vec3 up = pmVec3(0.0f, 1.0f, 0.0f);

    forward = pmNormalize(pmHorizontal(forward));

    if (pmLengthSquared(forward) < PM_EPSILON) {
        return false;
    }

    /*
     * Find a vertical obstacle at lower-body height.
     */
    const float wall_heights[] = {
        0.35f,
        0.65f,
        0.90f
    };

    b3Vec3 wall_point = pmVec3(0.0f, 0.0f, 0.0f);
    bool found_wall = false;

    for (int i = 0; i < 3; ++i) {
        b3Vec3 origin = pmAdd(
            movement->position,
            pmAdd(
                pmScale(
                    forward,
                    -(movement->config.radius + 0.04f)
                ),
                pmVec3(0.0f, wall_heights[i], 0.0f)
            )
        );

        b3RayResult wall = b3World_CastRayClosest(
            movement->world,
            origin,
            pmScale(
                forward,
                PM_VAULT_REACH +
                    movement->config.radius +
                    0.04f
            ),
            movement->query_filter
        );

        if (!wall.hit || fabsf(wall.normal.y) > 0.3f) {
            continue;
        }

        b3Vec3 normal = pmNormalize(
            pmHorizontal(wall.normal)
        );

        if (pmDot(normal, forward) > -0.5f) {
            continue;
        }

        wall_point = wall.point;
        found_wall = true;
        break;
    }

    if (!found_wall) {
        return false;
    }

    /*
     * Find the top surface, then follow it toward the far edge.
     *
     * Sampling the top is important: simply placing the player
     * a short distance beyond the front face would put the
     * destination inside a full one-metre block.
     */
    const float top_start_distance =
        movement->config.radius + 0.10f;

    const float top_sample_step = 0.15f;
    const float max_depth = 2.0f;

    b3RayResult top = {0};
    b3RayResult last_top = {0};

    bool found_top = false;

    for (float distance = top_start_distance;
         distance <= max_depth;
         distance += top_sample_step) {

        b3Vec3 top_origin = pmAdd(
            wall_point,
            pmAdd(
                pmScale(forward, distance),
                pmScale(
                    up,
                    PM_VAULT_MAX_HEIGHT + 0.25f
                )
            )
        );

        b3RayResult sample = b3World_CastRayClosest(
            movement->world,
            top_origin,
            pmScale(
                up,
                -(PM_VAULT_MAX_HEIGHT + 0.50f)
            ),
            movement->query_filter
        );

        if (!sample.hit ||
            sample.normal.y < PM_LEDGE_TOP_NORMAL) {

            if (found_top) {
                break;
            }

            continue;
        }

        if (!found_top) {
            top = sample;
            found_top = true;
        }
        else if (fabsf(sample.point.y - top.point.y) > 0.10f) {
            break;
        }

        last_top = sample;
    }

    if (!found_top) {
        return false;
    }

    /*
     * Check obstacle height relative to the player's feet.
     */
    float player_feet =
        movement->position.y - movement->config.radius;

    float obstacle_height =
        top.point.y - player_feet;

    if (obstacle_height < PM_VAULT_MIN_HEIGHT ||
        obstacle_height > PM_VAULT_MAX_HEIGHT) {
        return false;
    }

    /*
     * Land beyond the far edge, with the feet on the top.
     */
    const float max_vault_distance = 0.90f;

    b3Vec3 target = pmAdd(
        movement->position,
        pmScale(forward, max_vault_distance)
    );

    /*
    * Keep the target on top of the obstacle.
    */
    target.y =
        last_top.point.y + movement->config.radius;

    /*
     * Validate the destination using the standing capsule.
     */
    b3Capsule standing = movement->capsule;

    standing.center2.y =
        PM_STANDING_HEIGHT -
        movement->config.radius * 2.0f;

    if (!pmCapsuleClearAt(
        movement,
        target,
        &standing
    )) {
        return false;
    }

    /*
     * Start the vault animation.
     */
    movement->traversal_state =
        PLAYER_TRAVERSAL_MANTLING;

    movement->mantle_start = movement->position;
    movement->mantle_target = target;

    movement->mantle_control1 = pmAdd(
        movement->mantle_start,
        pmAdd(
            pmScale(forward, 0.25f),
            pmScale(
                up,
                fmaxf(0.45f, obstacle_height * 0.70f)
            )
        )
    );

    movement->mantle_control2 = pmAdd(
        movement->mantle_target,
        pmAdd(
            pmScale(forward, -0.20f),
            pmScale(up, 0.15f)
        )
    );

    movement->mantle_timer = 0.0f;
    movement->mantle_duration = PM_VAULT_DURATION;

    cameraOnTraversalStart(PM_VAULT_DURATION, true);

    /*
     * Vaulting always uses the standing capsule.
     */
    movement->crouching = false;

    movement->capsule.center2.y =
        PM_STANDING_HEIGHT -
        movement->config.radius * 2.0f;

    movement->velocity =
        pmVec3(0.0f, 0.0f, 0.0f);

    movement->grounded = false;
    movement->surfing = false;

    movement->jump_buffer_remaining = 0.0f;

    return true;
}

static bool pmTryGrabLedge(
    PlayerMovement *movement,
    b3Vec3 forward
)
{
    forward = pmNormalize(pmHorizontal(forward));

    if (pmLengthSquared(forward) < PM_EPSILON) {
        return false;
    }

    const b3Vec3 up = pmVec3(0.0f, 1.0f, 0.0f);

    /*
     * 1. Find a wall in front of the player.
     */
    b3Vec3 wall_origin = pmAdd(
        movement->position,
        pmAdd(
            pmScale(
                forward,
                -(movement->config.radius)
            ),
            pmVec3(
                0.0f,
                movement->config.height * 0.60f,
                0.0f
            )
        )
    );

    /*
    * Search for a vertical wall at several heights.
    */
    b3Vec3 wall_normal = pmVec3(0.0f, 0.0f, 0.0f);
    b3Vec3 wall_point = pmVec3(0.0f, 0.0f, 0.0f);

    bool found_wall = false;

    const float wall_heights[] = {
        0.45f,
        0.75f,
        1.05f
    };

    for (int i = 0; i < 3; ++i) {

        b3Vec3 wall_origin = pmAdd(
            movement->position,
            pmAdd(
                pmScale(
                    forward,
                    -(movement->config.radius + 0.05f)
                ),
                pmVec3(0.0f, wall_heights[i], 0.0f)
            )
        );

        b3Vec3 wall_translation = pmScale(
            forward,
            PM_LEDGE_REACH + movement->config.radius + 0.05f
        );

        b3RayResult result = b3World_CastRayClosest(
            movement->world,
            wall_origin,
            wall_translation,
            movement->query_filter
        );

        if (!result.hit) {
            continue;
        }

        b3Vec3 normal = pmNormalize(
            pmHorizontal(result.normal)
        );

        /*
        * Reject floors, ceilings, and surfaces that
        * aren't facing the player.
        */
        if (fabsf(result.normal.y) > 0.3f) {
            continue;
        }

        if (pmDot(pmNormalize(pmHorizontal(result.normal)), forward) > -0.5f) {
            continue;
        }

        wall_point = result.point;
        wall_normal = normal;
        found_wall = true;
        break;
    }

    if (!found_wall) {
        return false;
    }

    /*
     * 2. Search for a walkable surface above the wall.
     *
     * Place the ray slightly onto the platform so that
     * it finds the top rather than the vertical wall face.
     */
    b3Vec3 top_origin = pmAdd(
        wall_point,
        pmAdd(
            pmScale(forward, movement->config.radius + 0.05f),
            pmScale(up, PM_LEDGE_MAX_HEIGHT)
        )
    );

    b3RayResult top = b3World_CastRayClosest(
        movement->world,
        top_origin,
        pmScale(
            up,
            -(PM_LEDGE_MAX_HEIGHT + 0.25f)
        ),
        movement->query_filter
    );

    if (!top.hit || top.normal.y < PM_LEDGE_TOP_NORMAL) {
        return false;
    }

    /*
     * 3. Check the height of the ledge relative to the
     * player's actual feet.
     */
    float player_feet = movement->position.y -
                        movement->config.radius;

    float ledge_height = top.point.y - player_feet;

    if (ledge_height < PM_LEDGE_MIN_HEIGHT ||
        ledge_height > PM_LEDGE_MAX_HEIGHT) {
        return false;
    }

    /*
     * 4. Calculate the hanging position.
     *
     * Keep the capsule outside the wall, with its top
     * slightly below the ledge.
     */
    float capsule_top_offset =
        movement->capsule.center2.y +
        movement->capsule.radius;

    b3Vec3 hang_position = pmSub(
        wall_point,
        pmScale(
            forward,
            movement->config.radius + PM_LEDGE_HANG_OFFSET
        )
    );

    hang_position.y =
        top.point.y -
        capsule_top_offset -
        PM_LEDGE_HANG_OFFSET;

    /*
     * 5. Calculate the standing position on the platform.
     *
     * The capsule's lower hemisphere must sit on the
     * platform surface, hence the radius offset.
     */
    b3Vec3 target_position = pmAdd(
        wall_point,
        pmScale(
            forward,
            movement->config.radius + 0.05f
        )
    );

    target_position.y =
        top.point.y + movement->config.radius;

    /*
     * Validate that the player can actually fit at the
     * destination in a standing posture.
     */
    b3Capsule standing = movement->capsule;

    standing.center2.y =
        PM_STANDING_HEIGHT -
        movement->config.radius * 2.0f;

    if (!pmCapsuleClearAt(
        movement,
        target_position,
        &standing
    )) {
        return false;
    }

    if (!pmCapsuleClearAt(
        movement,
        hang_position,
        &movement->capsule
    )) {
        return false;
    }

    /*
     * 6. Enter the hanging state.
     */
    movement->traversal_state =
        PLAYER_TRAVERSAL_HANGING;

    movement->hang_position = hang_position;
    movement->ledge_normal = wall_normal;

    movement->position = hang_position;

    movement->velocity = pmVec3(0.0f, 0.0f, 0.0f);

    movement->grounded = false;
    movement->surfing = false;
    movement->jump_buffer_remaining = 0.0f;

    movement->ledge_target = target_position;

    return true;
}

static bool pmFindShimmyPosition(
    PlayerMovement *movement,
    b3Vec3 desired_position,
    b3Vec3 preferred_normal,
    b3Vec3 *hang_position,
    b3Vec3 *wall_normal,
    b3Vec3 *ledge_target
) {
    const b3Vec3 up = pmVec3(0.0f, 1.0f, 0.0f);

    /*
     * Probe straight ahead first, then progressively
     * angled directions to find walls around corners.
     */
    const float angles[] = {
        0.0f,
        PM_SHIMMY_PROBE_ANGLE,
        -PM_SHIMMY_PROBE_ANGLE,
        PM_SHIMMY_PROBE_ANGLE * 2.0f,
        -PM_SHIMMY_PROBE_ANGLE * 2.0f,
        PM_SHIMMY_PROBE_ANGLE * 3.0f,
        -PM_SHIMMY_PROBE_ANGLE * 3.0f
    };

    for (int i = 0; i < 7; ++i) {
        float angle = angles[i];

        /*
         * The direction from the player toward the wall.
         */
        b3Vec3 forward = pmScale(
            preferred_normal,
            -1.0f
        );

        float cosine = cosf(angle);
        float sine = sinf(angle);

        b3Vec3 rotated_forward = pmVec3(
            forward.x * cosine + forward.z * sine,
            0.0f,
            -forward.x * sine + forward.z * cosine
        );

        rotated_forward = pmNormalize(rotated_forward);

        /*
         * Find the wall at several heights.
         */
        b3Vec3 wall_point = pmVec3(0.0f, 0.0f, 0.0f);
        b3Vec3 found_normal = pmVec3(0.0f, 0.0f, 0.0f);

        bool found_wall = false;

        const float wall_heights[] = {
            0.45f,
            0.75f,
            1.05f
        };

        for (int j = 0; j < 3; ++j) {
            b3Vec3 origin = pmAdd(
                desired_position,
                pmAdd(
                    pmScale(
                        rotated_forward,
                        -(movement->config.radius + 0.05f)
                    ),
                    pmVec3(0.0f, wall_heights[j], 0.0f)
                )
            );

            b3RayResult wall = b3World_CastRayClosest(
                movement->world,
                origin,
                pmScale(
                    rotated_forward,
                    PM_LEDGE_REACH +
                    movement->config.radius + 0.05f
                ),
                movement->query_filter
            );

            if (!wall.hit || fabsf(wall.normal.y) > 0.3f) {
                continue;
            }

            b3Vec3 normal = pmNormalize(
                pmHorizontal(wall.normal)
            );

            if (pmDot(normal, rotated_forward) > -0.5f) {
                continue;
            }

            wall_point = wall.point;
            found_normal = normal;
            found_wall = true;
            break;
        }

        if (!found_wall) {
            continue;
        }

        /*
         * Find the top surface of this wall.
         */
        b3Vec3 top_origin = pmAdd(
            wall_point,
            pmAdd(
                pmScale(
                    rotated_forward,
                    movement->config.radius + 0.05f
                ),
                pmScale(up, PM_LEDGE_MAX_HEIGHT)
            )
        );

        b3RayResult top = b3World_CastRayClosest(
            movement->world,
            top_origin,
            pmScale(
                up,
                -(PM_LEDGE_MAX_HEIGHT + 0.25f)
            ),
            movement->query_filter
        );

        if (!top.hit || top.normal.y < PM_LEDGE_TOP_NORMAL) {
            continue;
        }

        /*
         * Reject ledges that are too high or too low.
         */
        float player_feet =
            movement->position.y - movement->config.radius;

        float ledge_height = top.point.y - player_feet;

        if (ledge_height < PM_LEDGE_MIN_HEIGHT ||
            ledge_height > PM_LEDGE_MAX_HEIGHT) {
            continue;
        }

        /*
         * Calculate the new hanging position.
         */
        float capsule_top_offset =
            movement->capsule.center2.y +
            movement->capsule.radius;

        b3Vec3 candidate_hang = pmSub(
            wall_point,
            pmScale(
                rotated_forward,
                movement->config.radius + PM_LEDGE_HANG_OFFSET
            )
        );

        candidate_hang.y =
            top.point.y -
            capsule_top_offset -
            PM_LEDGE_HANG_OFFSET;

        /*
         * Calculate the new mantle destination.
         */
        b3Vec3 candidate_target = pmAdd(
            wall_point,
            pmScale(
                rotated_forward,
                movement->config.radius + 0.05f
            )
        );

        candidate_target.y =
            top.point.y + movement->config.radius;

        /*
         * Make sure the player can actually hang here.
         */
        if (!pmCapsuleClearAt(
            movement,
            candidate_hang,
            &movement->capsule
        )) {
            continue;
        }

        /*
         * Make sure the player can mantle from here.
         */
        b3Capsule standing = movement->capsule;

        standing.center2.y =
            PM_STANDING_HEIGHT -
            movement->config.radius * 2.0f;

        if (!pmCapsuleClearAt(
            movement,
            candidate_target,
            &standing
        )) {
            continue;
        }

        *hang_position = candidate_hang;
        *wall_normal = found_normal;
        *ledge_target = candidate_target;

        return true;
    }

    return false;
}

static void pmUpdateHanging(
    PlayerMovement *movement,
    float delta_time,
    float right_input,
    b3Vec3 camera_right
) {
    movement->velocity = pmVec3(0.0f, 0.0f, 0.0f);

    /*
     * No input means remain attached exactly where we are.
     */
    if (fabsf(right_input) < 0.05f) {
        movement->position = movement->hang_position;
        return;
    }

    /*
     * Calculate the tangent along the current wall.
     */
    b3Vec3 tangent = pmVec3(
        movement->ledge_normal.z,
        0.0f,
        -movement->ledge_normal.x
    );

    tangent = pmNormalize(tangent);

    /*
     * Orient the tangent to match the camera's right direction.
     * This makes pressing right always move toward screen-right.
     */
    camera_right = pmNormalize(
        pmHorizontal(camera_right)
    );

    if (pmDot(tangent, camera_right) < 0.0f) {
        tangent = pmScale(tangent, -1.0f);
    }

    float step = PM_SHIMMY_SPEED *
        fminf(delta_time, 0.10f) *
        pmClamp(right_input, -1.0f, 1.0f);

    step = pmClamp(
        step,
        -PM_SHIMMY_MAX_STEP,
        PM_SHIMMY_MAX_STEP
    );

    b3Vec3 desired_position = pmAdd(
        movement->hang_position,
        pmScale(tangent, step)
    );

    b3Vec3 new_hang_position;
    b3Vec3 new_wall_normal;
    b3Vec3 new_ledge_target;

    if (pmFindShimmyPosition(
        movement,
        desired_position,
        movement->ledge_normal,
        &new_hang_position,
        &new_wall_normal,
        &new_ledge_target
    )) {
        float shimmy_distance = pmLength(
            pmHorizontal(
                pmSub(new_hang_position, movement->hang_position)
            )
        );

        movement->hang_position = new_hang_position;
        movement->ledge_normal = new_wall_normal;
        movement->ledge_target = new_ledge_target;

        cameraOnShimmy(shimmy_distance);
    }

    /*
     * Always use the last validated hanging position.
     */
    movement->position = movement->hang_position;

    movement->grounded = false;
    movement->surfing = false;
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
        .jump_velocity = 3.048f*1.3f, // Doubled up due to cube height
        //You still need to crouch jump to get over blocks sometimes, maybe fine?

        .max_walkable_slope = 45.57f,
        .ground_probe_distance = 0.06f,

        .auto_bhop = false,

        .step_height = PM_DEFAULT_STEP_HEIGHT+0.2f,
        .jump_buffer_duration = PM_DEFAULT_JUMP_BUFFER,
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
    movement->prone = false;
    movement->grounded = false;
    movement->surfing = false;
    movement->jump_was_held = false;

    movement->jump_buffer_remaining = 0.0f;
    movement->ground_normal = pmVec3(0.0f, 1.0f, 0.0f);
    movement->was_grounded = false;

    movement->traversal_state = PLAYER_TRAVERSAL_NORMAL;
    movement->ledge_normal = pmVec3(0.0f, 0.0f, 0.0f);
    movement->ledge_target = pmVec3(0.0f, 0.0f, 0.0f);

    movement->mantle_timer = 0.0f;
    movement->mantle_duration = PM_MANTLE_DURATION;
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
    bool sprinting,
    bool prone_toggle
)
{
    if (delta_time <= 0.0f) {
        return;
    }

    bool new_jump_press =
        jump_pressed ||
        (jump_held && !movement->jump_was_held);

    if (movement->traversal_state == PLAYER_TRAVERSAL_HANGING) {
        if (crouching || move_forward < -0.5f) {
            movement->traversal_state =
                PLAYER_TRAVERSAL_NORMAL;

            movement->velocity = pmVec3(0.0f, -1.0f, 0.0f);
            movement->grounded = false;
        }
        else if (new_jump_press || move_forward > 0.5f) {
            pmBeginMantle(movement);
        }
        else {
            pmUpdateHanging(
                movement,
                delta_time,
                move_right,
                camera_right
            );
        }

        movement->jump_was_held = jump_held;
        return;
    }

    if (movement->traversal_state == PLAYER_TRAVERSAL_MANTLING) {
        pmUpdateMantle(movement, delta_time);
        movement->jump_was_held = jump_held;
        return;
    }

    /*
    * Toggle prone stance.
    */
    if (prone_toggle) {
        if (!movement->prone) {
            movement->prone = true;
            movement->crouching = false;
            movement->jump_buffer_remaining = 0.0f;
        } else {
            movement->prone = false;
            movement->crouching = true;
        }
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

    movement->was_grounded = movement->grounded;

    /*
    * A fresh jump press against a low obstacle attempts a vault.
    * If detection fails, normal jumping proceeds below.
    */
    if (movement->grounded &&
        new_jump_press &&
        !movement->crouching &&
        !movement->prone &&
        pmTryVault(movement, camera_forward)) {

        movement->jump_was_held = jump_held;
        return;
    }

    /*
    * A second jump press while airborne attempts a ledge grab.
    */
    if (!movement->grounded &&
        new_jump_press &&
        !movement->crouching &&
        !movement->prone &&
        pmTryGrabLedge(movement, camera_forward)) {

        movement->jump_was_held = jump_held;
        return;
    }

    /*
     * Select movement speed.
     */
    if (movement->prone) {
        movement->current_speed_limit = PM_PRONE_SPEED;
    } else if (walking) {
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

    // Refresh the buffer on a new press.
    if (movement->prone) {
        // Discard jump input while prone.
        movement->jump_buffer_remaining = 0.0f;
    } else {
        if (new_jump_press) {
            movement->jump_buffer_remaining =
                movement->config.jump_buffer_duration;
        }
        else {
            movement->jump_buffer_remaining = fmaxf(
                0.0f,
                movement->jump_buffer_remaining - delta_time
            );
        }

        bool wants_jump =
            movement->jump_buffer_remaining > 0.0f ||
            (movement->config.auto_bhop && jump_held);

        if (movement->grounded && wants_jump) {
            pmJump(movement);
            movement->jump_buffer_remaining = 0.0f;
        }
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
    movement->prone = false;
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

    movement->jump_buffer_remaining = 0.0f;
    movement->ground_normal = pmVec3(0.0f, 1.0f, 0.0f);
    movement->was_grounded = false;

    movement->traversal_state = PLAYER_TRAVERSAL_NORMAL;
    movement->ledge_normal = pmVec3(0.0f, 0.0f, 0.0f);
    movement->ledge_target = pmVec3(0.0f, 0.0f, 0.0f);
    movement->mantle_timer = 0.0f;
}
