#include "portal_renderer.h"

#include "scene.h"
#include "renderer.h"
#include "camera.h"
#include "physics.h"
#include "portal.h"
#include "prims.h"
#include "voxelWorld.h"

typedef struct {
    b3BodyId body;
    const GPUMesh *opaqueMesh;
    const GPUMesh *translucentMesh;
    const GPUTexture *texture;
    float boundsRadius;
} PortalRenderable;

static PortalRenderable *portalRenderables = NULL;
static size_t portalRenderableCount = 0;
static size_t portalRenderableCapacity = 0;
static bool portalRendererInitialized = false;
static bool portalSurfaceMeshReady = false;

typedef struct {
    PortalId portalId;
    uint16_t width;
    uint16_t height;
    GPURenderTarget target;
} PortalRenderTarget;

static PortalRenderTarget portalRenderTargets[PORTAL_RENDER_MAX];

static GPUMesh portalSurfaceMesh;

float portalSnapGridCoordinate(float value) {
    return roundf(value - 0.5f) + 0.5f;
}

bool portalRendererGetEnteringObjectClipPlane(
    b3BodyId body,
    float radius,
    float plane[4]
)
{
    if (!b3Body_IsValid(body))
        return false;

    b3WorldTransform transform = b3Body_GetTransform(body);
    b3Vec3 velocity = b3Body_GetLinearVelocity(body);

    for (size_t i = 0; i < portalSystem.count; ++i) {
        const Portal *portal = &portalSystem.portals[i];

        if (!portal->active ||
            portal->linked_id == PORTAL_NULL_ID)
            continue;

        const Portal *destination = portalGetConst(
            &portalSystem,
            portal->linked_id
        );

        if (!destination || !destination->active)
            continue;

        b3Vec3 localPosition = b3InvTransformWorldPoint(
            portal->transform,
            transform.p
        );

        if (localPosition.z <= 0.0f ||
            localPosition.z >= radius)
            continue;

        if (fabsf(localPosition.x) >
                portal->width * 0.5f + radius ||
            fabsf(localPosition.y) >
                portal->height * 0.5f + radius)
            continue;

        b3Vec3 normal = portalGetNormal(portal);

        float approachSpeed =
            velocity.x * normal.x +
            velocity.y * normal.y +
            velocity.z * normal.z;

        if (approachSpeed >= -PORTAL_CONTACT_EPSILON)
            continue;

        plane[0] = normal.x;
        plane[1] = normal.y;
        plane[2] = normal.z;
        plane[3] = -(
            normal.x * (float)portal->transform.p.x +
            normal.y * (float)portal->transform.p.y +
            normal.z * (float)portal->transform.p.z
        );

        return true;
    }

    return false;
}

