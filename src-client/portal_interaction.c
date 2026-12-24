#include "portal_interaction.h"

#include "camera.h"
#include "physics.h"
#include "portal.h"
#include "portal_renderer.h"
#include "voxelWorld.h"
#include "assembly.h"

#include <math.h>

static PortalId testPortalA = PORTAL_NULL_ID;
static PortalId testPortalB = PORTAL_NULL_ID;

static bool portalBuildPlacementTransform(
    const VoxelRayHit *hit,
    b3WorldTransform *transform
) {
    if (!hit || !hit->hit || !transform)
        return false;

    vec3 normal = {
        hit->hitNormal[0],
        hit->hitNormal[1],
        hit->hitNormal[2]
    };

    // Assembly raycasts return normals in assembly-local space.
    if (hit->source == VOXEL_SOURCE_ASSEMBLY) {
        VoxelAssembly *assembly = voxelWorldFindAssembly(
            &theWorld,
            hit->assemblyId
        );

        if (!assembly || !b3Body_IsValid(assembly->physicsBody))
            return false;

        b3WorldTransform bodyTransform;

        if (!physicsGetBodyTransform(
            assembly->physicsBody,
            &bodyTransform
        )) {
            return false;
        }

        versor rotation = {
            bodyTransform.q.v.x,
            bodyTransform.q.v.y,
            bodyTransform.q.v.z,
            bodyTransform.q.s
        };

        vec3 worldNormal;
        glm_quat_rotatev(rotation, normal, worldNormal);
        glm_vec3_copy(worldNormal, normal);
    }

    if (glm_vec3_norm(normal) < 0.0001f)
        return false;

    glm_vec3_normalize(normal);

    vec3 upReference;

    // Portal orientation is determined by the surface, never the camera.
    // Horizontal surfaces use world Z as the reference so portals lie flat.
    if (fabsf(normal[1]) > 0.999f) {
        glm_vec3_copy(
            (vec3){0.0f, 0.0f, 1.0f},
            upReference
        );
    }
    else {
        // Keep portals upright relative to world-up.
        glm_vec3_copy(
            (vec3){0.0f, 1.0f, 0.0f},
            upReference
        );

        // Project world-up onto the surface plane.
        glm_vec3_mulsubs(
            upReference,
            glm_vec3_dot(upReference, normal),
            normal
        );

        // A nearly vertical reference needs a different fallback.
        if (glm_vec3_norm(upReference) < 0.001f) {
            glm_vec3_copy(
                (vec3){0.0f, 0.0f, 1.0f},
                upReference
            );

            glm_vec3_mulsubs(
                upReference,
                glm_vec3_dot(upReference, normal),
                normal
            );
        }

        // Final fallback for unusual surface orientations.
        if (glm_vec3_norm(upReference) < 0.001f) {
            glm_vec3_copy(
                (vec3){1.0f, 0.0f, 0.0f},
                upReference
            );

            glm_vec3_mulsubs(
                upReference,
                glm_vec3_dot(upReference, normal),
                normal
            );
        }
    }

    glm_vec3_normalize(upReference);

    vec3 right;
    vec3 up;

    glm_vec3_cross(upReference, normal, right);
    glm_vec3_normalize(right);

    glm_vec3_cross(normal, right, up);
    glm_vec3_normalize(up);

    // Construct a rotation whose local +Z points along the hit normal.
    mat3 basis;

    basis[0][0] = right[0];
    basis[0][1] = right[1];
    basis[0][2] = right[2];

    basis[1][0] = up[0];
    basis[1][1] = up[1];
    basis[1][2] = up[2];

    basis[2][0] = normal[0];
    basis[2][1] = normal[1];
    basis[2][2] = normal[2];

    versor rotation;
    glm_mat3_quat(basis, rotation);

    transform->q = (b3Quat) {
        .v = {
            rotation[0],
            rotation[1],
            rotation[2]
        },
        .s = rotation[3]
    };

    vec3 hitPosition = {
        camera.position[0] +
            camera.direction[0] * hit->distance,
        camera.position[1] +
            camera.direction[1] * hit->distance,
        camera.position[2] +
            camera.direction[2] * hit->distance
    };

    float snappedRight = portalSnapGridCoordinate(
        glm_vec3_dot(hitPosition, right)
    );

    float snappedUp = roundf(glm_vec3_dot(hitPosition, up));

    float normalDistance = glm_vec3_dot(
        hitPosition,
        normal
    );

    transform->p.x =
        right[0] * snappedRight +
        up[0] * snappedUp +
        normal[0] * (normalDistance + PORTAL_PLACEMENT_CLEARANCE);

    transform->p.y =
        right[1] * snappedRight +
        up[1] * snappedUp +
        normal[1] * (normalDistance + PORTAL_PLACEMENT_CLEARANCE);

    transform->p.z =
        right[2] * snappedRight +
        up[2] * snappedUp +
        normal[2] * (normalDistance + PORTAL_PLACEMENT_CLEARANCE);

    return true;
}

float portalSnapGridCoordinate(float value) {
    return roundf(value - 0.5f) + 0.5f;
}

bool portalInteractionPlaceTestPortal(
    const VoxelRayHit *hit,
    bool portalA
) {
    b3WorldTransform transform;

    if (!portalBuildPlacementTransform(hit, &transform))
        return false;

    PortalId *id = portalA
        ? &testPortalA
        : &testPortalB;

    if (*id != PORTAL_NULL_ID &&
        portalGet(&portalSystem, *id)) {
        if (!portalSetTransform(
            &portalSystem,
            *id,
            transform
        )) {
            return false;
        }
    }
    else {
        *id = portalCreate(
            &portalSystem,
            transform,
            PORTAL_PLACEMENT_WIDTH,
            PORTAL_PLACEMENT_HEIGHT
        );

        if (*id == PORTAL_NULL_ID)
            return false;
    }

    if (
        testPortalA != PORTAL_NULL_ID &&
        testPortalB != PORTAL_NULL_ID
    ) {
        portalLink(
            &portalSystem,
            testPortalA,
            testPortalB
        );

        portalSetSize(
            &portalSystem,
            *id,
            PORTAL_PLACEMENT_WIDTH,
            PORTAL_PLACEMENT_HEIGHT
        );
    }

    return true;
}

void portalInteractionReset(void)
{
    testPortalA = PORTAL_NULL_ID;
    testPortalB = PORTAL_NULL_ID;
}

void createTestPortalPair() {
    b3WorldTransform portal_a = {
        .p = {0.0, -5.0, 0.0},
        .q = b3Quat_identity
    };

    b3WorldTransform portal_b = {
        .p = {20.0, -5.0, 0.0},
        .q = b3Quat_identity
    };

    testPortalA = portalCreate(
        &portalSystem,
        portal_a,
        2.0f,
        3.0f
    );

    testPortalB = portalCreate(
        &portalSystem,
        portal_b,
        2.0f,
        3.0f
    );

    portalLink(
        &portalSystem,
        testPortalA,
        testPortalB
    );
}