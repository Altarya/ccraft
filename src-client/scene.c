#include "scene.h"

#include "debug.h"
#include "gui.h"
#include "luaengine.h"
#include "renderer.h"
#include "sound.h"
#include "voxelWorld.h"
#include "district.h"
#include "corner.h"
#include "assembly.h"
#include "player.h"
#include "window.h"
#include "selection.h"
#include "voxel_geometry.h"
#include "terrain_mesh_jobs.h"
#include "voxel_atlas.h"
#include "fluid_sim.h"
#include "cloudCover.h"
#include "portal.h"
#include "camera.h"
#include "terrain.h"

gameStateList gameState = 0;
gameScene gameSceneList[3] = {0};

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

static VoxelSelection voxelSelection;
static VoxelRayHit hit = {0};

bool theWorldInitialized = false;
static void *loadingScreenDoc = NULL;
static void *HUDDoc = NULL;

void sceneRenderWorldPass(
    bgfx_view_id_t view,
    const struct Camera *renderCamera
);

#define PORTAL_RENDER_VIEW_BASE 3
#define PORTAL_RENDER_MAX 253
#define PORTAL_RENDER_WIDTH 512
#define PORTAL_RENDER_MIN_HEIGHT 128
#define PORTAL_RENDER_MAX_HEIGHT 1024
#define PORTAL_PLACEMENT_CLEARANCE 0.15f
#define PORTAL_PLACEMENT_WIDTH  1.25f
#define PORTAL_PLACEMENT_HEIGHT 2.0f

static float portalSnapGridCoordinate(float value) {
    return roundf(value - 0.5f) + 0.5f;
}

static PortalId testPortalA = PORTAL_NULL_ID;
static PortalId testPortalB = PORTAL_NULL_ID;

typedef struct {
    PortalId portalId;
    uint16_t width;
    uint16_t height;
    GPURenderTarget target;
} PortalRenderTarget;

static PortalRenderTarget portalRenderTargets[PORTAL_RENDER_MAX];

static GPUMesh portalSurfaceMesh;
static bool portalSurfaceMeshReady = false;
static bool portalRenderingInitialized = false;
static bool portalRenderingInit(void);
static void portalRenderingShutdown(void);
static void portalRenderingRender(void);

static b3BodyId physicsTestPlatformBody = {0};
static b3BodyId physicsTestBodies[6] = {0};
static GPUMesh physicsTestMeshes[8];

static bool physicsTestMeshReady[5] = { false };
static bool physicsTestSceneInitialized = false;

static vec3 physicsTestPlatformPosition = {
    0.0f, 0.0f, 0.0f
};

#define MAX_THROWN_CUBES 256

static b3BodyId thrownCubes[MAX_THROWN_CUBES] = {0};
static int thrownCubeCount = 0;

#define BLOCK_INTERACTION_RANGE 8.0f

int selectedBlockType = BLOCK_GRASS;
int selectedBlockWidth = BLOCK_MAX_DIMENSION;
int selectedBlockHeight = BLOCK_MAX_DIMENSION;
int selectedBlockDepth = BLOCK_MAX_DIMENSION;
int selectedBlockShape = BLOCK_SHAPE_CUBE;

const char *sceneGetSelectedMaterialName(bool *isFluid)
{
    if (isFluid)
        *isFluid = false;

    if (!voxelContentDefinitions.initialized)
        return NULL;

    const size_t blockCount =
        voxelContentDefinitions.blockCount;

    const size_t fluidCount =
        voxelContentDefinitions.fluidCount;

    if (selectedBlockType <= 0)
        return NULL;

    const ContentDefinition *definition = NULL;

    if ((size_t)selectedBlockType < blockCount) {
        definition = definitionGetBlock(
            &voxelContentDefinitions,
            (uint8_t)selectedBlockType
        );
    }
    else {
        size_t fluidId =
            (size_t)selectedBlockType - blockCount + 1;

        if (fluidId > fluidCount)
            return NULL;

        definition = definitionGetFluid(
            &voxelContentDefinitions,
            (uint8_t)fluidId
        );

        if (isFluid)
            *isFluid = true;
    }

    if (!definition)
        return NULL;

    if (definition->displayName && definition->displayName[0])
        return definition->displayName;

    return definition->name;
}

static BlockRotation getPlacementRotation(
    const VoxelRayHit *hit
) {
    /*
     * Camera direction points away from the player.
     * Use the opposite direction to orient shapes toward them.
     */
    float towardPlayerX = -camera.direction[0];
    float towardPlayerZ = -camera.direction[2];

    BlockRotation rotation;

    /*
     * Choose the nearest horizontal cardinal direction.
     */
    if (fabsf(towardPlayerX) >= fabsf(towardPlayerZ)) {
        rotation = towardPlayerX >= 0.0f
            ? BLOCK_ROT_180
            : BLOCK_ROT_0;
    }
    else {
        rotation = towardPlayerZ >= 0.0f
            ? BLOCK_ROT_270
            : BLOCK_ROT_90;
    }

    if (hit && hit->hit && (
        selectedBlockShape == BLOCK_SHAPE_RAMP ||
        selectedBlockShape == BLOCK_SHAPE_CORNER_SLOPE) &&
        (hit->normalX != 0 || hit->normalZ != 0)
    ) {
        int highX = -hit->normalX;
        int highZ = -hit->normalZ;

        if (abs(highX) >= abs(highZ)) {
            rotation = highX >= 0
                ? BLOCK_ROT_0
                : BLOCK_ROT_180;
        }
        else {
            rotation = highZ >= 0
                ? BLOCK_ROT_90
                : BLOCK_ROT_270;
        }
    }

    return rotation;
}

static Block getSelectedBlock(const VoxelRayHit *hit) {
    Block block = voxelBlockCreate(
        (uint8_t)selectedBlockType
    );

    block.shape = (uint8_t)selectedBlockShape;

    block.width = (uint8_t)selectedBlockWidth;
    block.height = (uint8_t)selectedBlockHeight;
    block.depth = (uint8_t)selectedBlockDepth;

    if (block.shape != BLOCK_SHAPE_CUBE) {
        block.rotation = (uint8_t)getPlacementRotation(hit);
    }

    return block;
}

static void setScene(gameStateList _scene) {
    gameState = _scene;
}

static void destroyPhysicsTestScene(void) {
    for (int i = 0; i < 3; ++i) {
        if (b3Body_IsValid(physicsTestBodies[i]))
            physicsDestroyBody(physicsTestBodies[i]);

        physicsTestBodies[i] = b3_nullBodyId;
    }

    if (b3Body_IsValid(physicsTestPlatformBody))
        physicsDestroyBody(physicsTestPlatformBody);

    physicsTestPlatformBody = b3_nullBodyId;

    for (int i = 0; i < 5; ++i) {
        if (physicsTestMeshReady[i]) {
            rendererDestroyMesh(&physicsTestMeshes[i]);
            physicsTestMeshReady[i] = false;
        }
    }

    for (int i = 0; i < thrownCubeCount; ++i) {
        if (b3Body_IsValid(thrownCubes[i]))
            physicsDestroyBody(thrownCubes[i]);

        thrownCubes[i] = b3_nullBodyId;
    }

    thrownCubeCount = 0;
    physicsTestSceneInitialized = false;
}

static bool uploadPhysicsTestMesh(int index, Mesh *mesh) {
    if (!mesh)
        return false;

    bool success = rendererUploadMesh(
        &physicsTestMeshes[index],
        mesh
    );

    primitiveDestroy(mesh);

    if (success)
        physicsTestMeshReady[index] = true;

    return success;
}