void portalRendererRenderSplitObjects(void)
{
    if (!theWorldInitialized)
        return;

    for (size_t i = 0; i < portalRenderableCount;) {
        PortalRenderable *entry = &portalRenderables[i];

        if (!b3Body_IsValid(entry->body)) {
            if (i + 1 < portalRenderableCount) {
                memmove(
                    &portalRenderables[i],
                    &portalRenderables[i + 1],
                    (portalRenderableCount - i - 1) *
                        sizeof(*portalRenderables)
                );
            }

            --portalRenderableCount;
            continue;
        }

        ++i;
    }

    for (size_t p = 0; p < portalSystem.count; ++p) {
        const Portal *source = &portalSystem.portals[p];

        if (!source->active ||
            source->linked_id == PORTAL_NULL_ID)
            continue;

        const Portal *destination = portalGetConst(
            &portalSystem,
            source->linked_id
        );

        if (!destination || !destination->active)
            continue;

        b3Vec3 sourceNormal = portalGetNormal(source);

        /*
         * Retain the portion of the mapped object on the
         * viewer-facing side of the source portal.
         */
        float clipPlane[4] = {
            sourceNormal.x,
            sourceNormal.y,
            sourceNormal.z,
            -(
                sourceNormal.x * (float)source->transform.p.x +
                sourceNormal.y * (float)source->transform.p.y +
                sourceNormal.z * (float)source->transform.p.z
            )
        };

        rendererSetPortalClipPlane(true, clipPlane);

        for (size_t i = 0; i < portalRenderableCount; ++i) {
            const PortalRenderable *entry = &portalRenderables[i];

            b3WorldTransform bodyTransform;

            if (!physicsGetBodyTransform(
                entry->body,
                &bodyTransform
            ))
                continue;

            b3Vec3 localPosition = b3InvTransformWorldPoint(
                destination->transform,
                bodyTransform.p
            );

            float radius = entry->boundsRadius;

            /*
             * The body has crossed the destination plane,
             * but its trailing geometry has not cleared it.
             */
            if (localPosition.z < -0.001f ||
                localPosition.z >= radius)
                continue;

            /*
             * Broad-phase aperture test only. Do not require
             * the complete bounding sphere to fit.
             */
            if (fabsf(localPosition.x) >
                    destination->width * 0.5f + radius ||
                fabsf(localPosition.y) >
                    destination->height * 0.5f + radius)
                continue;

            b3WorldTransform mappedTransform =
                portalTransformWorldTransform(
                    destination,
                    source,
                    bodyTransform
                );

            versor rotation = {
                mappedTransform.q.v.x,
                mappedTransform.q.v.y,
                mappedTransform.q.v.z,
                mappedTransform.q.s
            };

            mat4 transform;
            glm_quat_mat4(rotation, transform);

            transform[3][0] = (float)mappedTransform.p.x;
            transform[3][1] = (float)mappedTransform.p.y;
            transform[3][2] = (float)mappedTransform.p.z;

            if (entry->opaqueMesh) {
                rendererDrawMesh(
                    entry->opaqueMesh,
                    basicProgram,
                    GAME_VIEW,
                    transform,
                    entry->texture
                );
            }

            if (entry->translucentMesh) {
                rendererDrawMeshTranslucent(
                    entry->translucentMesh,
                    basicProgram,
                    GAME_VIEW,
                    transform,
                    entry->texture
                );
            }
        }

        rendererSetPortalClipPlane(false, NULL);
    }
}

void portalRendererRegisterRenderable(
    b3BodyId body,
    const GPUMesh *opaqueMesh,
    const GPUMesh *translucentMesh,
    const GPUTexture *texture,
    float boundsRadius
) {
    if (!b3Body_IsValid(body))
        return;

    if ((!opaqueMesh || opaqueMesh->indexCount == 0) &&
        (!translucentMesh || translucentMesh->indexCount == 0))
        return;

    if (!isfinite(boundsRadius) || boundsRadius <= 0.0f)
        return;

    for (size_t i = 0; i < portalRenderableCount; ++i) {
        PortalRenderable *entry = &portalRenderables[i];

        if (!B3_ID_EQUALS(entry->body, body))
            continue;

        entry->opaqueMesh = opaqueMesh;
        entry->translucentMesh = translucentMesh;
        entry->texture = texture;
        entry->boundsRadius = boundsRadius;
        return;
    }

    if (portalRenderableCount == portalRenderableCapacity) {
        size_t capacity = portalRenderableCapacity
            ? portalRenderableCapacity * 2
            : 32;

        PortalRenderable *entries = realloc(
            portalRenderables,
            capacity * sizeof(*entries)
        );

        if (!entries)
            return;

        portalRenderables = entries;
        portalRenderableCapacity = capacity;
    }

    portalRenderables[portalRenderableCount++] = (PortalRenderable) {
        .body = body,
        .opaqueMesh = opaqueMesh,
        .translucentMesh = translucentMesh,
        .texture = texture,
        .boundsRadius = boundsRadius
    };
}

void portalRendererUnregisterRenderable(b3BodyId body)
{
    for (size_t i = 0; i < portalRenderableCount; ++i) {
        if (!B3_ID_EQUALS(portalRenderables[i].body, body))
            continue;

        if (i + 1 < portalRenderableCount) {
            memmove(
                &portalRenderables[i],
                &portalRenderables[i + 1],
                (portalRenderableCount - i - 1) *
                    sizeof(*portalRenderables)
            );
        }

        --portalRenderableCount;
        return;
    }
}

