
#include "portal.h"

#define PORTAL_PI 3.14159265358979323846f

/*
 * A portal reverses the local forward direction when
 * transporting something to its linked portal.
 *
 * Local X and Y remain unchanged.
 */
static b3Quat portalGetFlipRotation(void)
{
    return b3MakeQuatFromAxisAngle(
        (b3Vec3){0.0f, 1.0f, 0.0f},
        PORTAL_PI
    );
}

static bool portalValidTransform(b3WorldTransform transform)
{
    const b3Quat q = transform.q;

    if (!isfinite(transform.p.x) ||
        !isfinite(transform.p.y) ||
        !isfinite(transform.p.z) ||
        !isfinite(q.v.x) ||
        !isfinite(q.v.y) ||
        !isfinite(q.v.z) ||
        !isfinite(q.s)) {
        return false;
    }

    float length =
        q.v.x * q.v.x +
        q.v.y * q.v.y +
        q.v.z * q.v.z +
        q.s * q.s;

    return length > 0.000001f;
}

static bool portalValidSize(float width, float height)
{
    return isfinite(width) &&
           isfinite(height) &&
           width > 0.0f &&
           height > 0.0f;
}

void portalSystemInit(PortalSystem *system)
{
    if (!system) {
        return;
    }

    memset(system, 0, sizeof(*system));

    system->next_id = 1;
}

void portalSystemDestroy(PortalSystem *system)
{
    if (!system)
        return;

    free(system->portals);
    free(system->body_tracks);

    memset(system, 0, sizeof(*system));
}

Portal *portalGet(PortalSystem *system, PortalId id)
{
    if (!system || id == PORTAL_NULL_ID) {
        return NULL;
    }

    for (size_t i = 0; i < system->count; ++i) {
        if (system->portals[i].id == id) {
            return &system->portals[i];
        }
    }

    return NULL;
}

const Portal *portalGetConst(
    const PortalSystem *system,
    PortalId id
)
{
    if (!system || id == PORTAL_NULL_ID) {
        return NULL;
    }

    for (size_t i = 0; i < system->count; ++i) {
        if (system->portals[i].id == id) {
            return &system->portals[i];
        }
    }

    return NULL;
}

static bool portalReserve(PortalSystem *system, size_t required)
{
    if (system->capacity >= required) {
        return true;
    }

    size_t capacity = system->capacity ? system->capacity * 2 : 8;

    while (capacity < required) {
        if (capacity > SIZE_MAX / 2) {
            return false;
        }

        capacity *= 2;
    }

    if (capacity > SIZE_MAX / sizeof(Portal)) {
        return false;
    }

    Portal *portals = realloc(
        system->portals,
        capacity * sizeof(Portal)
    );

    if (!portals) {
        return false;
    }

    system->portals = portals;
    system->capacity = capacity;

    return true;
}

PortalId portalCreate(
    PortalSystem *system,
    b3WorldTransform transform,
    float width,
    float height
)
{
    if (!system ||
        !portalValidTransform(transform) ||
        !portalValidSize(width, height) ||
        system->next_id == PORTAL_NULL_ID ||
        system->next_id == UINT64_MAX) {
        return PORTAL_NULL_ID;
    }

    if (!portalReserve(system, system->count + 1)) {
        return PORTAL_NULL_ID;
    }

    Portal portal = {0};

    portal.id = system->next_id++;
    portal.linked_id = PORTAL_NULL_ID;

    portal.transform = transform;
    portal.transform.q = b3NormalizeQuat(transform.q);

    portal.width = width;
    portal.height = height;

    portal.active = true;

    system->portals[system->count++] = portal;

    return portal.id;
}

bool portalUnlink(PortalSystem *system, PortalId id)
{
    Portal *portal = portalGet(system, id);

    if (!portal) {
        return false;
    }

    PortalId linked_id = portal->linked_id;

    portal->linked_id = PORTAL_NULL_ID;

    Portal *linked = portalGet(system, linked_id);

    if (linked && linked->linked_id == id) {
        linked->linked_id = PORTAL_NULL_ID;
    }

    return true;
}

bool portalLink(PortalSystem *system, PortalId a, PortalId b)
{
    if (!system || a == b) {
        return false;
    }

    Portal *portal_a = portalGet(system, a);
    Portal *portal_b = portalGet(system, b);

    if (!portal_a || !portal_b) {
        return false;
    }

    // Clear any previous pairings.
    portalUnlink(system, a);
    portalUnlink(system, b);

    // Reacquire pointers in case the collection changes
    // in a future implementation of unlinking.
    portal_a = portalGet(system, a);
    portal_b = portalGet(system, b);

    portal_a->linked_id = b;
    portal_b->linked_id = a;

    return true;
}