static bool createPhysicsTestScene(void) {
    if (physicsTestSceneInitialized)
        return true;

    physicsTestPlatformBody = b3_nullBodyId;

    for (int i = 0; i < 3; ++i)
        physicsTestBodies[i] = b3_nullBodyId;

    vec3 forward = {
        camera.direction[0],
        0.0f,
        camera.direction[2]
    };

    if (glm_vec3_norm(forward) < 0.001f) {
        glm_vec3_copy(
            (vec3){ 0.0f, 0.0f, -1.0f },
            forward
        );
    }

    glm_vec3_normalize(forward);

    vec3 right = {
        -forward[2],
        0.0f,
        forward[0]
    };

    glm_vec3_scale(
        forward,
        7.0f,
        physicsTestPlatformPosition
    );

    glm_vec3_add(
        physicsTestPlatformPosition,
        camera.position,
        physicsTestPlatformPosition
    );

    physicsTestPlatformPosition[1] =
        camera.position[1] + 2.5f;

    const float platformWidth = 15.0f;
    const float platformDepth = 8.0f;

    Mesh platform = primitivePlane(
        platformWidth,
        platformDepth,
        (vec4){ 1.0f, 0.15f, 0.65f, 1.0f }
    );

    if (!uploadPhysicsTestMesh(0, &platform))
        goto fail;

    physicsTestPlatformBody = physicsCreateStaticPlane(
        (b3Pos){
            physicsTestPlatformPosition[0],
            physicsTestPlatformPosition[1],
            physicsTestPlatformPosition[2]
        },
        platformWidth,
        platformDepth
    );

    if (!b3Body_IsValid(physicsTestPlatformBody))
        goto fail;

    vec3 objectPosition;

    glm_vec3_scale(right, -2.5f, objectPosition);
    glm_vec3_add(
        objectPosition,
        physicsTestPlatformPosition,
        objectPosition
    );
    objectPosition[1] += 8.0f;

    float cubeHalf = 0.5f;
    physicsTestBodies[0] = physicsCreateDynamicBox(
        (b3Pos){
            objectPosition[0],
            objectPosition[1],
            objectPosition[2]
        },
        (b3Vec3){ cubeHalf, cubeHalf, cubeHalf },
        1.0f
    );

    if (!b3Body_IsValid(physicsTestBodies[0]))
        goto fail;

    physicsTestBodies[3] = physicsCreateDynamicBox(
        (b3Pos){
            objectPosition[0]+0.75f+0.5f+0.25f+0.3f,
            objectPosition[1],
            objectPosition[2]
        },
        (b3Vec3){ cubeHalf*0.25f, cubeHalf*0.25f, cubeHalf*0.25f },
        1.0f
    );

    if (!b3Body_IsValid(physicsTestBodies[3]))
        goto fail;

    physicsTestBodies[4] = physicsCreateDynamicBox(
        (b3Pos){
            objectPosition[0]+0.75f+0.5f+0.1f,
            objectPosition[1],
            objectPosition[2]
        },
        (b3Vec3){ cubeHalf*0.5f, cubeHalf*0.5f, cubeHalf*0.5f },
        1.0f
    );

    if (!b3Body_IsValid(physicsTestBodies[3]))
        goto fail;

    physicsTestBodies[5] = physicsCreateDynamicBox(
        (b3Pos){
            objectPosition[0]+0.75f,
            objectPosition[1],
            objectPosition[2]
        },
        (b3Vec3){ cubeHalf*0.75f, cubeHalf*0.75f, cubeHalf*0.75f },
        1.0f
    );

    if (!b3Body_IsValid(physicsTestBodies[3]))
        goto fail;

    glm_vec3_copy(
        physicsTestPlatformPosition,
        objectPosition
    );
    objectPosition[1] += 5.0f;

    physicsTestBodies[1] = physicsCreateDynamicSphere(
        (b3Pos){
            objectPosition[0],
            objectPosition[1],
            objectPosition[2]
        },
        0.5f,
        1.0f
    );

    if (!b3Body_IsValid(physicsTestBodies[1]))
        goto fail;

    glm_vec3_scale(right, 2.5f, objectPosition);
    glm_vec3_add(
        objectPosition,
        physicsTestPlatformPosition,
        objectPosition
    );
    objectPosition[1] += 6.0f;

    physicsTestBodies[2] = physicsCreateDynamicCapsule(
        (b3Pos){
            objectPosition[0],
            objectPosition[1],
            objectPosition[2]
        },
        0.4f,
        0.6f,
        1.0f
    );

    if (!b3Body_IsValid(physicsTestBodies[2]))
        goto fail;

    Mesh cube = primitiveCube(
        1.0f,
        (vec4){ 1.0f, 0.45f, 0.1f, 1.0f }
    );

    Mesh cube3 = primitiveCube(
        0.5f/2.0f,
        (vec4){ 1.0f, 0.75f, 0.5f, 1.0f }
    );

    Mesh cube4 = primitiveCube(
        0.5f,
        (vec4){ 1.0f, 0.95f, 0.8f, 1.0f }
    );

    Mesh cube5 = primitiveCube(
        0.75f,
        (vec4){ 0.5f, 1.0f, 0.9f, 1.0f }
    );

    if (!uploadPhysicsTestMesh(1, &cube))
        goto fail;

    Mesh sphere = primitiveSphere(
        0.5f,
        24,
        16,
        (vec4){ 0.1f, 0.75f, 1.0f, 1.0f }
    );

    if (!uploadPhysicsTestMesh(2, &sphere))
        goto fail;

    Mesh capsule = primitiveCapsule(
        0.4f,
        0.6f,
        24,
        8,
        (vec4){ 0.3f, 1.0f, 0.3f, 1.0f }
    );

    if (!uploadPhysicsTestMesh(3, &capsule))
        goto fail;

    Mesh cube2 = primitiveCube(
        1.0f,
        (vec4){ 1.0f, 1.0f, 1.0f, 1.0f }
    );

    if (!uploadPhysicsTestMesh(4, &cube2))
        goto fail;

    if (!uploadPhysicsTestMesh(5, &cube3))
        goto fail;

    if (!uploadPhysicsTestMesh(6, &cube4))
        goto fail;

    if (!uploadPhysicsTestMesh(7, &cube5))
        goto fail;

    physicsTestSceneInitialized = true;

    SDL_Log("Physics test scene created.");

    return true;

fail:
    SDL_Log("Failed to create physics test scene.");
    destroyPhysicsTestScene();
    return false;
}

static void throwCubeFromCamera(void) {
    if (!physicsTestSceneInitialized)
        return;

    b3Pos origin = {
        camera.position[0],
        camera.position[1],
        camera.position[2]
    };

    b3Vec3 direction = {
        camera.direction[0],
        camera.direction[1],
        camera.direction[2]
    };

    b3BodyId cube = physicsThrowCube(origin, direction);

    if (!b3Body_IsValid(cube))
        return;

    if (thrownCubeCount >= MAX_THROWN_CUBES) {
        physicsDestroyBody(thrownCubes[0]);

        for (int i = 1; i < MAX_THROWN_CUBES; ++i)
            thrownCubes[i - 1] = thrownCubes[i];

        --thrownCubeCount;
    }

    thrownCubes[thrownCubeCount++] = cube;
}

// --------------------------------------------------
// Rendering helpers
// --------------------------------------------------

static bool cornerInFrustum(
    const struct Camera *renderCamera,
    const vec3 position
) {
    if (!renderCamera)
        return false;

    const float halfSize = CORNER_SIZE * 0.5f;

    const float centerX = position[0] + halfSize;
    const float centerY = position[1] + halfSize;
    const float centerZ = position[2] + halfSize;

    for (int i = 0; i < 6; ++i) {
        const float *plane = renderCamera->frustum[i];

        const float distance =
            plane[0] * centerX +
            plane[1] * centerY +
            plane[2] * centerZ +
            plane[3];

        const float radius = halfSize * (
            fabsf(plane[0]) +
            fabsf(plane[1]) +
            fabsf(plane[2])
        );

        if (distance + radius < 0.0f)
            return false;
    }

    return true;
}

static void getCornerWorldPosition(
    const District *district,
    const Corner *corner,
    vec3 position
) {
    position[0] = (float)(
        district->x * DISTRICT_SIZE +
        corner->x * CORNER_SIZE
    );

    position[1] = (float)(
        district->y * DISTRICT_SIZE +
        corner->y * CORNER_SIZE
    );

    position[2] = (float)(
        district->z * DISTRICT_SIZE +
        corner->z * CORNER_SIZE
    );
}