static bool portalCreateSurfaceMesh(void)
{
    Mesh mesh = {0};

    mesh.vertexCount = 4;
    mesh.indexCount = 6;

    mesh.vertices = SDL_calloc(
        mesh.vertexCount,
        sizeof(Vertex3D)
    );

    mesh.indices = SDL_malloc(
        mesh.indexCount * sizeof(uint32_t)
    );

    if (!mesh.vertices || !mesh.indices) {
        primitiveDestroy(&mesh);
        return false;
    }

    /*
     * Unit-sized XY plane.
     * Local +Z is the visible front of the portal.
     */
    const Vertex3D vertices[4] = {
        {
            .x = -0.5f, .y = -0.5f, .z = 0.0f,
            .nx = 0.0f, .ny = 0.0f, .nz = -1.0f,
            .u = 1.0f, .v = 1.0f,
            .r = 1.0f, .g = 1.0f, .b = 1.0f, .a = 1.0f
        },
        {
            .x = 0.5f, .y = -0.5f, .z = 0.0f,
            .nx = 0.0f, .ny = 0.0f, .nz = -1.0f,
            .u = 0.0f, .v = 1.0f,
            .r = 1.0f, .g = 1.0f, .b = 1.0f, .a = 1.0f
        },
        {
            .x = 0.5f, .y = 0.5f, .z = 0.0f,
            .nx = 0.0f, .ny = 0.0f, .nz = -1.0f,
            .u = 0.0f, .v = 0.0f,
            .r = 1.0f, .g = 1.0f, .b = 1.0f, .a = 1.0f
        },
        {
            .x = -0.5f, .y = 0.5f, .z = 0.0f,
            .nx = 0.0f, .ny = 0.0f, .nz = -1.0f,
            .u = 1.0f, .v = 0.0f,
            .r = 1.0f, .g = 1.0f, .b = 1.0f, .a = 1.0f
        }
    };

    const uint32_t indices[] = {
        0, 2, 1,
        0, 3, 2
    };

    memcpy(
        mesh.vertices,
        vertices,
        sizeof(vertices)
    );

    memcpy(
        mesh.indices,
        indices,
        sizeof(indices)
    );

    bool uploaded = rendererUploadMesh(
        &portalSurfaceMesh,
        &mesh
    );

    primitiveDestroy(&mesh);

    if (!uploaded)
        return false;

    portalSurfaceMeshReady = true;
    return true;
}

bool portalRendererInit(void)
{
    portalRendererShutdown();

    for (int i = 0; i < PORTAL_RENDER_MAX; ++i) {
        portalRenderTargets[i].target.frameBuffer.idx =
            (uint16_t)BGFX_INVALID_HANDLE;

        portalRenderTargets[i].target.texture.handle.idx =
            (uint16_t)BGFX_INVALID_HANDLE;
    }

    portalRendererInitialized = true;

    if (!portalCreateSurfaceMesh()) {
        SDL_Log("Failed to create portal surface mesh.");
        portalRendererShutdown();
        return false;
    }

    return true;
}