bool portalRemove(PortalSystem *system, PortalId id)
{
    if (!system) {
        return false;
    }

    portalUnlink(system, id);

    for (size_t i = 0; i < system->count; ++i) {
        if (system->portals[i].id != id) {
            continue;
        }

        if (i + 1 < system->count) {
            memmove(
                &system->portals[i],
                &system->portals[i + 1],
                (system->count - i - 1) * sizeof(Portal)
            );
        }

        system->count--;

        return true;
    }

    return false;
}

bool portalSetTransform(
    PortalSystem *system,
    PortalId id,
    b3WorldTransform transform
)
{
    if (!portalValidTransform(transform)) {
        return false;
    }

    Portal *portal = portalGet(system, id);

    if (!portal) {
        return false;
    }

    portal->transform = transform;
    portal->transform.q = b3NormalizeQuat(transform.q);

    return true;
}

bool portalSetSize(
    PortalSystem *system,
    PortalId id,
    float width,
    float height
)
{
    if (!portalValidSize(width, height)) {
        return false;
    }

    Portal *portal = portalGet(system, id);

    if (!portal) {
        return false;
    }

    portal->width = width;
    portal->height = height;

    return true;
}

/* ---------------------------------------------------------
 * Coordinate transformations
 * --------------------------------------------------------- */

b3Pos portalTransformPoint(
    const Portal *from,
    const Portal *to,
    b3Pos point
)
{
    if (!from || !to) {
        return point;
    }

    // World -> source portal local space.
    b3Vec3 local = b3InvTransformWorldPoint(
        from->transform,
        point
    );

    // Reverse the local forward direction.
    local = b3RotateVector(
        portalGetFlipRotation(),
        local
    );

    // Destination portal local space -> world.
    return b3TransformWorldPoint(
        to->transform,
        local
    );
}

b3Vec3 portalTransformVector(
    const Portal *from,
    const Portal *to,
    b3Vec3 vector
)
{
    if (!from || !to) {
        return vector;
    }

    // World -> source-local direction.
    vector = b3InvRotateVector(
        from->transform.q,
        vector
    );

    // Apply portal reversal.
    vector = b3RotateVector(
        portalGetFlipRotation(),
        vector
    );

    // Destination-local -> world direction.
    return b3RotateVector(
        to->transform.q,
        vector
    );
}

b3Quat portalTransformRotation(
    const Portal *from,
    const Portal *to,
    b3Quat rotation
)
{
    if (!from || !to) {
        return rotation;
    }

    b3Quat result = b3MulQuat(
        to->transform.q,
        b3MulQuat(
            portalGetFlipRotation(),
            b3MulQuat(
                b3Conjugate(from->transform.q),
                rotation
            )
        )
    );

    return b3NormalizeQuat(result);
}

b3WorldTransform portalTransformWorldTransform(
    const Portal *from,
    const Portal *to,
    b3WorldTransform transform
)
{
    if (!from || !to) {
        return transform;
    }

    b3Transform local = b3InvMulWorldTransforms(
        from->transform,
        transform
    );

    b3Transform flipped = b3MulTransforms(
        (b3Transform){
            .p = {0.0f, 0.0f, 0.0f},
            .q = portalGetFlipRotation()
        },
        local
    );

    return b3MulWorldTransforms(
        to->transform,
        flipped
    );
}

b3Vec3 portalGetNormal(const Portal *portal)
{
    if (!portal) {
        return (b3Vec3){0.0f, 0.0f, 1.0f};
    }

    return b3RotateVector(
        portal->transform.q,
        (b3Vec3){0.0f, 0.0f, 1.0f}
    );
}


/* ---------------------------------------------------------
 * Physics body tracking and portal traversal
 * --------------------------------------------------------- */

struct PortalBodyTrack {
    b3BodyId body;
    b3WorldTransform previous_transform;
};

void portalTrackBody(PortalSystem *system, b3BodyId body)
{
    if (!system || !b3Body_IsValid(body)) {
        return;
    }

    for (size_t i = 0; i < system->body_count; ++i) {
        if (B3_ID_EQUALS(system->body_tracks[i].body, body)) {
            system->body_tracks[i].previous_transform =
                b3Body_GetTransform(body);
            return;
        }
    }

    if (system->body_count == system->body_capacity) {
        size_t capacity = system->body_capacity
            ? system->body_capacity * 2
            : 32;

        if (capacity > SIZE_MAX / sizeof(PortalBodyTrack)) {
            return;
        }

        PortalBodyTrack *tracks = realloc(
            system->body_tracks,
            capacity * sizeof(PortalBodyTrack)
        );

        if (!tracks) {
            return;
        }

        system->body_tracks = tracks;
        system->body_capacity = capacity;
    }

    PortalBodyTrack *track =
        &system->body_tracks[system->body_count++];

    track->body = body;
    track->previous_transform = b3Body_GetTransform(body);
}