static bool portalGetEnteringObjectClipPlane(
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

static void renderPhysicsTestBody(
    b3BodyId bodyId,
    const GPUMesh *mesh,
    GPUTexture *tex,
    bgfx_view_id_t view
) {
    if (!b3Body_IsValid(bodyId) || !mesh)
        return;

    b3WorldTransform bodyTransform;

    if (!physicsGetBodyTransform(bodyId, &bodyTransform))
        return;

    versor rotation = {
        bodyTransform.q.v.x,
        bodyTransform.q.v.y,
        bodyTransform.q.v.z,
        bodyTransform.q.s
    };

    mat4 transform;

    glm_quat_mat4(rotation, transform);

    transform[3][0] = (float)bodyTransform.p.x;
    transform[3][1] = (float)bodyTransform.p.y;
    transform[3][2] = (float)bodyTransform.p.z;

    scenePortalRegisterRenderable(
        bodyId,
        mesh,
        NULL,
        tex,
        1.0f
    );

    float clipPlane[4];

    bool clippedEnteringObject =
        view == GAME_VIEW &&
        portalGetEnteringObjectClipPlane(
            bodyId,
            1.0f,
            clipPlane
        );

    if (clippedEnteringObject)
        rendererSetPortalClipPlane(true, clipPlane);

    rendererDrawMesh(mesh, basicProgram, view, transform, tex);

    if (clippedEnteringObject)
        rendererSetPortalClipPlane(false, NULL);
}

static float voxelAssemblyBoundingRadius(
    const VoxelAssembly *assembly
);

static void renderVoxelAssembly(
    const VoxelAssembly *assembly,
    bgfx_view_id_t view,
    const struct Camera *renderCamera
) {
    if (
        !assembly ||
        (
            assembly->mesh.opaque.indexCount == 0 &&
            assembly->mesh.translucent.indexCount == 0
        )
    )
        return;

    if (!b3Body_IsValid(assembly->physicsBody))
        return;

    b3WorldTransform bodyTransform;

    if (!physicsGetBodyTransform(
        assembly->physicsBody,
        &bodyTransform
    )) {
        return;
    }

    vec3 position = {
        (float)bodyTransform.p.x,
        (float)bodyTransform.p.y,
        (float)bodyTransform.p.z
    };

    if (!cornerInFrustum(renderCamera, position))
        return;

    versor rotation = {
        bodyTransform.q.v.x,
        bodyTransform.q.v.y,
        bodyTransform.q.v.z,
        bodyTransform.q.s
    };

    mat4 transform;

    glm_quat_mat4(rotation, transform);

    transform[3][0] = (float)bodyTransform.p.x;
    transform[3][1] = (float)bodyTransform.p.y;
    transform[3][2] = (float)bodyTransform.p.z;

    scenePortalRegisterRenderable(
        assembly->physicsBody,
        &assembly->opaqueGpuMesh,
        &assembly->translucentGpuMesh,
        voxelAtlasGetTexture(),
        voxelAssemblyBoundingRadius(assembly)
    );

    const GPUTexture *atlas = voxelAtlasGetTexture();

    float clipPlane[4];

    bool clippedEnteringObject =
        view == GAME_VIEW &&
        portalGetEnteringObjectClipPlane(
            assembly->physicsBody,
            voxelAssemblyBoundingRadius(assembly),
            clipPlane
        );

    if (clippedEnteringObject)
        rendererSetPortalClipPlane(true, clipPlane);

    rendererDrawMesh(
        &assembly->opaqueGpuMesh,
        basicProgram,
        view,
        transform,
        atlas
    );

    rendererDrawMeshTranslucent(
        &assembly->translucentGpuMesh,
        basicProgram,
        view,
        transform,
        atlas
    );

    if (clippedEnteringObject)
        rendererSetPortalClipPlane(false, NULL);
}


/*
 * Returns a conservative bounding sphere radius for an assembly.
 * Each block is bounded by its complete 1x1x1 local cell.
 */
static float voxelAssemblyBoundingRadius(
    const VoxelAssembly *assembly
) {
    if (!assembly)
        return 0.0f;

    double maxDistanceSquared = 0.0;
    bool foundBlock = false;

    for (c_each(it, AssemblyBlockMap, assembly->blocks)) {
        const AssemblyBlockKey *key = &it.ref->first;

        double x[2] = {
            (double)key->x,
            (double)key->x + 1.0
        };

        double y[2] = {
            (double)key->y,
            (double)key->y + 1.0
        };

        double z[2] = {
            (double)key->z,
            (double)key->z + 1.0
        };

        for (int ix = 0; ix < 2; ++ix) {
            for (int iy = 0; iy < 2; ++iy) {
                for (int iz = 0; iz < 2; ++iz) {
                    double distanceSquared =
                        x[ix] * x[ix] +
                        y[iy] * y[iy] +
                        z[iz] * z[iz];

                    if (distanceSquared > maxDistanceSquared)
                        maxDistanceSquared = distanceSquared;
                }
            }
        }

        foundBlock = true;
    }

    if (!foundBlock)
        return 0.0f;

    float radius = (float)sqrt(maxDistanceSquared);

    return isfinite(radius) ? radius : 0.0f;
}

static void renderPortalSplitObjects(void)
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

// --------------------------------------------------
// Voxel raycasting
// --------------------------------------------------

static bool rayTriangleIntersection(
    const vec3 origin,
    const vec3 direction,
    const vec3 a,
    const vec3 b,
    const vec3 c,
    float *outDistance
) {
    const float epsilon = 0.000001f;

    vec3 edge1, edge2;
    glm_vec3_sub(b, a, edge1);
    glm_vec3_sub(c, a, edge2);

    vec3 p;
    glm_vec3_cross(direction, edge2, p);

    const float determinant = glm_vec3_dot(edge1, p);

    if (fabsf(determinant) < epsilon)
        return false;

    const float inverseDeterminant = 1.0f / determinant;

    vec3 t;
    glm_vec3_sub(origin, a, t);

    const float u = glm_vec3_dot(t, p) * inverseDeterminant;

    if (u < 0.0f || u > 1.0f)
        return false;

    vec3 q;
    glm_vec3_cross(t, edge1, q);

    const float v = glm_vec3_dot(direction, q) * inverseDeterminant;

    if (v < 0.0f || u + v > 1.0f)
        return false;

    const float distance =
        glm_vec3_dot(edge2, q) * inverseDeterminant;

    if (distance < 0.0f)
        return false;

    *outDistance = distance;

    return true;
}

static void setDominantNormal(VoxelRayHit *hit) {
    const float x = fabsf(hit->hitNormal[0]);
    const float y = fabsf(hit->hitNormal[1]);
    const float z = fabsf(hit->hitNormal[2]);

    hit->normalX = 0;
    hit->normalY = 0;
    hit->normalZ = 0;

    if (x >= y && x >= z) {
        hit->normalX = hit->hitNormal[0] >= 0.0f ? 1 : -1;
    }
    else if (y >= x && y >= z) {
        hit->normalY = hit->hitNormal[1] >= 0.0f ? 1 : -1;
    }
    else {
        hit->normalZ = hit->hitNormal[2] >= 0.0f ? 1 : -1;
    }
}

static bool raycastVoxelGrid(
    vec3 origin,
    vec3 direction,
    float maxDistance,
    Block (*getBlock)(
        int64_t,
        int64_t,
        int64_t,
        void *
    ),
    void *context,
    VoxelRayHit *outHit
) {
    if (!getBlock || !outHit)
        return false;

    int64_t x = (int64_t)floorf(origin[0]);
    int64_t y = (int64_t)floorf(origin[1]);
    int64_t z = (int64_t)floorf(origin[2]);

    const int stepX = direction[0] > 0.0f ? 1 : -1;
    const int stepY = direction[1] > 0.0f ? 1 : -1;
    const int stepZ = direction[2] > 0.0f ? 1 : -1;

    const float infinity = INFINITY;

    const float deltaX = direction[0] != 0.0f
        ? fabsf(1.0f / direction[0])
        : infinity;

    const float deltaY = direction[1] != 0.0f
        ? fabsf(1.0f / direction[1])
        : infinity;

    const float deltaZ = direction[2] != 0.0f
        ? fabsf(1.0f / direction[2])
        : infinity;

    float maxX = direction[0] > 0.0f
        ? ((float)x + 1.0f - origin[0]) * deltaX
        : direction[0] < 0.0f
            ? (origin[0] - (float)x) * deltaX
            : infinity;

    float maxY = direction[1] > 0.0f
        ? ((float)y + 1.0f - origin[1]) * deltaY
        : direction[1] < 0.0f
            ? (origin[1] - (float)y) * deltaY
            : infinity;

    float maxZ = direction[2] > 0.0f
        ? ((float)z + 1.0f - origin[2]) * deltaZ
        : direction[2] < 0.0f
            ? (origin[2] - (float)z) * deltaZ
            : infinity;

    float cellEntryDistance = 0.0f;

    while (cellEntryDistance <= maxDistance) {
        const Block block = getBlock(x, y, z, context);

        if (block.type != BLOCK_AIR) {
            VoxelGeometry geometry = {0};

            if (voxelBuildBlockGeometry(block, &geometry)) {
                float closestDistance = INFINITY;
                uint32_t closestTriangle = UINT32_MAX;

                vec3 localOrigin = {
                    origin[0] - (float)x,
                    origin[1] - (float)y,
                    origin[2] - (float)z
                };

                for (
                    uint32_t i = 0;
                    i + 2 < geometry.indexCount;
                    i += 3
                ) {
                    const uint32_t ia = geometry.indices[i];
                    const uint32_t ib = geometry.indices[i + 1];
                    const uint32_t ic = geometry.indices[i + 2];

                    const Vertex3D *va = &geometry.vertices[ia];
                    const Vertex3D *vb = &geometry.vertices[ib];
                    const Vertex3D *vc = &geometry.vertices[ic];

                    const vec3 a = { va->x, va->y, va->z };
                    const vec3 b = { vb->x, vb->y, vb->z };
                    const vec3 c = { vc->x, vc->y, vc->z };

                    float triangleDistance;

                    if (!rayTriangleIntersection(
                        localOrigin,
                        direction,
                        a,
                        b,
                        c,
                        &triangleDistance
                    )) {
                        continue;
                    }

                    /*
                     * Ignore intersections behind the current DDA cell.
                     * A small tolerance avoids rejecting shared boundaries.
                     */
                    if (
                        triangleDistance + 0.0001f <
                        cellEntryDistance
                    ) {
                        continue;
                    }

                    if (
                        triangleDistance > maxDistance ||
                        triangleDistance >= closestDistance
                    ) {
                        continue;
                    }

                    closestDistance = triangleDistance;
                    closestTriangle = i;
                }

                if (closestTriangle != UINT32_MAX) {
                    const uint32_t ia = geometry.indices[closestTriangle];
                    const uint32_t ib = geometry.indices[closestTriangle + 1];
                    const uint32_t ic = geometry.indices[closestTriangle + 2];

                    const Vertex3D *va = &geometry.vertices[ia];
                    const Vertex3D *vb = &geometry.vertices[ib];
                    const Vertex3D *vc = &geometry.vertices[ic];

                    const vec3 a = { va->x, va->y, va->z };
                    const vec3 b = { vb->x, vb->y, vb->z };
                    const vec3 c = { vc->x, vc->y, vc->z };

                    outHit->hit = true;
                    outHit->block = block;
                    outHit->blockType = (BlockType)block.type;

                    outHit->x = x;
                    outHit->y = y;
                    outHit->z = z;

                    outHit->distance = closestDistance;

                    outHit->hitPosition[0] =
                        localOrigin[0] + direction[0] * closestDistance;

                    outHit->hitPosition[1] =
                        localOrigin[1] + direction[1] * closestDistance;

                    outHit->hitPosition[2] =
                        localOrigin[2] + direction[2] * closestDistance;

                    outHit->hitTriangle[0][0] = va->x;
                    outHit->hitTriangle[0][1] = va->y;
                    outHit->hitTriangle[0][2] = va->z;

                    outHit->hitTriangle[1][0] = vb->x;
                    outHit->hitTriangle[1][1] = vb->y;
                    outHit->hitTriangle[1][2] = vb->z;

                    outHit->hitTriangle[2][0] = vc->x;
                    outHit->hitTriangle[2][1] = vc->y;
                    outHit->hitTriangle[2][2] = vc->z;

                    outHit->hitNormal[0] = va->nx + vb->nx + vc->nx;
                    outHit->hitNormal[1] = va->ny + vb->ny + vc->ny;
                    outHit->hitNormal[2] = va->nz + vb->nz + vc->nz;

                    if (glm_vec3_norm(outHit->hitNormal) < 0.00001f) {
                        vec3 edge1, edge2;

                        glm_vec3_sub(b, a, edge1);
                        glm_vec3_sub(c, a, edge2);

                        glm_vec3_cross(edge1, edge2, outHit->hitNormal);
                    }

                    glm_vec3_normalize(outHit->hitNormal);

                    setDominantNormal(outHit);

                    voxelGeometryDestroy(&geometry);
                    return true;
                }

                voxelGeometryDestroy(&geometry);
            }
        }

        if (maxX < maxY && maxX < maxZ) {
            cellEntryDistance = maxX;
            maxX += deltaX;
            x += stepX;
        }
        else if (maxY < maxZ) {
            cellEntryDistance = maxY;
            maxY += deltaY;
            y += stepY;
        }
        else {
            cellEntryDistance = maxZ;
            maxZ += deltaZ;
            z += stepZ;
        }
    }

    return false;
}

// --------------------------------------------------
// Terrain block access
// --------------------------------------------------

static Block getTerrainBlock(
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ
) {
    int64_t cornerX = floorDivInt64(worldX, CORNER_SIZE);
    int64_t cornerY = floorDivInt64(worldY, CORNER_SIZE);
    int64_t cornerZ = floorDivInt64(worldZ, CORNER_SIZE);

    int64_t districtX = floorDivInt64(
        cornerX,
        DISTRICT_CORNER_COUNT
    );

    int64_t districtY = floorDivInt64(
        cornerY,
        DISTRICT_CORNER_COUNT
    );

    int64_t districtZ = floorDivInt64(
        cornerZ,
        DISTRICT_CORNER_COUNT
    );

    District *district = voxelWorldFindDistrict(
        &theWorld,
        districtX,
        districtY,
        districtZ
    );

    if (!district)
        return voxelBlockCreate(BLOCK_AIR);

    int64_t localX =
        positiveMod32(cornerX) * CORNER_SIZE +
        positiveMod32(worldX);

    int64_t localY =
        positiveMod32(cornerY) * CORNER_SIZE +
        positiveMod32(worldY);

    int64_t localZ =
        positiveMod32(cornerZ) * CORNER_SIZE +
        positiveMod32(worldZ);

    return voxelDistrictGetBlock(
        district,
        localX,
        localY,
        localZ
    );
}

static Corner *getOrCreateTerrainCorner(
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ,
    int64_t *outCornerX,
    int64_t *outCornerY,
    int64_t *outCornerZ
) {
    int64_t cornerX = floorDivInt64(worldX, CORNER_SIZE);
    int64_t cornerY = floorDivInt64(worldY, CORNER_SIZE);
    int64_t cornerZ = floorDivInt64(worldZ, CORNER_SIZE);

    if (outCornerX)
        *outCornerX = cornerX;

    if (outCornerY)
        *outCornerY = cornerY;

    if (outCornerZ)
        *outCornerZ = cornerZ;

    return ensureCorner(
        cornerX,
        cornerY,
        cornerZ,
        NULL
    );
}

// --------------------------------------------------
// Raycast callbacks
// --------------------------------------------------

static Block getTerrainBlockCallback(
    int64_t x,
    int64_t y,
    int64_t z,
    void *context
) {
    (void)context;

    return getTerrainBlock(x, y, z);
}

static Block getAssemblyBlockCallback(
    int64_t x,
    int64_t y,
    int64_t z,
    void *context
) {
    const VoxelAssembly *assembly = context;

    return voxelAssemblyGetBlock(
        assembly,
        x,
        y,
        z
    );
}

// --------------------------------------------------
// World raycast
// --------------------------------------------------

static bool raycastVoxelWorld(VoxelRayHit *outHit) {
    if (!outHit)
        return false;

    memset(outHit, 0, sizeof(*outHit));

    outHit->distance = BLOCK_INTERACTION_RANGE;

    vec3 worldOrigin = {
        camera.position[0],
        camera.position[1],
        camera.position[2]
    };

    vec3 worldDirection = {
        camera.direction[0],
        camera.direction[1],
        camera.direction[2]
    };

    if (glm_vec3_norm(worldDirection) < 0.0001f)
        return false;

    glm_vec3_normalize(worldDirection);

    VoxelRayHit terrainHit = {0};

    if (raycastVoxelGrid(
        worldOrigin,
        worldDirection,
        BLOCK_INTERACTION_RANGE,
        getTerrainBlockCallback,
        NULL,
        &terrainHit
    )) {
        terrainHit.source = VOXEL_SOURCE_TERRAIN;
        *outHit = terrainHit;
    }

    for (c_each(it, AssemblyMap, theWorld.assemblies)) {
        VoxelAssembly *assembly = it.ref->second;

        if (!assembly || !b3Body_IsValid(assembly->physicsBody))
            continue;

        b3WorldTransform bodyTransform;

        if (!physicsGetBodyTransform(
            assembly->physicsBody,
            &bodyTransform
        )) {
            continue;
        }

        versor inverseRotation = {
            -bodyTransform.q.v.x,
            -bodyTransform.q.v.y,
            -bodyTransform.q.v.z,
             bodyTransform.q.s
        };

        vec3 relativeOrigin = {
            worldOrigin[0] - (float)bodyTransform.p.x,
            worldOrigin[1] - (float)bodyTransform.p.y,
            worldOrigin[2] - (float)bodyTransform.p.z
        };

        vec3 localOrigin;
        vec3 localDirection;

        glm_quat_rotatev(
            inverseRotation,
            relativeOrigin,
            localOrigin
        );

        glm_quat_rotatev(
            inverseRotation,
            worldDirection,
            localDirection
        );

        VoxelRayHit assemblyHit = {0};

        if (!raycastVoxelGrid(
            localOrigin,
            localDirection,
            BLOCK_INTERACTION_RANGE,
            getAssemblyBlockCallback,
            assembly,
            &assemblyHit
        )) {
            continue;
        }

        if (!outHit->hit ||
            assemblyHit.distance < outHit->distance) {
            assemblyHit.source = VOXEL_SOURCE_ASSEMBLY;
            assemblyHit.assemblyId = assembly->id;

            *outHit = assemblyHit;
        }
    }

    return outHit->hit;
}

// --------------------------------------------------
// Terrain padding
// --------------------------------------------------

static void refreshTerrainCornerPadding(
    Corner *corner,
    int64_t globalCornerX,
    int64_t globalCornerY,
    int64_t globalCornerZ
) {
    if (!corner)
        return;

    bool changed = false;

    for (int z = -1; z <= CORNER_SIZE; ++z) {
        for (int y = -1; y <= CORNER_SIZE; ++y) {
            for (int x = -1; x <= CORNER_SIZE; ++x) {
                if (
                    x >= 0 && x < CORNER_SIZE &&
                    y >= 0 && y < CORNER_SIZE &&
                    z >= 0 && z < CORNER_SIZE
                ) {
                    continue;
                }

                Block block = getTerrainBlock(
                    globalCornerX * CORNER_SIZE + x,
                    globalCornerY * CORNER_SIZE + y,
                    globalCornerZ * CORNER_SIZE + z
                );

                size_t index = CORNER_INDEX(
                    x + CORNER_PAD,
                    y + CORNER_PAD,
                    z + CORNER_PAD
                );

                Block current = corner->blocks
                    ? corner->blocks[index]
                    : voxelBlockCreate(BLOCK_AIR);

                if (SDL_memcmp(&current, &block, sizeof(Block)) != 0) {
                    if (block.type != BLOCK_AIR) {
                        if (!voxelCornerEnsureBlockStorage(corner))
                            return;
                    }

                    if (corner->blocks) {
                        corner->blocks[index] = block;
                        changed = true;
                    }
                }
            }
        }
    }

    if (changed) {
        if (
            corner->hasFluids ||
            corner->fluidGpuMesh.indexCount > 0
        ) {
            corner->fluidDirty = true;
        }
        corner->dirty = true;
        corner->collisionDirty = true;
        ++corner->blockRevision;
    }
    voxelCornerReleaseIfEmpty(corner);
}

/*
 * Copies the portion of sourceCorner that touches targetCorner
 * into targetCorner's one-block padding.
 *
 * A missing sourceCorner represents unloaded space and therefore
 * contributes AIR.
 */
static void refreshTerrainCornerNeighborPadding(
    Corner *targetCorner,
    Corner *sourceCorner,
    int dx,
    int dy,
    int dz
) {
    if (!targetCorner)
        return;

    bool changed = false;

    /*
     * dx/dy/dz describe the source's position relative to
     * the target corner.
     *
     * Negative: source is on the negative side of target.
     * Positive: source is on the positive side of target.
     */
    int targetX = dx < 0 ? -1 : CORNER_SIZE;
    int targetY = dy < 0 ? -1 : CORNER_SIZE;
    int targetZ = dz < 0 ? -1 : CORNER_SIZE;

    int sourceX = dx < 0 ? CORNER_SIZE - 1 : 0;
    int sourceY = dy < 0 ? CORNER_SIZE - 1 : 0;
    int sourceZ = dz < 0 ? CORNER_SIZE - 1 : 0;

    int xCount = dx == 0 ? CORNER_SIZE : 1;
    int yCount = dy == 0 ? CORNER_SIZE : 1;
    int zCount = dz == 0 ? CORNER_SIZE : 1;

    for (int iz = 0; iz < zCount; ++iz) {
        for (int iy = 0; iy < yCount; ++iy) {
            for (int ix = 0; ix < xCount; ++ix) {
                int tx = dx == 0 ? ix : targetX;
                int ty = dy == 0 ? iy : targetY;
                int tz = dz == 0 ? iz : targetZ;

                int sx = dx == 0 ? ix : sourceX;
                int sy = dy == 0 ? iy : sourceY;
                int sz = dz == 0 ? iz : sourceZ;

                Block block = voxelBlockCreate(BLOCK_AIR);

                if (sourceCorner && sourceCorner->blocks) {
                    block = sourceCorner->blocks[
                        CORNER_BLOCK_INDEX(sx, sy, sz)
                    ];
                }

                size_t targetIndex = CORNER_INDEX(
                    tx + CORNER_PAD,
                    ty + CORNER_PAD,
                    tz + CORNER_PAD
                );

                Block current = targetCorner->blocks
                    ? targetCorner->blocks[targetIndex]
                    : voxelBlockCreate(BLOCK_AIR);

                if (SDL_memcmp(&current, &block, sizeof(Block)) != 0) {
                    if (block.type != BLOCK_AIR) {
                        if (!voxelCornerEnsureBlockStorage(targetCorner))
                            return;
                    }

                    if (targetCorner->blocks) {
                        targetCorner->blocks[targetIndex] = block;
                        changed = true;
                    }
                }

                                FluidCell fluid = {0};

                if (sourceCorner && sourceCorner->fluids) {
                    fluid = sourceCorner->fluids[
                        CORNER_BLOCK_INDEX(sx, sy, sz)
                    ];
                }

                FluidCell currentFluid = targetCorner->fluids
                    ? targetCorner->fluids[targetIndex]
                    : (FluidCell){0};

                if (SDL_memcmp(
                    &currentFluid,
                    &fluid,
                    sizeof(FluidCell)
                ) != 0) {
                    if (!voxelFluidIsEmpty(fluid)) {
                        if (!voxelCornerEnsureFluidStorage(targetCorner))
                            return;
                    }

                    if (targetCorner->fluids) {
                        targetCorner->fluids[targetIndex] = fluid;
                        targetCorner->fluidDirty = true;
                        ++targetCorner->fluidRevision;
                        changed = true;
                    }
                }

                if (sourceCorner && sourceCorner->meshPriority)
                    targetCorner->meshPriority = true;
            }
        }
    }

    if (changed) {
        if (
            targetCorner->hasFluids ||
            targetCorner->fluidGpuMesh.indexCount > 0
        ) {
            targetCorner->fluidDirty = true;
        }
        targetCorner->dirty = true;
        targetCorner->collisionDirty = true;
        ++targetCorner->blockRevision;
    }
    voxelCornerReleaseIfEmpty(targetCorner);
}

static void refreshTerrainCornerNeighborhood(
    int64_t globalCornerX,
    int64_t globalCornerY,
    int64_t globalCornerZ
) {
    Corner *sourceCorner = findTerrainCorner((TerrainCoord) {
        .x = globalCornerX,
        .y = globalCornerY,
        .z = globalCornerZ
    });

    /*
     * The source corner's own padding may contain stale procedural
     * data. Refresh it once against the currently loaded world.
     */
    if (sourceCorner) {
        refreshTerrainCornerPadding(
            sourceCorner,
            globalCornerX,
            globalCornerY,
            globalCornerZ
        );

        if (
            sourceCorner->hasFluids ||
            sourceCorner->fluidGpuMesh.indexCount > 0
        ) {
            sourceCorner->fluidDirty = true;

            queueTerrainCornerFluidMesh(
                sourceCorner,
                globalCornerX,
                globalCornerY,
                globalCornerZ
            );
        }

        if (sourceCorner->dirty) {
            queueTerrainCornerMesh(
                sourceCorner,
                globalCornerX,
                globalCornerY,
                globalCornerZ
            );
        }

        if (sourceCorner->collisionDirty && !sourceCorner->dirty) {
            queueTerrainCornerCollision(
                sourceCorner,
                globalCornerX,
                globalCornerY,
                globalCornerZ
            );
        }
    }

    /*
     * Update only the face, edge, or corner of each neighbor
     * that actually touches the source corner.
     */
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dy == 0 && dz == 0)
                    continue;

                int64_t cx = globalCornerX + dx;
                int64_t cy = globalCornerY + dy;
                int64_t cz = globalCornerZ + dz;

                Corner *neighbor = findTerrainCorner((TerrainCoord) {
                    .x = cx,
                    .y = cy,
                    .z = cz
                });

                if (!neighbor)
                    continue;

                refreshTerrainCornerNeighborPadding(
                    neighbor,
                    sourceCorner,
                    -dx,
                    -dy,
                    -dz
                );

                refreshTerrainCornerNeighborPadding(
                    sourceCorner,
                    neighbor,
                    dx,
                    dy,
                    dz
                );

                if (
                    neighbor->hasFluids ||
                    neighbor->fluidGpuMesh.indexCount > 0
                ) {
                    neighbor->fluidDirty = true;

                    queueTerrainCornerFluidMesh(
                        neighbor,
                        cx,
                        cy,
                        cz
                    );
                }

                if (neighbor->dirty) {
                    queueTerrainCornerMesh(
                        neighbor,
                        cx,
                        cy,
                        cz
                    );
                }

                if (neighbor->collisionDirty && !neighbor->dirty) {
                    queueTerrainCornerCollision(
                        neighbor,
                        cx,
                        cy,
                        cz
                    );
                }
            }
        }
    }
}