static void portalRenderIncomingObjects(
    const Portal *source,
    const Portal *destination,
    bgfx_view_id_t view
)
{
    if (!source || !destination)
        return;

    for (size_t i = 0; i < portalRenderableCount; ++i) {
        const PortalRenderable *entry = &portalRenderables[i];

        if (!b3Body_IsValid(entry->body))
            continue;

        b3WorldTransform bodyTransform;

        if (!physicsGetBodyTransform(
            entry->body,
            &bodyTransform
        ))
            continue;

        b3Vec3 localPosition = b3InvTransformWorldPoint(
            source->transform,
            bodyTransform.p
        );

        float radius = entry->boundsRadius;

        /*
         * The body is still on the entrance side, but
         * its leading geometry may already intersect
         * the portal plane.
         */
        if (localPosition.z <= 0.0f ||
            localPosition.z >= radius)
            continue;

        /*
         * Broad-phase aperture test. The shader's portal
         * plane clips the actual geometry.
         */
        if (fabsf(localPosition.x) >
                source->width * 0.5f + radius ||
            fabsf(localPosition.y) >
                source->height * 0.5f + radius)
            continue;

        b3Vec3 velocity = b3Body_GetLinearVelocity(entry->body);
        b3Vec3 normal = portalGetNormal(source);

        float approachSpeed =
            velocity.x * normal.x +
            velocity.y * normal.y +
            velocity.z * normal.z;

        if (approachSpeed >= -PORTAL_CONTACT_EPSILON)
            continue;

        /*
         * Map the approaching object into the destination
         * world. The portal view's existing clip plane
         * retains only the part beyond the destination plane.
         */
        b3WorldTransform mappedTransform =
            portalTransformWorldTransform(
                source,
                destination,
                bodyTransform
            );

        versor rotation = {
            mappedTransform.q.v.x,
            mappedTransform.q.v.y,
            mappedTransform.q.v.z,
            mappedTransform.q.s
        };

        mat4 transform;
        glm_quat_mat4(rotation, transform);

        transform[3][0] = (float)mappedTransform.p.x;
        transform[3][1] = (float)mappedTransform.p.y;
        transform[3][2] = (float)mappedTransform.p.z;

        if (entry->opaqueMesh) {
            rendererDrawMesh(
                entry->opaqueMesh,
                basicProgram,
                view,
                transform,
                entry->texture
            );
        }

        if (entry->translucentMesh) {
            rendererDrawMeshTranslucent(
                entry->translucentMesh,
                basicProgram,
                view,
                transform,
                entry->texture
            );
        }
    }
}


void portalRendererShutdown(void)
{
    if (!portalRendererInitialized)
        return;

    for (int i = 0; i < PORTAL_RENDER_MAX; ++i) {
        rendererDestroyRenderTarget(
            &portalRenderTargets[i].target
        );

        portalRenderTargets[i].portalId = PORTAL_NULL_ID;
        portalRenderTargets[i].width = 0;
        portalRenderTargets[i].height = 0;
    }

    if (portalSurfaceMeshReady) {
        rendererDestroyMesh(&portalSurfaceMesh);
        portalSurfaceMeshReady = false;
    }

    free(portalRenderables);
    portalRenderables = NULL;
    portalRenderableCount = 0;
    portalRenderableCapacity = 0;

    portalRendererInitialized = false;
}

static bool portalEnsureRenderTarget(
    size_t index,
    const Portal *portal
) {
    if (!portal ||
        index >= PORTAL_RENDER_MAX ||
        !portalRendererInitialized) {
        return false;
    }

    uint16_t width = PORTAL_RENDER_WIDTH;

    float aspect = portal->width / portal->height;

    uint16_t height = (uint16_t)lrintf(
        (float)width / aspect
    );

    if (height < PORTAL_RENDER_MIN_HEIGHT)
        height = PORTAL_RENDER_MIN_HEIGHT;

    if (height > PORTAL_RENDER_MAX_HEIGHT)
        height = PORTAL_RENDER_MAX_HEIGHT;

    PortalRenderTarget *entry = &portalRenderTargets[index];

    bool needsRecreation =
        entry->portalId != portal->id ||
        entry->width != width ||
        entry->height != height ||
        entry->target.frameBuffer.idx ==
            (uint16_t)BGFX_INVALID_HANDLE;

    if (!needsRecreation)
        return true;

    rendererDestroyRenderTarget(&entry->target);

    entry->portalId = portal->id;
    entry->width = width;
    entry->height = height;

    if (!rendererCreateRenderTarget(
        &entry->target,
        width,
        height
    )) {
        entry->portalId = PORTAL_NULL_ID;
        return false;
    }

    return true;
}

static b3Vec3 portalCameraVector(
    const vec3 vector
) {
    return (b3Vec3) {
        vector[0],
        vector[1],
        vector[2]
    };
}