void portalUntrackBody(PortalSystem *system, b3BodyId body)
{
    if (!system) {
        return;
    }

    for (size_t i = 0; i < system->body_count; ++i) {
        if (!B3_ID_EQUALS(system->body_tracks[i].body, body)) {
            continue;
        }

        if (i + 1 < system->body_count) {
            memmove(
                &system->body_tracks[i],
                &system->body_tracks[i + 1],
                (system->body_count - i - 1) *
                    sizeof(PortalBodyTrack)
            );
        }

        system->body_count--;
        return;
    }
}

static bool portalCheckBodyCrossing(
    const Portal *portal,
    const Portal *destination,
    b3WorldTransform previous,
    b3WorldTransform current,
    b3WorldTransform *result
)
{
    // Convert the previous and current body positions into
    // the source portal's local coordinate system.
    b3Vec3 previous_local = b3InvTransformWorldPoint(
        portal->transform,
        previous.p
    );

    b3Vec3 current_local = b3InvTransformWorldPoint(
        portal->transform,
        current.p
    );

    // Only allow entry through the front of the portal.
    if (previous_local.z <= 0.0f ||
        current_local.z > 0.0f) {
        return false;
    }

    float denominator = previous_local.z - current_local.z;

    if (denominator <= 0.000001f) {
        return false;
    }

    // Find the point where the body's origin crossed the plane.
    float t = previous_local.z / denominator;

    float crossing_x =
        previous_local.x +
        (current_local.x - previous_local.x) * t;

    float crossing_y =
        previous_local.y +
        (current_local.y - previous_local.y) * t;

    // Check the portal aperture.
    if (fabsf(crossing_x) > portal->width * 0.5f ||
        fabsf(crossing_y) > portal->height * 0.5f) {
        return false;
    }

    *result = portalTransformWorldTransform(
        portal,
        destination,
        current
    );

    // Keep the body slightly outside the destination plane.
    b3Vec3 normal = portalGetNormal(destination);

    result->p.x += normal.x * 0.02;
    result->p.y += normal.y * 0.02;
    result->p.z += normal.z * 0.02;

    return true;
}

void portalProcessPhysics(PortalSystem *system)
{
    if (!system) {
        return;
    }

    for (size_t i = 0; i < system->body_count;) {
        PortalBodyTrack *track = &system->body_tracks[i];

        if (!b3Body_IsValid(track->body)) {
            // Remove stale body references.
            if (i + 1 < system->body_count) {
                memmove(
                    &system->body_tracks[i],
                    &system->body_tracks[i + 1],
                    (system->body_count - i - 1) *
                        sizeof(PortalBodyTrack)
                );
            }

            system->body_count--;
            continue;
        }

        b3BodyId body = track->body;

        if (b3Body_GetType(body) != b3_dynamicBody) {
            track->previous_transform = b3Body_GetTransform(body);
            i++;
            continue;
        }

        b3WorldTransform previous = track->previous_transform;
        b3WorldTransform current = b3Body_GetTransform(body);

        bool teleported = false;

        for (size_t p = 0; p < system->count; ++p) {
            const Portal *source = &system->portals[p];

            if (!source->active ||
                source->linked_id == PORTAL_NULL_ID) {
                continue;
            }

            const Portal *destination = portalGetConst(
                system,
                source->linked_id
            );

            if (!destination || !destination->active) {
                continue;
            }

            b3WorldTransform result;

            if (!portalCheckBodyCrossing(
                source,
                destination,
                previous,
                current,
                &result
            )) {
                continue;
            }

            // Preserve the body's physical momentum.
            b3Vec3 linear_velocity =
                b3Body_GetLinearVelocity(body);

            b3Vec3 angular_velocity =
                b3Body_GetAngularVelocity(body);

            linear_velocity = portalTransformVector(
                source,
                destination,
                linear_velocity
            );

            angular_velocity = portalTransformVector(
                source,
                destination,
                angular_velocity
            );

            b3Body_SetTransform(
                body,
                result.p,
                result.q
            );

            b3Body_SetLinearVelocity(
                body,
                linear_velocity
            );

            b3Body_SetAngularVelocity(
                body,
                angular_velocity
            );

            b3Body_SetAwake(body, true);

            track->previous_transform = result;

            teleported = true;
            break;
        }

        if (!teleported) {
            track->previous_transform = current;
        }

        i++;
    }
}