static bool terrainCornerHasBlocks(const Corner *corner)
{
    if (!corner || !corner->blocks)
        return false;

    for (int z = 0; z < CORNER_SIZE; ++z) {
        for (int y = 0; y < CORNER_SIZE; ++y) {
            for (int x = 0; x < CORNER_SIZE; ++x) {
                if (corner->blocks[
                    CORNER_BLOCK_INDEX(x, y, z)
                ].type != BLOCK_AIR) {
                    return true;
                }
            }
        }
    }

    return false;
}

// --------------------------------------------------
// Terrain editing
// --------------------------------------------------

static bool setTerrainBlock(
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ,
    Block block
) {
    if (block.shape >= BLOCK_SHAPE_COUNT ||
        block.rotation >= BLOCK_ROT_COUNT ||
        block.width > BLOCK_MAX_DIMENSION ||
        block.height > BLOCK_MAX_DIMENSION ||
        block.depth > BLOCK_MAX_DIMENSION) {
        return false;
    }

    int64_t targetCornerX;
    int64_t targetCornerY;
    int64_t targetCornerZ;

    Corner *target = getOrCreateTerrainCorner(
        worldX,
        worldY,
        worldZ,
        &targetCornerX,
        &targetCornerY,
        &targetCornerZ
    );

    if (!target)
        return false;

    int localX = (int)(
        worldX - targetCornerX * CORNER_SIZE
    );

    int localY = (int)(
        worldY - targetCornerY * CORNER_SIZE
    );

    int localZ = (int)(
        worldZ - targetCornerZ * CORNER_SIZE
    );

    size_t index = CORNER_BLOCK_INDEX(
        localX,
        localY,
        localZ
    );

    Block current = target->blocks
        ? target->blocks[index]
        : voxelBlockCreate(BLOCK_AIR);

    if (block.type == BLOCK_AIR) {
        if (current.type == BLOCK_AIR)
            return false;
    }
    else {
        if (current.type != BLOCK_AIR)
            return false;

        if (!voxelCornerEnsureBlockStorage(target))
            return false;
    }

    target->blocks[index] = block;

    target->dirty = true;
    target->collisionDirty = true;
    target->meshPriority = true;
    ++target->blockRevision;

    refreshTerrainCornerNeighborhood(
        targetCornerX,
        targetCornerY,
        targetCornerZ
    );

    target->hasBlocks = terrainCornerHasBlocks(target);
    voxelCornerReleaseIfEmpty(target);

    fluidSimulationWakeBlock(
        &theWorld,
        worldX,
        worldY,
        worldZ
    );

    return true;
}