static void portalBuildVirtualCamera(
    const struct Camera *sourceCamera,
    const Portal *sourcePortal,
    const Portal *destinationPortal,
    float aspect,
    struct Camera *outCamera
) {
    if (!sourceCamera ||
        !sourcePortal ||
        !destinationPortal ||
        !outCamera) {
        return;
    }

    *outCamera = *sourceCamera;

    b3Pos sourcePosition = {
        sourceCamera->position[0],
        sourceCamera->position[1],
        sourceCamera->position[2]
    };

    b3Pos mappedPosition = portalTransformPoint(
        sourcePortal,
        destinationPortal,
        sourcePosition
    );

    outCamera->position[0] = (float)mappedPosition.x;
    outCamera->position[1] = (float)mappedPosition.y;
    outCamera->position[2] = (float)mappedPosition.z;

    b3Vec3 mappedDirection = portalTransformVector(
        sourcePortal,
        destinationPortal,
        portalCameraVector(sourceCamera->direction)
    );

    b3Vec3 mappedUp = portalTransformVector(
        sourcePortal,
        destinationPortal,
        portalCameraVector(sourceCamera->up)
    );

    b3Vec3 mappedRight = portalTransformVector(
        sourcePortal,
        destinationPortal,
        portalCameraVector(sourceCamera->right)
    );

    outCamera->direction[0] = mappedDirection.x;
    outCamera->direction[1] = mappedDirection.y;
    outCamera->direction[2] = mappedDirection.z;

    outCamera->up[0] = mappedUp.x;
    outCamera->up[1] = mappedUp.y;
    outCamera->up[2] = mappedUp.z;

    outCamera->right[0] = mappedRight.x;
    outCamera->right[1] = mappedRight.y;
    outCamera->right[2] = mappedRight.z;

    glm_vec3_normalize(outCamera->direction);
    glm_vec3_normalize(outCamera->up);
    glm_vec3_normalize(outCamera->right);

    vec3 center;

    glm_vec3_add(
        outCamera->position,
        outCamera->direction,
        center
    );

    glm_lookat(
        outCamera->position,
        center,
        outCamera->up,
        outCamera->view
    );
  
    outCamera->aspect = aspect;
    
    glm_perspective(
        glm_rad(outCamera->fov),
        aspect,
        outCamera->zNear,
        outCamera->zFar,
        outCamera->proj
    );


    const bgfx_caps_t *caps = bgfx_get_caps();

    if (caps && !caps->homogeneousDepth) {
        // Convert OpenGL depth (-W..W) to BGFX zero-to-one depth (0..W).
        for (int column = 0; column < 4; ++column) {
            outCamera->proj[column][2] =
                0.5f * (
                    outCamera->proj[column][2] +
                    outCamera->proj[column][3]
                );
        }
    }

    mat4 viewProjection;

    glm_mat4_mul(
        outCamera->proj,
        outCamera->view,
        viewProjection
    );

    glm_frustum_planes(
        viewProjection,
        outCamera->frustum
    );
}

static void portalBuildSurfaceTransform(
    const Portal *portal,
    mat4 transform
) {
    versor rotation = {
        portal->transform.q.v.x,
        portal->transform.q.v.y,
        portal->transform.q.v.z,
        portal->transform.q.s
    };

    glm_quat_mat4(rotation, transform);

    vec3 scale = {
        portal->width,
        portal->height,
        1.0f
    };

    glm_scale(transform, scale);

    b3Vec3 normal = portalGetNormal(portal);

    const float surfaceOffset = 0.005f;

    transform[3][0] =
        (float)portal->transform.p.x +
        normal.x * surfaceOffset;

    transform[3][1] =
        (float)portal->transform.p.y +
        normal.y * surfaceOffset;

    transform[3][2] =
        (float)portal->transform.p.z +
        normal.z * surfaceOffset;
}

