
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
    if (!system) {
        return;
    }

    free(system->portals);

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