static bool setTerrainFluid(
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ,
    uint8_t type
) {
    if (!voxelFluidGetDefinition(type))
        return false;

    const FluidDefinition *definition =
        voxelFluidGetDefinition(type);

    if (!definition)
        return false;

    int64_t cornerX;
    int64_t cornerY;
    int64_t cornerZ;

    Corner *target = getOrCreateTerrainCorner(
        worldX,
        worldY,
        worldZ,
        &cornerX,
        &cornerY,
        &cornerZ
    );

    if (!target)
        return false;

    int localX = (int)(
        worldX - cornerX * CORNER_SIZE
    );

    int localY = (int)(
        worldY - cornerY * CORNER_SIZE
    );

    int localZ = (int)(
        worldZ - cornerZ * CORNER_SIZE
    );

    const size_t index = CORNER_BLOCK_INDEX(
        localX,
        localY,
        localZ
    );

    Block block = target->blocks
        ? target->blocks[index]
        : voxelBlockCreate(BLOCK_AIR);

    /*
     * Respect the actual geometry's available fluid capacity.
     * This permits fluids inside suitable partial blocks.
     */
    const uint16_t capacity =
        voxelBlockFluidCapacity(block);

    if (capacity == 0)
        return false;

    FluidCell current = voxelCornerGetFluid(
        target,
        localX,
        localY,
        localZ
    );

    if (!voxelFluidIsEmpty(current))
        return false;

    FluidCell fluid = {
        .amount = capacity,
        .type = (uint8_t)type,
        .flags = 0
    };

    if (!voxelCornerSetFluid(
        target,
        localX,
        localY,
        localZ,
        fluid
    )) {
        return false;
    }

    queueTerrainCornerFluidMesh(
        target,
        cornerX,
        cornerY,
        cornerZ
    );

    fluidSimulationActivateCell(
        &theWorld,
        worldX,
        worldY,
        worldZ
    );

    return true;
}

// --------------------------------------------------
// Island registry cleanup
// --------------------------------------------------

static void removeIslandRegistryEntry(uint64_t assemblyId) {
    if (!islandAssembliesInitialized)
        return;

    IslandAssemblyMap_iter it =
        IslandAssemblyMap_begin(&islandAssemblies);

    while (it.ref) {
        IslandAssemblyMap_iter next = it;
        IslandAssemblyMap_next(&next);

        if (it.ref->second == assemblyId) {
            IslandAssemblyMap_erase_at(
                &islandAssemblies,
                it
            );

            return;
        }

        it = next;
    }
}

// --------------------------------------------------
// Block breaking
// --------------------------------------------------

static bool breakTargetedBlock(const VoxelRayHit *hit) {
    if (!hit || !hit->hit)
        return false;

    if (hit->source == VOXEL_SOURCE_TERRAIN) {
        return setTerrainBlock(
            hit->x,
            hit->y,
            hit->z,
            voxelBlockCreate(BLOCK_AIR)
        );
    }

    if (hit->source == VOXEL_SOURCE_ASSEMBLY) {
        VoxelAssembly *assembly = voxelWorldFindAssembly(
            &theWorld,
            hit->assemblyId
        );

        if (!assembly)
            return false;

        if (!voxelAssemblyRemoveBlock(
            assembly,
            hit->x,
            hit->y,
            hit->z
        )) {
            return false;
        }

        if (AssemblyBlockMap_size(&assembly->blocks) == 0) {
            uint64_t id = assembly->id;

            removeIslandRegistryEntry(id);

            return voxelWorldRemoveAssembly(
                &theWorld,
                id
            );
        }

        return voxelWorldRebuildDirtyAssemblies(&theWorld);
    }

    return false;
}