void portalRendererRender(void)
{
    if (!portalRendererInitialized ||
        !portalSurfaceMeshReady ||
        !theWorldInitialized) {
        return;
    }

    size_t portalCount = portalSystem.count;

    if (portalCount > PORTAL_RENDER_MAX)
        portalCount = PORTAL_RENDER_MAX;

    /*
     * Reserve views 0, 1, and 2 for the main world,
     * effects, and GUI. Portal views occupy 3 onward.
     */
    bgfx_view_id_t viewOrder[256];

    for (size_t i = 0; i < portalCount; ++i) {
        viewOrder[i] = (bgfx_view_id_t)(
            PORTAL_RENDER_VIEW_BASE + i
        );
    }

    /*
     * Render portal targets before the main view because
     * the main view samples their textures.
     */
    viewOrder[portalCount + 0] = GAME_VIEW;
    viewOrder[portalCount + 1] = GAME_EFFECTS_VIEW;
    viewOrder[portalCount + 2] = GUI_VIEW;

    bgfx_set_view_order(
        0,
        (uint16_t)(portalCount + 3),
        viewOrder
    );

    for (size_t i = 0; i < portalCount; ++i) {
        const Portal *portal = &portalSystem.portals[i];

        if (!portal->active ||
            portal->linked_id == PORTAL_NULL_ID) {
            continue;
        }

        const Portal *destination = portalGetConst(
            &portalSystem,
            portal->linked_id
        );

        if (!destination || !destination->active)
            continue;

        if (!portalEnsureRenderTarget(i, portal))
            continue;

        PortalRenderTarget *entry = &portalRenderTargets[i];

        const bgfx_view_id_t view = (bgfx_view_id_t)(
            PORTAL_RENDER_VIEW_BASE + i
        );

        struct Camera virtualCamera;

        portalBuildVirtualCamera(
            &camera,
            portal,
            destination,
            (float)entry->width / (float)entry->height,
            &virtualCamera
        );

        bgfx_set_view_frame_buffer(
            view,
            entry->target.frameBuffer
        );

        bgfx_set_view_rect(
            view,
            0,
            0,
            entry->width,
            entry->height,
            0.0f,
            1.0f
        );

        bgfx_set_view_clear(
            view,
            BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH,
            0x555555FF,
            1.0f,
            0
        );

        bgfx_set_view_transform(
            view,
            &virtualCamera.view[0][0],
            &virtualCamera.proj[0][0]
        );

        bgfx_touch(view);

        b3Vec3 normal = portalGetNormal(destination);

        float clipPlane[4] = {
            normal.x,
            normal.y,
            normal.z,
            -(
                normal.x * (float)destination->transform.p.x +
                normal.y * (float)destination->transform.p.y +
                normal.z * (float)destination->transform.p.z
            )
        };

        float cameraSide =
            normal.x * (
                virtualCamera.position[0] -
                (float)destination->transform.p.x
            ) +
            normal.y * (
                virtualCamera.position[1] -
                (float)destination->transform.p.y
            ) +
            normal.z * (
                virtualCamera.position[2] -
                (float)destination->transform.p.z
            );

        if (cameraSide > 0.0f) {
            for (int axis = 0; axis < 4; ++axis)
                clipPlane[axis] = -clipPlane[axis];
        }

        rendererSetPortalClipPlane(true, clipPlane);

        sceneRenderWorldPass(view, &virtualCamera);

        portalRenderIncomingObjects(
            portal,
            destination,
            view
        );

        rendererSetPortalClipPlane(false, NULL);
    }

    /*
     * Draw the portal surfaces into the main world view.
     */
    for (size_t i = 0; i < portalCount; ++i) {
        const Portal *portal = &portalSystem.portals[i];

        if (!portal->active ||
            portal->linked_id == PORTAL_NULL_ID) {
            continue;
        }

        const PortalRenderTarget *entry = &portalRenderTargets[i];

        if (entry->portalId != portal->id ||
            entry->target.texture.handle.idx ==
                (uint16_t)BGFX_INVALID_HANDLE) {
            continue;
        }

        mat4 transform;

        portalBuildSurfaceTransform(
            portal,
            transform
        );

        rendererDrawMeshNoEffects(
            &portalSurfaceMesh,
            basicProgram,
            GAME_VIEW,
            transform,
            &entry->target.texture
        );
    }
}