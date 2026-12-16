
#ifndef PORTAL_H
#define PORTAL_H

#include "physics.h"

#define PORTAL_CONTACT_DEPTH 0.30f
#define PORTAL_CONTACT_EPSILON 0.001f

typedef uint64_t PortalId;

#define PORTAL_NULL_ID 0

typedef struct Portal {
    PortalId id;
    PortalId linked_id;

    // Portal center and orientation in world space.
    // Local +Z points out of the front.
    b3WorldTransform transform;

    float width;
    float height;

    bool active;
} Portal;

typedef struct PortalBodyTrack PortalBodyTrack;

typedef struct PortalSystem {
    Portal *portals;
    size_t count;
    size_t capacity;

    PortalBodyTrack *body_tracks;
    size_t body_count;
    size_t body_capacity;

    PortalId next_id;
} PortalSystem;

void portalSystemInit(PortalSystem *system);
void portalSystemDestroy(PortalSystem *system);

Portal *portalGet(PortalSystem *system, PortalId id);
const Portal *portalGetConst(const PortalSystem *system, PortalId id);

PortalId portalCreate(
    PortalSystem *system,
    b3WorldTransform transform,
    float width,
    float height
);

bool portalRemove(PortalSystem *system, PortalId id);
bool portalLink(PortalSystem *system, PortalId a, PortalId b);
bool portalUnlink(PortalSystem *system, PortalId id);

bool portalSetTransform(
    PortalSystem *system,
    PortalId id,
    b3WorldTransform transform
);

bool portalSetSize(
    PortalSystem *system,
    PortalId id,
    float width,
    float height
);

// Transform a world-space point through a portal pair.
b3Pos portalTransformPoint(
    const Portal *from,
    const Portal *to,
    b3Pos point
);

// Transform a direction or velocity through a portal pair.
// Translation is deliberately ignored.
b3Vec3 portalTransformVector(
    const Portal *from,
    const Portal *to,
    b3Vec3 vector
);

// Transform an orientation through a portal pair.
b3Quat portalTransformRotation(
    const Portal *from,
    const Portal *to,
    b3Quat rotation
);

// Transform a complete Box3D world transform.
b3WorldTransform portalTransformWorldTransform(
    const Portal *from,
    const Portal *to,
    b3WorldTransform transform
);

// Returns the portal's world-space front normal.
b3Vec3 portalGetNormal(const Portal *portal);

extern PortalSystem portalSystem;

void portalTrackBody(PortalSystem *system, b3BodyId body);
void portalUntrackBody(PortalSystem *system, b3BodyId body);

// Called immediately after each fixed Box3D step.
void portalProcessPhysics(PortalSystem *system);

#endif