// --------------------------------------------------
// Block placement
// --------------------------------------------------

static bool placeTargetedBlock(
    const VoxelRayHit *hit,
    bool createAssembly
) {
    if (!hit || !hit->hit)
        return false;

    const size_t blockCount =
        voxelContentDefinitions.blockCount;

    if (
        selectedBlockType <= 0 ||
        (size_t)selectedBlockType >=
            blockCount + voxelContentDefinitions.fluidCount
    ) {
        return false;
    }

    if ((size_t)selectedBlockType >= blockCount) {
        if (createAssembly)
            return false;

        if (hit->source != VOXEL_SOURCE_TERRAIN)
            return false;

        uint8_t selectedFluid = (uint8_t)(
            (size_t)selectedBlockType - blockCount + 1
        );

        int64_t targetX = hit->x + hit->normalX;
        int64_t targetY = hit->y + hit->normalY;
        int64_t targetZ = hit->z + hit->normalZ;

        int64_t playerX = (int64_t)round(player.position.x);
        int64_t playerY = (int64_t)round(player.position.y);
        int64_t playerZ = (int64_t)round(player.position.z);

        if (
            playerX == targetX &&
            playerY == targetY &&
            playerZ == targetZ
        ) {
            return true;
        }

        return setTerrainFluid(
            targetX,
            targetY,
            targetZ,
            selectedFluid
        );
    }

    Block selectedBlock = getSelectedBlock(hit);

    int64_t targetX = hit->x + hit->normalX;
    int64_t targetY = hit->y + hit->normalY;
    int64_t targetZ = hit->z + hit->normalZ;

    int64_t playerX = (int64_t)round(player.position.x);
    int64_t playerY = (int64_t)round(player.position.y);
    int64_t playerZ = (int64_t)round(player.position.z);


    if (playerX == targetX
        && playerY == targetY
        && playerZ == targetZ
    ) {
        return true;
    }

    if (createAssembly) {
        vec3 assemblyPosition = {
            (float)targetX,
            (float)targetY,
            (float)targetZ
        };

        if (hit->source == VOXEL_SOURCE_ASSEMBLY) {
            VoxelAssembly *source = voxelWorldFindAssembly(
                &theWorld,
                hit->assemblyId
            );

            if (!source ||
                !b3Body_IsValid(source->physicsBody)) {
                return false;
            }

            b3WorldTransform bodyTransform;

            if (!physicsGetBodyTransform(
                source->physicsBody,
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

            vec3 localCenter = {
                (float)targetX + 0.5f,
                (float)targetY + 0.5f,
                (float)targetZ + 0.5f
            };

            vec3 worldCenter;

            glm_quat_rotatev(
                rotation,
                localCenter,
                worldCenter
            );

            worldCenter[0] += (float)bodyTransform.p.x;
            worldCenter[1] += (float)bodyTransform.p.y;
            worldCenter[2] += (float)bodyTransform.p.z;

            assemblyPosition[0] = worldCenter[0] - 0.5f;
            assemblyPosition[1] = worldCenter[1] - 0.5f;
            assemblyPosition[2] = worldCenter[2] - 0.5f;
        }

        VoxelAssembly *assembly =
            voxelWorldCreateAssembly(&theWorld);

        if (!assembly)
            return false;

        assembly->position = (b3Pos) {
            assemblyPosition[0],
            assemblyPosition[1],
            assemblyPosition[2]
        };

        if (!voxelAssemblySetBlockShape(
            assembly,
            0,
            0,
            0,
            selectedBlock
        )) {
            voxelWorldRemoveAssembly(
                &theWorld,
                assembly->id
            );

            return false;
        }

        if (!voxelWorldRebuildDirtyAssemblies(&theWorld)) {
            voxelWorldRemoveAssembly(
                &theWorld,
                assembly->id
            );

            return false;
        }

        return true;
    }

    if (hit->source == VOXEL_SOURCE_TERRAIN) {
        return setTerrainBlock(
            targetX,
            targetY,
            targetZ,
            selectedBlock
        );
    }

    if (hit->source == VOXEL_SOURCE_ASSEMBLY) {
        VoxelAssembly *assembly = voxelWorldFindAssembly(
            &theWorld,
            hit->assemblyId
        );

        if (!assembly)
            return false;

        if (!voxelAssemblySetBlockShape(
            assembly,
            targetX,
            targetY,
            targetZ,
            selectedBlock
        )) {
            return false;
        }

        return voxelWorldRebuildDirtyAssemblies(&theWorld);
    }

    return false;
}

// --------------------------------------------------
// Initial loading region
// --------------------------------------------------

static bool terrainInitialRegionReady(void) {
    const int64_t centerX = floorDiv32(
        (int64_t)floorf(camera.position[0])
    );

    const int64_t centerY = floorDiv32(
        (int64_t)floorf(camera.position[1])
    );

    const int64_t centerZ = floorDiv32(
        (int64_t)floorf(camera.position[2])
    );

    /*
     * A 3x3x3 playable bubble is generated before control is handed
     * to the player. This includes empty chunks above the surface;
     * each must have completed mesh upload and collision processing.
     */
    for (int x = -2; x <= 2; ++x) {
        for (int y = -2; y <= 2; ++y) {
            for (int z = -2; z <= 2; ++z) {
                int64_t cornerX = centerX + x;
                int64_t cornerY = centerY + y;
                int64_t cornerZ = centerZ + z;

                District *district = voxelWorldFindDistrict(
                    &theWorld,
                    floorDiv32(cornerX),
                    floorDiv32(cornerY),
                    floorDiv32(cornerZ)
                );

                if (!district)
                    return false;

                Corner *corner = voxelDistrictFindCorner(
                    district,
                    positiveMod32(cornerX),
                    positiveMod32(cornerY),
                    positiveMod32(cornerZ)
                );

                if (
                    !corner ||
                    corner->dirty ||
                    corner->collisionDirty
                ) {
                    return false;
                }
            }
        }
    }

    return true;
}

void scenePortalRegisterRenderable(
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

void scenePortalUnregisterRenderable(b3BodyId body)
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

// --------------------------------------------------
// Scene lifecycle
// --------------------------------------------------

static void mainMenuLoad(void) {
    setScene(MAIN_MENU);
    showMainMenu();
}

static void mainMenuUnload(void) {
    closeMainMenu();
}

static void gameLoad(void) {
    setScene(INGAME);

    selectionInit(&voxelSelection);

    SDL_HideCursor();
    SDL_SetWindowRelativeMouseMode(gameWindow, true);
    SDL_CaptureMouse(true);

    camera.controlEnabled = true;
    camera.isAttached = true;

    b3QueryFilter playerQueryFilter = b3DefaultQueryFilter();

    playerMovementInit(
        &player,
        physicsWorld,
        playerQueryFilter,
        (b3Vec3){ 0.0f, 10.0f, 0.0f }
    );

    HUDDoc = loadRmlDoc(
        "./resources/gui/hud.rml"
    );
    if (HUDDoc) {
        setRmlDocDisplay(HUDDoc, true);
        lua_pushlightuserdata(LuaVM.Lua, HUDDoc);
        lua_setglobal(LuaVM.Lua, "hudDocument");
        doFileLua("./resources/scripts/hud.lua");
    }

    cloudWindSpeed = 5.0f;

    // Wind moving toward positive X.
    cloudWindDirection[0] = 1.0f;
    cloudWindDirection[1] = 0.0f;

    // Wind moving toward positive Z.
    cloudWindDirection[0] = 0.0f;
    cloudWindDirection[1] = 1.0f;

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

    if (!portalRenderingInit())
        SDL_Log("Portal rendering initialization failed.");
}

static void gameUnload(void) {
    if (HUDDoc) {
        setRmlDocDisplay(HUDDoc, false);
        unloadRmlDoc(HUDDoc);
        HUDDoc = NULL;
    }

    SDL_ShowCursor();
    SDL_SetWindowRelativeMouseMode(gameWindow, false);
    SDL_CaptureMouse(false);

    selectionDestroy(&voxelSelection);
    terrainShutdown();

    fluidSimulationReset();

    if (theWorldInitialized) {
        voxelWorldDestroy(&theWorld);
        theWorldInitialized = false;
    }

    if (islandAssembliesInitialized) {
        IslandAssemblyMap_drop(&islandAssemblies);
        islandAssembliesInitialized = false;
    }

    lastTerrainCenterX = INT64_MIN;
    lastTerrainCenterY = INT64_MIN;
    lastTerrainCenterZ = INT64_MIN;
    loadingFailed = false;

    free(portalRenderables);
    portalRenderables = NULL;
    portalRenderableCount = 0;
    portalRenderableCapacity = 0;

    destroyPhysicsTestScene();
    portalRenderingShutdown();
    physicsDestroy();

    cloudCoverShutdown();

    gameSceneList[MAIN_MENU].load();
}

soundObject loadingSound = {0};

static void setupLoad(void) {
    setScene(LOADING);

    loadingSound = loadSound("./resources/sounds/ext/hl1/ambience/zapmachine.ogg", false);

    if (loadingSound.buffer) soundPlay(loadingSound, 0.5f, true);

    loadingFailed = false;

    SDL_Log("Loading...");

    loadingScreenDoc = loadRmlDoc(
        "./resources/gui/loading_screen.rml"
    );

    if (loadingScreenDoc)
        setRmlDocDisplay(loadingScreenDoc, true);

    if (!createPhysicsTestScene())
        SDL_Log("Physics test scene initialization failed.");

    if (!voxelAtlasInit()) {
        SDL_Log(
            "Voxel atlas unavailable; using the default white texture."
        );
    }

    if (!voxelWorldInit(&theWorld)) {
        SDL_Log("Failed to initialize voxel world.");
        loadingFailed = true;
        return;
    }

    theWorldInitialized = true;

    camera.position[1] = 4.0f;

    if (!terrainInit()) {
        loadingFailed = true;
        return;
    }

    terrainUpdate();

    if (!cloudCoverInit())
        SDL_Log("Cloud layer initialization failed.");

    terrainGenEnabled = true;
}

static void setupUnload(void) {
    if (loadingSound.buffer) {
        soundStop(loadingSound);
        soundFree(&loadingSound);
    }
    if (loadingScreenDoc) {
        setRmlDocDisplay(loadingScreenDoc, false);
        unloadRmlDoc(loadingScreenDoc);
        loadingScreenDoc = NULL;
    }
}

// --------------------------------------------------
// Rendering
// --------------------------------------------------

static void renderMenu(void) {

}

static void renderLoad(void) {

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

static bool portalRenderingInit(void)
{
    portalRenderingShutdown();

    for (int i = 0; i < PORTAL_RENDER_MAX; ++i) {
        portalRenderTargets[i].target.frameBuffer.idx =
            (uint16_t)BGFX_INVALID_HANDLE;

        portalRenderTargets[i].target.texture.handle.idx =
            (uint16_t)BGFX_INVALID_HANDLE;
    }

    portalRenderingInitialized = true;

    if (!portalCreateSurfaceMesh()) {
        SDL_Log("Failed to create portal surface mesh.");
        portalRenderingShutdown();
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


static void portalRenderingShutdown(void)
{
    if (!portalRenderingInitialized)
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

    portalRenderingInitialized = false;
}

static bool portalEnsureRenderTarget(
    size_t index,
    const Portal *portal
) {
    if (!portal ||
        index >= PORTAL_RENDER_MAX ||
        !portalRenderingInitialized) {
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

static void portalRenderingRender(void)
{
    if (!portalRenderingInitialized ||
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

void sceneRenderWorldPass(
    bgfx_view_id_t view,
    const struct Camera *renderCamera
) {
    if (!theWorldInitialized || !renderCamera)
        return;

    if (physicsTestSceneInitialized) {
        vec3 rotation = { 0.0f, 0.0f, 0.0f };
        vec3 scale = { 1.0f, 1.0f, 1.0f };

        mat4 transform;

        transformMesh(
            transform,
            physicsTestPlatformPosition,
            rotation,
            scale
        );

        rendererDrawMesh(
            &physicsTestMeshes[0],
            basicProgram,
            view,
            transform,
            NULL
        );

        renderPhysicsTestBody(
            physicsTestBodies[0],
            &physicsTestMeshes[1],
            NULL,
            view
        );

        renderPhysicsTestBody(
            physicsTestBodies[1],
            &physicsTestMeshes[2],
            NULL,
            view
        );

        renderPhysicsTestBody(
            physicsTestBodies[2],
            &physicsTestMeshes[3],
            NULL,
            view
        );

        renderPhysicsTestBody(
            physicsTestBodies[3],
            &physicsTestMeshes[5],
            NULL,
            view
        );

        renderPhysicsTestBody(
            physicsTestBodies[4],
            &physicsTestMeshes[6],
            NULL,
            view
        );

        renderPhysicsTestBody(
            physicsTestBodies[5],
            &physicsTestMeshes[7],
            NULL,
            view
        );

        for (int i = 0; i < thrownCubeCount; ++i) {
            renderPhysicsTestBody(
                thrownCubes[i],
                &physicsTestMeshes[4],
                &testTexture,
                view
            );
        }
    }

    for (c_each(it, AssemblyMap, theWorld.assemblies)) {
        VoxelAssembly *assembly = it.ref->second;

        renderVoxelAssembly(
            assembly,
            view,
            renderCamera
        );
    }

    vec3 rotation = { 0.0f, 0.0f, 0.0f };
    vec3 scale = { 1.0f, 1.0f, 1.0f };

    mat4 transform;

    // Opaque geometry.
    for (c_each(it, DistrictMap, theWorld.districts)) {
        District *district = it.ref->second;

        for (c_each(cit, CornerMap, district->corners)) {
            Corner *corner = cit.ref->second;

            if (!corner || corner->opaqueGpuMesh.indexCount == 0)
                continue;

            vec3 position;

            getCornerWorldPosition(
                district,
                corner,
                position
            );

            if (!cornerInFrustum(renderCamera, position))
                continue;

            transformMesh(
                transform,
                position,
                rotation,
                scale
            );

            rendererDrawMesh(
                &corner->opaqueGpuMesh,
                basicProgram,
                view,
                transform,
                voxelAtlasGetTexture()
            );
        }
    }

    // Translucent geometry.
    for (c_each(it, DistrictMap, theWorld.districts)) {
        District *district = it.ref->second;

        for (c_each(cit, CornerMap, district->corners)) {
            Corner *corner = cit.ref->second;

            if (!corner || corner->translucentGpuMesh.indexCount == 0)
                continue;

            vec3 position;

            getCornerWorldPosition(
                district,
                corner,
                position
            );

            if (!cornerInFrustum(renderCamera, position))
                continue;

            transformMesh(
                transform,
                position,
                rotation,
                scale
            );

            rendererDrawMeshTranslucent(
                &corner->translucentGpuMesh,
                basicProgram,
                view,
                transform,
                voxelAtlasGetTexture()
            );
        }
    }

    // Fluids.
    for (c_each(it, DistrictMap, theWorld.districts)) {
        District *district = it.ref->second;

        for (c_each(cit, CornerMap, district->corners)) {
            Corner *corner = cit.ref->second;

            if (!corner || corner->fluidGpuMesh.indexCount == 0)
                continue;

            vec3 position;

            getCornerWorldPosition(
                district,
                corner,
                position
            );

            if (!cornerInFrustum(renderCamera, position))
                continue;

            transformMesh(
                transform,
                position,
                rotation,
                scale
            );

            rendererDrawMeshTranslucent(
                &corner->fluidGpuMesh,
                basicProgram,
                view,
                transform,
                voxelAtlasGetTexture()
            );
        }
    }

    /*
     * Portal views should eventually render their own cloud layer
     * using their virtual camera. For now, retain the main-camera
     * cloud rendering separately in gameRender().
     */
}

static void gameRender(void) {
    if (!theWorldInitialized)
        return;

    // These operations must only happen once per frame.
    if (raycastVoxelWorld(&hit)) {
        selectionUpdate(
            &voxelSelection,
            &hit,
            (float)frameDelta / 1000000000.0f
        );
    }
    else {
        selectionUpdate(
            &voxelSelection,
            NULL,
            (float)frameDelta / 1000000000.0f
        );
    }

    terrainUpdate();

    sceneRenderWorldPass(GAME_VIEW, &camera);

    renderPortalSplitObjects();

    cloudCoverRender();

    portalRenderingRender();

    selectionRender(&voxelSelection);

    doFileLua("./resources/scripts/frameUpdate.lua");
}

// --------------------------------------------------
// Input
// --------------------------------------------------

static void inputMainMenu(void *_event) {
    if (!_event) return;
    SDL_Event *event = (SDL_Event*)_event;

    switch (event->type) {
        case SDL_EVENT_QUIT:
            gameIsRunning = false;
            break;

        case SDL_EVENT_KEY_DOWN:
            if (event->key.key == SDLK_ESCAPE)
                gameIsRunning = false;
            break;
    }
}

static void inputLoadingScreen(void *_event) {
    if (!_event) return;
    SDL_Event *event = (SDL_Event*)_event;
}

typedef struct PlayerInput {
    float forward;
    float right;

    bool jumpHeld;
    bool jumpPressed;

    bool crouching;
    bool proneToggle;
    bool walking;
    bool sprinting;
} PlayerInput;

static PlayerInput playerInput;

static b3Vec3 glmToB3(vec3 v) {
    return (b3Vec3) {
        .x = v[0],
        .y = v[1],
        .z = v[2]
    };
}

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

static bool portalPlaceTestPortal(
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

static bool affineTrans = true;
static bool pixelationMode = true;
static bool vertexJitter = false;

static void inputGame(void *_event) {
    if (!_event) return;
    SDL_Event *event = (SDL_Event*)_event;

    playerInput.jumpPressed = false;

    const bool *keys = SDL_GetKeyboardState(NULL);
    if (keys[SDL_SCANCODE_F1]) camera.isAttached = !camera.isAttached; //Noclip
    if (keys[SDL_SCANCODE_F2]) terrainGenEnabled = !terrainGenEnabled; //Toggle terrain gen
    if (keys[SDL_SCANCODE_F3]) player.config.auto_bhop = !player.config.auto_bhop; //Toggle autobhop
    if (keys[SDL_SCANCODE_F4]) debugWireframe(); //Toggle wireframe rendering
    if (keys[SDL_SCANCODE_F5]) debugTextToggle(); //Toggle debug text overlay
    if (keys[SDL_SCANCODE_F6]) affineTrans = !affineTrans; rendererSetAffineTextureMapping(affineTrans); //Toggle PSX Mode
    if (keys[SDL_SCANCODE_F7]) pixelationMode = !pixelationMode; rendererSetUVPixelation(pixelationMode); //Toggle texture pixelation
    if (keys[SDL_SCANCODE_F8]) vertexJitter = !vertexJitter; rendererSetPolygonJitter(vertexJitter); //Toggle texture pixelation

    if (!camera.isAttached) {
        vec3 camPos = { 0 };

        if (keys[SDL_SCANCODE_W])
            glm_vec3_add(camPos, camera.direction, camPos);

        if (keys[SDL_SCANCODE_S])
            glm_vec3_sub(camPos, camera.direction, camPos);

        if (keys[SDL_SCANCODE_D])
            glm_vec3_sub(camPos, camera.right, camPos);

        if (keys[SDL_SCANCODE_A])
            glm_vec3_add(camPos, camera.right, camPos);

        if (keys[SDL_SCANCODE_SPACE])
            camPos[1] += 1.0f;

        if (
            keys[SDL_SCANCODE_LCTRL] ||
            keys[SDL_SCANCODE_RCTRL]
        ) {
            camPos[1] -= 1.0f;
        }
        if (glm_vec3_norm(camPos) > 0.0f)
            glm_vec3_normalize(camPos);

        tickCamera(camPos, 0.0f);
    } else {
        playerInput.forward =
            (float)keys[SDL_SCANCODE_W] -
            (float)keys[SDL_SCANCODE_S];

        playerInput.right =
            (float)keys[SDL_SCANCODE_D] -
            (float)keys[SDL_SCANCODE_A];

        playerInput.jumpHeld =
            keys[SDL_SCANCODE_SPACE];

        playerInput.crouching =
            keys[SDL_SCANCODE_LCTRL];

        playerInput.walking =
            keys[SDL_SCANCODE_LALT];

        playerInput.sprinting =
            keys[SDL_SCANCODE_LSHIFT];

        playerInput.proneToggle = (keys[SDL_SCANCODE_Z] && !event->key.repeat);
    }

    switch (event->type) {
        case SDL_EVENT_QUIT:
            gameIsRunning = false;
            break;

        case SDL_EVENT_KEY_DOWN:
            if (event->key.key == SDLK_ESCAPE)
                gameIsRunning = false;
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            const bool *mouseKeys = SDL_GetKeyboardState(NULL);

            const bool controlHeld =
                mouseKeys[SDL_SCANCODE_LCTRL];
            const bool shiftHeld =
                    mouseKeys[SDL_SCANCODE_LSHIFT];
            const bool altHeld =
                    mouseKeys[SDL_SCANCODE_LALT];

            if (altHeld &&
                (
                    event->button.button == SDL_BUTTON_LEFT ||
                    event->button.button == SDL_BUTTON_RIGHT
                )) {
                VoxelRayHit portalHit;

                if (raycastVoxelWorld(&portalHit)) {
                    bool portalA =
                        event->button.button == SDL_BUTTON_LEFT;

                    if (!portalPlaceTestPortal(&portalHit, portalA)) {
                        SDL_Log("Could not place portal.");
                    }
                }

                break;
            }

            if (
                event->button.button == SDL_BUTTON_LEFT && shiftHeld
            ) {
                throwCubeFromCamera();
                break;
            }

            VoxelRayHit blockHit;

            if (!raycastVoxelWorld(&blockHit))
                break;

            if (event->button.button == SDL_BUTTON_RIGHT) {

                if (!placeTargetedBlock(&blockHit, shiftHeld))
                    SDL_Log("Could not place block.");
            }
            else if (event->button.button == SDL_BUTTON_LEFT) {
                if (!breakTargetedBlock(&blockHit))
                    SDL_Log("Could not break block.");
            }

            break;
        }

        case SDL_EVENT_MOUSE_WHEEL: {
            if (event->wheel.y == 0.0f)
                break;

            int direction =
                event->wheel.y > 0.0f ? 1 : -1;

            const bool *mouseKeys = SDL_GetKeyboardState(NULL);

            bool shiftHeld =
                mouseKeys[SDL_SCANCODE_LSHIFT];

            bool altHeld =
                mouseKeys[SDL_SCANCODE_LALT];

            bool ctrlHeld =
                mouseKeys[SDL_SCANCODE_LCTRL];

            if (ctrlHeld && shiftHeld) {
                selectedBlockDepth += direction;

                if (selectedBlockDepth < 1)
                    selectedBlockDepth = 1;

                if (selectedBlockDepth > BLOCK_MAX_DIMENSION)
                    selectedBlockDepth = BLOCK_MAX_DIMENSION;
            }
            else if (shiftHeld) {
                selectedBlockHeight += direction;

                if (selectedBlockHeight < 1)
                    selectedBlockHeight = 1;

                if (selectedBlockHeight > BLOCK_MAX_DIMENSION)
                    selectedBlockHeight = BLOCK_MAX_DIMENSION;
            }
            else if (ctrlHeld) {
                selectedBlockWidth += direction;

                if (selectedBlockWidth < 1)
                    selectedBlockWidth = 1;

                if (selectedBlockWidth > BLOCK_MAX_DIMENSION)
                    selectedBlockWidth = BLOCK_MAX_DIMENSION;
            }
            else if (altHeld) {
                /* Alt: shape */
                selectedBlockShape = (
                    selectedBlockShape +
                    direction +
                    BLOCK_SHAPE_COUNT
                ) % BLOCK_SHAPE_COUNT;
            }
            else {
                const size_t blockCount =
                    voxelContentDefinitions.blockCount;

                const size_t fluidCount =
                    voxelContentDefinitions.fluidCount;

                if (blockCount <= 1 && fluidCount == 0)
                    break;

                const int totalCount =
                    (int)(blockCount - 1 + fluidCount);

                int selected = selectedBlockType - 1;

                if (selected < 0 || selected >= totalCount)
                    selected = 0;

                selected = (
                    selected + direction + totalCount
                ) % totalCount;

                selectedBlockType = selected + 1;
            }
            break;
        }

        case SDL_EVENT_MOUSE_MOTION: {
            vec2 pos = {
                event->motion.x,
                event->motion.y
            };

            mouse.delta[0] += event->motion.xrel;
            mouse.delta[1] += event->motion.yrel;

            glm_vec2_copy(pos, mouse.position);

            break;
        }
    }
}

// --------------------------------------------------
// Ticking
// --------------------------------------------------

static void tickMenu(void) {
    
}

static void tickLoad(void) {
    if (loadingFailed) return;

   if (!theWorldInitialized || !terrainIsInitialized())
        return;

    terrainUpdate();

    if (!terrainInitialRegionReady())
        return;

    SDL_Log("Initial terrain is ready.");

    gameSceneList[LOADING].unload();
    gameSceneList[INGAME].load();
}

static void gameTick(void) {
    float impactSpeed = fmaxf(0.0f, -player.velocity.y);
    playerMovementUpdate(
        &player,
        (float)frameDelta/1000000000.0f,

        playerInput.forward,
        -playerInput.right,

        glmToB3(camera.direction),
        glmToB3(camera.right),

        playerInput.jumpHeld,
        playerInput.jumpPressed,

        playerInput.crouching,
        playerInput.walking,
        playerInput.sprinting,
        playerInput.proneToggle
    );

    bool groundedNow = player.grounded;

    static bool wasGrounded = false;

    if (groundedNow && !wasGrounded)
        cameraOnLand(impactSpeed);

    wasGrounded = groundedNow;

    // Consume the one-frame jump press.
    playerInput.jumpPressed = false;
    playerInput.proneToggle = false;

    float dt = (float)frameDelta / 1000000000.0f;

    fluidSimulationUpdate(&theWorld, dt);

    int64_t fluidCornerX;
    int64_t fluidCornerY;
    int64_t fluidCornerZ;

    while (fluidSimulationPopDirtyCorner(
        &fluidCornerX,
        &fluidCornerY,
        &fluidCornerZ
    )) {
        Corner *corner = findTerrainCorner((TerrainCoord) {
            .x = fluidCornerX,
            .y = fluidCornerY,
            .z = fluidCornerZ
        });

        if (corner) {
            queueTerrainCornerFluidMesh(
                corner,
                fluidCornerX,
                fluidCornerY,
                fluidCornerZ
            );
        }
    }

    if (camera.isAttached) {
        float targetEyeHeight = player.prone
            ? 0.05f
            : player.crouching
                ? 0.1f
                : 0.7f;
        float eyeAlpha = 1.0f - expf(-camera.eyeHeightResponse * dt);

        camera.eyeHeight +=
            (targetEyeHeight - camera.eyeHeight) * eyeAlpha;

        glm_vec3_copy(
            (vec3) {
                player.position.x,
                player.position.y + camera.eyeHeight,
                player.position.z
            },
            camera.position
        );

        camera.movement[0] = player.velocity.x;
        camera.movement[1] = player.velocity.y;
        camera.movement[2] = player.velocity.z;

        float horizontalSpeed = sqrtf(
            player.velocity.x * player.velocity.x +
            player.velocity.z * player.velocity.z
        );

        cameraUpdateEffects(
            dt,
            horizontalSpeed,
            groundedNow,
            playerInput.walking,
            playerInput.sprinting,
            player.crouching
        );
    } else {
        player.position = glmToB3(camera.position);

        camera.movement[0] = 0.0f;
        camera.movement[1] = 0.0f;
        camera.movement[2] = 0.0f;

        cameraUpdateEffects(dt, 0.0f, false, false, false, false);
    }

    cloudCoverUpdate(
        (float)frameDelta / 1000000000.0f
    );

    doFileLua("./resources/scripts/tickUpdate.lua");
}

// --------------------------------------------------
// Scene registration
// --------------------------------------------------

void setupScenes(void) {
    gameSceneList[MAIN_MENU].load = mainMenuLoad;
    gameSceneList[MAIN_MENU].render = renderMenu;
    gameSceneList[MAIN_MENU].tick = tickMenu;
    gameSceneList[MAIN_MENU].unload = mainMenuUnload;
    gameSceneList[MAIN_MENU].input = inputMainMenu;

    gameSceneList[LOADING].load = setupLoad;
    gameSceneList[LOADING].render = renderLoad;
    gameSceneList[LOADING].tick = tickLoad;
    gameSceneList[LOADING].unload = setupUnload;
    gameSceneList[LOADING].input = inputLoadingScreen;

    gameSceneList[INGAME].load = gameLoad;
    gameSceneList[INGAME].render = gameRender;
    gameSceneList[INGAME].tick = gameTick;
    gameSceneList[INGAME].unload = gameUnload;
    gameSceneList[INGAME].input = inputGame;
}