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

#include <FastNoise/FastNoise_C.h>

gameStateList gameState = 0;
gameScene gameSceneList[3] = {0};
bool terrainGenEnabled;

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

static bool theWorldInitialized = false;
static void *loadingScreenDoc = NULL;
static void *HUDDoc = NULL;

static int terrainPerlinMetadataId = -1;
static bool terrainNoiseInitialized = false;
static void *terrainMainPerlinNode = NULL;
static TerrainMeshJobs terrainMeshJobs;
static uint64_t terrainWorldEpoch = 1;
static bool loadingFailed = false;

static int64_t lastTerrainCenterX = INT64_MIN;
static int64_t lastTerrainCenterY = INT64_MIN;
static int64_t lastTerrainCenterZ = INT64_MIN;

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

// --------------------------------------------------
// Island registry
// --------------------------------------------------

typedef struct {
    int64_t x;
    int64_t y;
    int64_t z;
} IslandKey;

static inline size_t islandKeyHash(const IslandKey *key) {
    const int64_t coords[3] = {
        key->x,
        key->y,
        key->z
    };

    return (size_t)XXH3_64bits(coords, sizeof(coords));
}

static inline bool islandKeyEqual(
    const IslandKey *a,
    const IslandKey *b
) {
    return
        a->x == b->x &&
        a->y == b->y &&
        a->z == b->z;
}

#define T IslandAssemblyMap, IslandKey, uint64_t
#define i_hash islandKeyHash
#define i_eq islandKeyEqual
#include <stc/hashmap.h>

static IslandAssemblyMap islandAssemblies;
static bool islandAssembliesInitialized = false;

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
        (BlockType)selectedBlockType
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

#define TERRAIN_RENDER_DISTANCE          16
#define TERRAIN_VERTICAL_RENDER_DISTANCE 16

#define TERRAIN_SEA_LEVEL                (-8)
#define TERRAIN_DIRT_DEPTH               3
#define TERRAIN_BEACH_DEPTH              2

#define TERRAIN_NOISE_CONTINENTAL        1
#define TERRAIN_NOISE_HILLS              2
#define TERRAIN_NOISE_MOUNTAINS          3
#define TERRAIN_NOISE_DETAIL             4
#define TERRAIN_NOISE_LAKES              5

#define CAVE_NOISE_TUNNEL_A              6
#define CAVE_NOISE_TUNNEL_B              7
#define CAVE_NOISE_CAVERN                8
#define CAVE_NOISE_CAVERN_DETAIL         9

#define CAVE_MINIMUM_DEPTH          (-128)

#define CAVE_TUNNEL_FREQUENCY       0.01f
#define CAVE_TUNNEL_THRESHOLD       0.06f

#define CAVE_CAVERN_FREQUENCY       0.004f
#define CAVE_CAVERN_THRESHOLD       0.26f
#define CAVE_DETAIL_FREQUENCY       0.04f
#define CAVE_DETAIL_THRESHOLD       0.11f

#define TERRAIN_CONTINENTAL_FREQUENCY 0.0012f
#define TERRAIN_HILLS_FREQUENCY       0.016f
#define TERRAIN_MOUNTAINS_FREQUENCY   0.0042f
#define TERRAIN_DETAIL_FREQUENCY      0.035f
#define TERRAIN_LAKES_FREQUENCY       0.008f

#define CLOUD_TERRAIN_NOISE_CONTINENTAL  10
#define CLOUD_TERRAIN_NOISE_FORMATIONS   11
#define CLOUD_TERRAIN_NOISE_DETAIL       12

#define CLOUD_TERRAIN_BASE_HEIGHT \
    (CLOUD_COVER_HEIGHT + 200.0f)

#define CLOUD_TERRAIN_MIN_THICKNESS      192.0f
#define CLOUD_TERRAIN_THICKNESS_VARIATION 92.0f

#define CLOUD_TERRAIN_CONTINENTAL_FREQUENCY 0.00055f
#define CLOUD_TERRAIN_FORMATION_FREQUENCY   0.0028f
#define CLOUD_TERRAIN_DETAIL_FREQUENCY     0.014f

#define SKYLANDS_NOISE_VERTICAL_PAD 8

#define SKYLANDS_NOISE_HEIGHT \
    (CORNER_SIZE + SKYLANDS_NOISE_VERTICAL_PAD * 2)

#define SKYLANDS_NOISE_VOLUME \
    (TERRAIN_NOISE_GRID_SIZE * SKYLANDS_NOISE_HEIGHT * TERRAIN_NOISE_GRID_SIZE)

#define SKYLANDS_MIN_Y             CLOUD_TERRAIN_BASE_HEIGHT + 100.0f
#define SKYLANDS_MAX_Y             SKYLANDS_MIN_Y + 500.0f
#define SKYLANDS_CENTER_Y          ((SKYLANDS_MIN_Y + SKYLANDS_MAX_Y) / 2)
#define SKYLANDS_HALF_HEIGHT       ((SKYLANDS_MAX_Y - SKYLANDS_MIN_Y) / 2)

#define SKYLANDS_NOISE_CONTINENTAL 17
#define SKYLANDS_NOISE_MASS        18
#define SKYLANDS_NOISE_DETAIL      19
#define SKYLANDS_NOISE_CLOUDS      20
#define SKYLANDS_NOISE_LAKES       21

#define SKYLANDS_CONTINENTAL_FREQUENCY 0.00035f
#define SKYLANDS_MASS_FREQUENCY        0.0018f
#define SKYLANDS_DETAIL_FREQUENCY      0.012f
#define SKYLANDS_CLOUD_FREQUENCY       0.004f
#define SKYLANDS_LAKE_FREQUENCY        0.008f

#define SKYLANDS_TRANSITION_MIN_Y \
    ((int64_t)(CLOUD_TERRAIN_BASE_HEIGHT - 900.0f))

#define SKYLANDS_TRANSITION_MAX_Y \
    (SKYLANDS_MAX_Y + 768)

#define SKYLANDS_BLEND_MIN_Y SKYLANDS_MIN_Y - 150.0f
#define SKYLANDS_BLEND_MAX_Y (SKYLANDS_MAX_Y + 256.0f)

#define SKYLANDS_CLOUD_BRIDGE_HEIGHT 90.0f
#define SKYLANDS_CLOUD_BLEND_DISTANCE 96.0f
#define SKYLANDS_DENSITY_SCALE 48.0f

#define SKYLANDS_TREE_CELL_SIZE       24
#define SKYLANDS_TREE_CHANCE          42

#define SKYLANDS_TREE_MIN_HEIGHT      5
#define SKYLANDS_TREE_MAX_HEIGHT      8

#define SKYLANDS_LAKE_THRESHOLD       0.60f
#define SKYLANDS_LAKE_FULL_THRESHOLD  1.15f
#define SKYLANDS_LAKE_MIN_DEPTH       2
#define SKYLANDS_LAKE_MAX_DEPTH       5

#define SURFACE_TREE_CELL_SIZE       24
#define SURFACE_DEAD_TREE_CHANCE     18

#define SURFACE_DEAD_TREE_MIN_HEIGHT 5
#define SURFACE_DEAD_TREE_MAX_HEIGHT 9

#define SURFACE_DEAD_TREE_MIN_BRANCHES 3
#define SURFACE_DEAD_TREE_MAX_BRANCHES 6

#define SURFACE_DEAD_TREE_MIN_LENGTH 2
#define SURFACE_DEAD_TREE_MAX_LENGTH 4

#define TERRAIN_WORKER_COUNT             2
#define TERRAIN_JOB_QUEUE_CAPACITY       2048
#define TERRAIN_RESULT_QUEUE_CAPACITY    64
#define TERRAIN_PENDING_CAPACITY         8192

#define TERRAIN_QUEUE_PER_FRAME          256
#define TERRAIN_RESULTS_PER_FRAME        128
#define TERRAIN_MESH_REBUILDS_PER_FRAME  8
#define TERRAIN_COLLISION_REBUILDS_PER_FRAME 2

typedef struct {
    int64_t x;
    int64_t y;
    int64_t z;
} TerrainCoord;

typedef struct {
    TerrainCoord coord;
} TerrainJob;

typedef struct {
    TerrainCoord coord;

    Block *blocks;
    FluidCell *fluids;
    VoxelMesh mesh;
    VoxelMesh fluidMesh;

    bool hasBlocks;
    bool hasFluids;
    bool meshReady;
} TerrainResult;

typedef struct TerrainWorkers TerrainWorkers;

#define TERRAIN_HEIGHT_CACHE_ENTRIES 8
#define TERRAIN_HEIGHT_CACHE_GRID_SIZE (CORNER_SIZE + CORNER_PAD * 2)
#define TERRAIN_HEIGHT_CACHE_GRID_PLANE (TERRAIN_HEIGHT_CACHE_GRID_SIZE * TERRAIN_HEIGHT_CACHE_GRID_SIZE)

typedef struct {
    bool valid;

    int64_t cornerX;
    int64_t cornerZ;

    uint64_t lastUse;

    int64_t heights[TERRAIN_HEIGHT_CACHE_GRID_PLANE];

    int64_t cloudTopHeights[TERRAIN_HEIGHT_CACHE_GRID_PLANE];
    int64_t cloudBottomHeights[TERRAIN_HEIGHT_CACHE_GRID_PLANE];

    bool dynamicWaterColumns[TERRAIN_HEIGHT_CACHE_GRID_PLANE];
} TerrainHeightCacheEntry;

typedef struct {
    TerrainHeightCacheEntry entries[TERRAIN_HEIGHT_CACHE_ENTRIES];
    uint64_t clock;
} TerrainHeightCache;

typedef struct {
    TerrainWorkers *workers;
    void *perlinNode;
    int index;

    void *skylandsNoiseCache;
    TerrainHeightCache heightCache;
} TerrainWorkerContext;

struct TerrainWorkers {
    SDL_Thread *threads[TERRAIN_WORKER_COUNT];
    TerrainWorkerContext contexts[TERRAIN_WORKER_COUNT];

    int threadCount;

    SDL_Mutex *mutex;
    SDL_Condition *workCondition;
    SDL_Condition *resultCondition;

    TerrainJob jobs[TERRAIN_JOB_QUEUE_CAPACITY];
    size_t jobRead;
    size_t jobWrite;
    size_t jobCount;

    TerrainResult results[TERRAIN_RESULT_QUEUE_CAPACITY];
    size_t resultRead;
    size_t resultWrite;
    size_t resultCount;

    TerrainCoord pending[TERRAIN_PENDING_CAPACITY];
    size_t pendingCount;

    bool running;
    bool initialized;
};

static bool uploadVoxelMesh(
    const VoxelMesh *mesh,
    GPUMesh *opaqueGPU,
    GPUMesh *translucentGPU
) {
    if (!mesh || !opaqueGPU || !translucentGPU)
        return false;

    memset(opaqueGPU, 0, sizeof(*opaqueGPU));
    memset(translucentGPU, 0, sizeof(*translucentGPU));

    opaqueGPU->vertexBuffer.idx = UINT16_MAX;
    opaqueGPU->indexBuffer.idx = UINT16_MAX;

    translucentGPU->vertexBuffer.idx = UINT16_MAX;
    translucentGPU->indexBuffer.idx = UINT16_MAX;

    if (
        mesh->opaque.indexCount > 0 &&
        !rendererUploadMesh(opaqueGPU, &mesh->opaque)
    ) {
        goto fail;
    }

    if (
        mesh->translucent.indexCount > 0 &&
        !rendererUploadMesh(translucentGPU, &mesh->translucent)
    ) {
        goto fail;
    }

    return true;

fail:
    rendererDestroyMesh(opaqueGPU);
    rendererDestroyMesh(translucentGPU);

    return false;
}

static TerrainWorkers terrainWorkers;

static bool terrainCoordEqual(
    TerrainCoord a,
    TerrainCoord b
) {
    return
        a.x == b.x &&
        a.y == b.y &&
        a.z == b.z;
}

static bool terrainCoordPending(TerrainCoord coord) {
    for (size_t i = 0; i < terrainWorkers.pendingCount; ++i) {
        if (terrainCoordEqual(
            terrainWorkers.pending[i],
            coord
        )) {
            return true;
        }
    }

    return false;
}

static void terrainRemovePending(TerrainCoord coord) {
    for (size_t i = 0; i < terrainWorkers.pendingCount; ++i) {
        if (!terrainCoordEqual(
            terrainWorkers.pending[i],
            coord
        )) {
            continue;
        }

        terrainWorkers.pending[i] =
            terrainWorkers.pending[terrainWorkers.pendingCount - 1];

        --terrainWorkers.pendingCount;
        return;
    }
}

static void terrainFreeResult(TerrainResult *result)
{
    if (!result)
        return;

    SDL_free(result->blocks);
    SDL_free(result->fluids);

    voxelMeshDestroy(&result->mesh);
    voxelMeshDestroy(&result->fluidMesh);

    SDL_memset(result, 0, sizeof(*result));
}

static Corner *findTerrainCorner(TerrainCoord coord);

static TerrainCoord *terrainMeshQueue = NULL;
static size_t terrainMeshQueueRead = 0;
static size_t terrainMeshQueueCount = 0;
static size_t terrainMeshQueueCapacity = 0;
static bool terrainMeshQueueFallback = false;

static TerrainCoord *terrainFluidMeshQueue = NULL;
static size_t terrainFluidMeshQueueRead = 0;
static size_t terrainFluidMeshQueueCount = 0;
static size_t terrainFluidMeshQueueCapacity = 0;
static bool terrainFluidMeshQueueFallback = false;

static bool queueTerrainCornerMesh(
    Corner *corner,
    int64_t x,
    int64_t y,
    int64_t z
) {
    if (!corner || !corner->dirty)
        return true;

    if (corner->meshQueued || terrainMeshQueueFallback)
        return true;

    if (terrainMeshQueueRead == terrainMeshQueueCount) {
        terrainMeshQueueRead = 0;
        terrainMeshQueueCount = 0;
    }

    if (
        terrainMeshQueueCount >= terrainMeshQueueCapacity &&
        terrainMeshQueueRead > 0
    ) {
        size_t remaining =
            terrainMeshQueueCount - terrainMeshQueueRead;

        SDL_memmove(
            terrainMeshQueue,
            terrainMeshQueue + terrainMeshQueueRead,
            remaining * sizeof(TerrainCoord)
        );

        terrainMeshQueueCount = remaining;
        terrainMeshQueueRead = 0;
    }

    if (terrainMeshQueueCount >= terrainMeshQueueCapacity) {
        size_t newCapacity =
            terrainMeshQueueCapacity == 0
                ? 128
                : terrainMeshQueueCapacity * 2;

        if (
            newCapacity < terrainMeshQueueCapacity ||
            newCapacity > SIZE_MAX / sizeof(TerrainCoord)
        ) {
            terrainMeshQueueFallback = true;
            return true;
        }

        TerrainCoord *newQueue = SDL_realloc(
            terrainMeshQueue,
            newCapacity * sizeof(TerrainCoord)
        );

        if (!newQueue) {
            terrainMeshQueueFallback = true;
            return true;
        }

        terrainMeshQueue = newQueue;
        terrainMeshQueueCapacity = newCapacity;
    }

    terrainMeshQueue[terrainMeshQueueCount++] = (TerrainCoord) {
        .x = x,
        .y = y,
        .z = z
    };

    corner->meshQueued = true;

    return true;
}

static bool queueTerrainCornerFluidMesh(
    Corner *corner,
    int64_t x,
    int64_t y,
    int64_t z
) {
    if (!corner || !corner->fluidDirty)
        return true;

    /*
     * A job already owns a snapshot of this corner.
     * Remember that another rebuild is needed, rather
     * than adding another queue entry.
     */
    if (corner->fluidInFlight) {
        corner->fluidResubmit = true;
        return true;
    }

    if (corner->fluidQueued || terrainFluidMeshQueueFallback)
        return true;

    if (terrainFluidMeshQueueRead == terrainFluidMeshQueueCount) {
        terrainFluidMeshQueueRead = 0;
        terrainFluidMeshQueueCount = 0;
    }

    if (
        terrainFluidMeshQueueCount >= terrainFluidMeshQueueCapacity &&
        terrainFluidMeshQueueRead > 0
    ) {
        size_t remaining =
            terrainFluidMeshQueueCount - terrainFluidMeshQueueRead;

        SDL_memmove(
            terrainFluidMeshQueue,
            terrainFluidMeshQueue + terrainFluidMeshQueueRead,
            remaining * sizeof(TerrainCoord)
        );

        terrainFluidMeshQueueCount = remaining;
        terrainFluidMeshQueueRead = 0;
    }

    if (terrainFluidMeshQueueCount >= terrainFluidMeshQueueCapacity) {
        size_t newCapacity =
            terrainFluidMeshQueueCapacity == 0
                ? 128
                : terrainFluidMeshQueueCapacity * 2;

        if (
            newCapacity < terrainFluidMeshQueueCapacity ||
            newCapacity > SIZE_MAX / sizeof(TerrainCoord)
        ) {
            terrainFluidMeshQueueFallback = true;
            return true;
        }

        TerrainCoord *newQueue = SDL_realloc(
            terrainFluidMeshQueue,
            newCapacity * sizeof(TerrainCoord)
        );

        if (!newQueue) {
            terrainFluidMeshQueueFallback = true;
            return true;
        }

        terrainFluidMeshQueue = newQueue;
        terrainFluidMeshQueueCapacity = newCapacity;
    }

    terrainFluidMeshQueue[terrainFluidMeshQueueCount++] = (TerrainCoord) {
        .x = x,
        .y = y,
        .z = z
    };

    corner->fluidQueued = true;

    return true;
}

static void processTerrainFluidMeshQueue(size_t maxSubmissions)
{
    if (!theWorldInitialized || !terrainMeshJobs.initialized)
        return;

    size_t submitted = 0;

    while (
        terrainFluidMeshQueueRead < terrainFluidMeshQueueCount &&
        submitted < maxSubmissions
    ) {
        TerrainCoord coord =
            terrainFluidMeshQueue[terrainFluidMeshQueueRead++];

        Corner *corner = findTerrainCorner(coord);

        if (!corner)
            continue;

        corner->fluidQueued = false;

        if (!corner->fluidDirty || corner->fluidInFlight)
            continue;

        if (!terrainMeshJobsSubmitFluid(
            &terrainMeshJobs,
            (TerrainMeshCoord) {
                .x = coord.x,
                .y = coord.y,
                .z = coord.z
            },
            corner->blockRevision,
            corner->fluidRevision,
            terrainWorldEpoch,
            corner->blocks,
            corner->fluids
        )) {
            queueTerrainCornerFluidMesh(
                corner,
                coord.x,
                coord.y,
                coord.z
            );

            break;
        }

        corner->fluidInFlight = true;
        corner->fluidResubmit = false;

        ++submitted;
    }

    if (terrainFluidMeshQueueRead == terrainFluidMeshQueueCount) {
        terrainFluidMeshQueueRead = 0;
        terrainFluidMeshQueueCount = 0;
    }
}

// --------------------------------------------------
// Seeded FastNoise2 Perlin noise
// --------------------------------------------------

static uint64_t terrainMix64(uint64_t value) {
    value ^= value >> 30;
    value *= UINT64_C(0xbf58476d1ce4e5b9);
    value ^= value >> 27;
    value *= UINT64_C(0x94d049bb133111eb);
    value ^= value >> 31;
    return value;
}

static float terrainNoiseOffset(uint64_t layer, uint64_t axis) {
    uint64_t seed = terrainMix64(
        worldSeed ^
        (layer * UINT64_C(0x9e3779b97f4a7c15)) ^
        (axis * UINT64_C(0x6a09e667f3bcc909))
    );
    return (float)(seed & UINT64_C(0xFFFFF)) * 0.125f;
}

static int terrainNoiseSeed(uint64_t layer, int octave) {
    uint64_t seed = terrainMix64(
        worldSeed ^
        (layer * UINT64_C(0x9e3779b97f4a7c15)) ^
        ((uint64_t)octave * UINT64_C(0x6a09e667f3bcc909))
    );
    return (int)(uint32_t)seed;
}

static bool terrainNoiseInit(void) {
    if (terrainNoiseInitialized && terrainPerlinMetadataId >= 0)
        return true;

    terrainNoiseInitialized = false;
    terrainPerlinMetadataId = -1;

    const int metadataCount = fnGetMetadataCount();

    for (int i = 0; i < metadataCount; ++i) {
        const char *name = fnGetMetadataName(i);

        if (name && strcmp(name, "Perlin") == 0) {
            terrainPerlinMetadataId = i;
            break;
        }
    }

    if (terrainPerlinMetadataId < 0) {
        SDL_Log(
            "FastNoise2 metadata does not contain the Perlin generator."
        );
        return false;
    }

    terrainNoiseInitialized = true;

    SDL_Log(
        "FastNoise2 Perlin metadata initialized."
    );

    return true;
}

static void *terrainNoiseCreateWorkerNode(void) {
    if (!terrainNoiseInitialized || terrainPerlinMetadataId < 0) {
        SDL_Log(
            "Invalid terrain noise state: initialized=%d, Perlin metadata ID=%d",
            terrainNoiseInitialized,
            terrainPerlinMetadataId
        );
        return NULL;
    }

    void *node = fnNewFromMetadata(
        terrainPerlinMetadataId,
        UINT_MAX
    );

    if (!node) {
        SDL_Log("fnNewFromMetadata failed for worker Perlin node.");
        return NULL;
    }

    // Keep the remainder of the function unchanged.

    bool scaleSet = false;

    const int variableCount =
        fnGetMetadataVariableCount(terrainPerlinMetadataId);

    for (int i = 0; i < variableCount; ++i) {
        const char *name =
            fnGetMetadataVariableName(terrainPerlinMetadataId, i);

        if (name && strcmp(name, "Feature Scale") == 0) {
            scaleSet = fnSetVariableFloat(
                node,
                i,
                1.0f
            );
            break;
        }
    }

    if (!scaleSet) {
        fnDeleteNodeRef(node);

        SDL_Log(
            "Worker Perlin node did not expose its Feature Scale variable."
        );

        return NULL;
    }

    return node;
}

static void terrainNoiseShutdown(void) {
    terrainPerlinMetadataId = -1;
    terrainNoiseInitialized = false;
}

static float terrainClamp01(float value) {
    if (value < 0.0f)
        return 0.0f;
    if (value > 1.0f)
        return 1.0f;
    return value;
}

static float terrainSmoothstep(
    float edge0,
    float edge1,
    float value
) {
    float t = terrainClamp01(
        (value - edge0) / (edge1 - edge0)
    );
    return t * t * (3.0f - 2.0f * t);
}

/*
 * Keep the previous four-octave FBm-like terrain profile, but every
 * octave is generated by FastNoise2's Perlin node. No Simplex,
 * Value, Cellular, or other noise model is used.
 */
static float terrainNoise2D(
    void *generator,
    int64_t worldX,
    int64_t worldZ,
    float frequency,
    uint64_t layer
) {
    if (!generator)
        return 0.0f;

    float value = 0.0f;
    float amplitude = 1.0f;
    float octaveFrequency = frequency;

    for (int octave = 0; octave < 4; ++octave) {
        value += fnGenSingle2D(
            generator,
            (float)worldX * octaveFrequency +
                terrainNoiseOffset(layer, 0),
            (float)worldZ * octaveFrequency +
                terrainNoiseOffset(layer, 2),
            terrainNoiseSeed(layer, octave)
        ) * amplitude;

        octaveFrequency *= 2.0f;
        amplitude *= 0.5f;
    }

    return value;
}

static float terrainNoise3D(
    void *generator,
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ,
    float frequency,
    uint64_t layer,
    int octaves
) {
    if (!generator)
        return 0.0f;

    float value = 0.0f;
    float amplitude = 1.0f;
    float octaveFrequency = frequency;

    for (int octave = 0; octave < octaves; ++octave) {
        value += fnGenSingle3D(
            generator,
            (float)worldX * octaveFrequency +
                terrainNoiseOffset(layer, 0),
            (float)worldY * octaveFrequency +
                terrainNoiseOffset(layer, 1),
            (float)worldZ * octaveFrequency +
                terrainNoiseOffset(layer, 2),
            terrainNoiseSeed(layer, octave)
        ) * amplitude;

        octaveFrequency *= 2.0f;
        amplitude *= 0.5f;
    }

    return value;
}

#define TERRAIN_NOISE_GRID_SIZE \
    (CORNER_SIZE + CORNER_PAD * 2)

#define TERRAIN_NOISE_GRID_PLANE \
    (TERRAIN_NOISE_GRID_SIZE * TERRAIN_NOISE_GRID_SIZE)

#define TERRAIN_NOISE_GRID_VOLUME \
    (TERRAIN_NOISE_GRID_PLANE * TERRAIN_NOISE_GRID_SIZE)

typedef struct {
    void *generator;

    int64_t baseX;
    int64_t baseY;
    int64_t baseZ;

    int64_t caveMinY;
    int caveHeight;

    bool caveNoiseReady;

    float *storage;
    float *noise2D[12];
    float *noise3D[4];
    float *scratch; 
} TerrainNoiseBatch;

typedef struct {
    void *generator;

    int64_t baseX;
    int64_t baseY;
    int64_t baseZ;

    float *storage;

    float *continental;
    float *mass;
    float *detail;
    float *clouds;
    float *scratch;
    float *rangeScratch;

    float *lakes;

    bool densityReady;
} SkylandsNoiseBatch;

static bool terrainNoiseBatchInit(
    TerrainNoiseBatch *batch,
    void *generator,
    int64_t baseX,
    int64_t baseY,
    int64_t baseZ
) {
    if (!batch || !generator)
        return false;

    SDL_memset(batch, 0, sizeof(*batch));

    batch->generator = generator;

    const size_t twoDCount =
        12u * (size_t)TERRAIN_NOISE_GRID_PLANE;

    const size_t threeDCount =
        4u * (size_t)TERRAIN_NOISE_GRID_VOLUME;

    const size_t totalCount =
        twoDCount + threeDCount +
        (size_t)TERRAIN_NOISE_GRID_VOLUME;

    batch->storage = SDL_malloc(totalCount * sizeof(float));

    if (!batch->storage)
        return false;

    batch->baseX = baseX;
    batch->baseY = baseY;
    batch->baseZ = baseZ;

    float *cursor = batch->storage;

    for (int i = 0; i < 12; ++i) {
        batch->noise2D[i] = cursor;
        cursor += TERRAIN_NOISE_GRID_PLANE;
    }

    for (int i = 0; i < 4; ++i) {
        batch->noise3D[i] = cursor;
        cursor += TERRAIN_NOISE_GRID_VOLUME;
    }

    batch->scratch = cursor;

    return true;
}

static void terrainNoiseBatchDestroy(TerrainNoiseBatch *batch) {
    if (!batch)
        return;

    SDL_free(batch->storage);
    SDL_memset(batch, 0, sizeof(*batch));
}

static void terrainGenerateFractalGrid2D(
    void *generator,
    float *output,
    float *scratch,
    int64_t originX,
    int64_t originZ,
    float frequency,
    uint64_t layer,
    int octaves
) {
    const size_t count = TERRAIN_NOISE_GRID_PLANE;

    SDL_memset(output, 0, count * sizeof(float));

    float amplitude = 1.0f;
    float octaveFrequency = frequency;

    for (int octave = 0; octave < octaves; ++octave) {
        fnGenUniformGrid2D(
            generator,
            scratch,
            (float)originX * octaveFrequency +
                terrainNoiseOffset(layer, 0),
            (float)originZ * octaveFrequency +
                terrainNoiseOffset(layer, 2),
            TERRAIN_NOISE_GRID_SIZE,
            TERRAIN_NOISE_GRID_SIZE,
            octaveFrequency,
            octaveFrequency,
            terrainNoiseSeed(layer, octave),
            NULL
        );

        for (size_t i = 0; i < count; ++i)
            output[i] += scratch[i] * amplitude;

        octaveFrequency *= 2.0f;
        amplitude *= 0.5f;
    }
}

static void terrainGenerateFractalGrid3D(
    void *generator,
    float *output,
    float *scratch,
    int64_t originX,
    int64_t originY,
    int64_t originZ,
    float frequency,
    uint64_t layer,
    int octaves,
    int height
) {
    const int width = TERRAIN_NOISE_GRID_SIZE;
    const int depth = TERRAIN_NOISE_GRID_SIZE;

    const size_t count =
        (size_t)width * (size_t)height * (size_t)depth;

    SDL_memset(output, 0, count * sizeof(float));

    float amplitude = 1.0f;
    float octaveFrequency = frequency;

    for (int octave = 0; octave < octaves; ++octave) {
        fnGenUniformGrid3D(
            generator,
            scratch,

            (float)originX * octaveFrequency +
                terrainNoiseOffset(layer, 0),

            (float)originY * octaveFrequency +
                terrainNoiseOffset(layer, 1),

            (float)originZ * octaveFrequency +
                terrainNoiseOffset(layer, 2),

            width,
            height,
            depth,

            octaveFrequency,
            octaveFrequency,
            octaveFrequency,

            terrainNoiseSeed(layer, octave),
            NULL
        );

        for (size_t i = 0; i < count; ++i)
            output[i] += scratch[i] * amplitude;

        octaveFrequency *= 2.0f;
        amplitude *= 0.5f;
    }
}


static bool skylandsNoiseBatchInit(
    SkylandsNoiseBatch *batch,
    void *generator,
    int64_t baseX,
    int64_t baseY,
    int64_t baseZ
) {
    if (!batch || !generator)
        return false;

    SDL_memset(batch, 0, sizeof(*batch));

    batch->generator = generator;
    batch->baseX = baseX;
    batch->baseY = baseY;
    batch->baseZ = baseZ;

    const size_t volume = (size_t)SKYLANDS_NOISE_VOLUME;

    const size_t plane =
        (size_t)TERRAIN_NOISE_GRID_SIZE *
        (size_t)TERRAIN_NOISE_GRID_SIZE;

    batch->storage = SDL_malloc((volume * 5u + plane + (size_t)CORNER_SIZE * plane) * sizeof(float));

    if (!batch->storage) {
        SDL_memset(batch, 0, sizeof(*batch));
        return false;
    }

    float *cursor = batch->storage;

    batch->continental = cursor;
    cursor += volume;

    batch->mass = cursor;
    cursor += volume;

    batch->detail = cursor;
    cursor += volume;

    batch->clouds = cursor;
    cursor += volume;

    batch->scratch = cursor;
    cursor += volume;

    batch->lakes = cursor;
    cursor += plane;
    batch->rangeScratch = cursor;

    return true;
}

static void skylandsNoiseBatchDestroy(
    SkylandsNoiseBatch *batch
) {
    if (!batch)
        return;

    SDL_free(batch->storage);
    SDL_memset(batch, 0, sizeof(*batch));
}

static void terrainWorkerSkylandsCacheDestroy(
    TerrainWorkerContext *context
) {
    if (!context || !context->skylandsNoiseCache)
        return;

    SkylandsNoiseBatch *batch =
        context->skylandsNoiseCache;

    skylandsNoiseBatchDestroy(batch);
    SDL_free(batch);

    context->skylandsNoiseCache = NULL;
}

static bool skylandsNoiseBatchGenerate(
    SkylandsNoiseBatch *batch
) {
    if (
        !batch ||
        !batch->generator ||
        !batch->storage
    ) {
        return false;
    }

    const int64_t originX =
        batch->baseX - CORNER_PAD;

    const int64_t originY = batch->baseY - SKYLANDS_NOISE_VERTICAL_PAD;

    const int64_t originZ =
        batch->baseZ - CORNER_PAD;

    /*
     * Broad regional landmass distribution.
     */
    terrainGenerateFractalGrid3D(
        batch->generator,
        batch->continental,
        batch->scratch,
        originX,
        originY,
        originZ,
        SKYLANDS_CONTINENTAL_FREQUENCY,
        SKYLANDS_NOISE_CONTINENTAL,
        3,
        SKYLANDS_NOISE_HEIGHT
    );

    /*
     * Main island shapes.
     */
    terrainGenerateFractalGrid3D(
        batch->generator,
        batch->mass,
        batch->scratch,
        originX,
        originY,
        originZ,
        SKYLANDS_MASS_FREQUENCY,
        SKYLANDS_NOISE_MASS,
        4,
        SKYLANDS_NOISE_HEIGHT
    );

    /*
     * Smaller irregularities in the terrain density.
     */
    terrainGenerateFractalGrid3D(
        batch->generator,
        batch->detail,
        batch->scratch,
        originX,
        originY,
        originZ,
        SKYLANDS_DETAIL_FREQUENCY,
        SKYLANDS_NOISE_DETAIL,
        3,
        SKYLANDS_NOISE_HEIGHT
    );

    /*
     * Separate field reserved for the cloud formations.
     */
    terrainGenerateFractalGrid3D(
        batch->generator,
        batch->clouds,
        batch->scratch,
        originX,
        originY,
        originZ,
        SKYLANDS_CLOUD_FREQUENCY,
        SKYLANDS_NOISE_CLOUDS,
        3,
        SKYLANDS_NOISE_HEIGHT
    );

    /*
    * Two-dimensional lake distribution.
    *
    * This determines where the upper surfaces of islands
    * develop lakes. It is independent of the overworld.
    */
    terrainGenerateFractalGrid2D(
        batch->generator,
        batch->lakes,
        batch->scratch,
        originX,
        originZ,
        SKYLANDS_LAKE_FREQUENCY,
        SKYLANDS_NOISE_LAKES,
        3
    );

    return true;
}

static float skylandsLakeNoiseGet(
    const SkylandsNoiseBatch *batch,
    int64_t worldX,
    int64_t worldZ
) {
    if (!batch || !batch->lakes)
        return 0.0f;

    if (
        worldX < batch->baseX - CORNER_PAD ||
        worldX >= batch->baseX + CORNER_SIZE + CORNER_PAD ||
        worldZ < batch->baseZ - CORNER_PAD ||
        worldZ >= batch->baseZ + CORNER_SIZE + CORNER_PAD
    ) {
        return 0.0f;
    }

    const size_t x =
        (size_t)(worldX - batch->baseX + CORNER_PAD);

    const size_t z =
        (size_t)(worldZ - batch->baseZ + CORNER_PAD);

    return batch->lakes[
        z * (size_t)TERRAIN_NOISE_GRID_SIZE + x
    ];
}

static size_t skylandsNoiseIndex(
    const SkylandsNoiseBatch *batch,
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ
) {
    const size_t x =
        (size_t)(worldX - batch->baseX + CORNER_PAD);

    const size_t y =
        (size_t)(worldY - batch->baseY + SKYLANDS_NOISE_VERTICAL_PAD);

    const size_t z =
        (size_t)(worldZ - batch->baseZ + CORNER_PAD);

    return (
        z * (size_t)SKYLANDS_NOISE_HEIGHT + y
    ) * (size_t)TERRAIN_NOISE_GRID_SIZE + x;
}

static float skylandsNoiseBatchGet(
    const SkylandsNoiseBatch *batch,
    const float *field,
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ
) {
    if (!batch || !field)
        return 0.0f;

    if (
        worldX < batch->baseX - CORNER_PAD ||
        worldX >= batch->baseX + CORNER_SIZE + CORNER_PAD ||
        worldY < batch->baseY - SKYLANDS_NOISE_VERTICAL_PAD ||
        worldY >= batch->baseY + CORNER_SIZE + SKYLANDS_NOISE_VERTICAL_PAD ||
        worldZ < batch->baseZ - CORNER_PAD ||
        worldZ >= batch->baseZ + CORNER_SIZE + CORNER_PAD
    ) {
        return 0.0f;
    }

    return field[
        skylandsNoiseIndex(
            batch,
            worldX,
            worldY,
            worldZ
        )
    ];
}

/*
 * Three-dimensional skylands density.
 *
 * The original density profile is preserved inside the
 * original skylands range.
 *
 * Below and above that range, density smoothly tapers
 * instead of terminating at a hard boundary.
 */
static float skylandsDensity(
    const SkylandsNoiseBatch *batch,
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ
) {
    if (
        worldY < SKYLANDS_BLEND_MIN_Y ||
        worldY > SKYLANDS_BLEND_MAX_Y
    ) {
        return -1.0f;
    }

    const float continental = skylandsNoiseBatchGet(
        batch,
        batch->continental,
        worldX,
        worldY,
        worldZ
    );

    const float mass = skylandsNoiseBatchGet(
        batch,
        batch->mass,
        worldX,
        worldY,
        worldZ
    );

    const float detail = skylandsNoiseBatchGet(
        batch,
        batch->detail,
        worldX,
        worldY,
        worldZ
    );

    float verticalGradient;

    if (worldY < SKYLANDS_MIN_Y) {
        /*
         * Lower transition.
         *
         * At SKYLANDS_MIN_Y, the original density is preserved.
         * Moving downward progressively suppresses the islands.
         */
        const float fade = 1.0f - terrainSmoothstep(
            (float)SKYLANDS_BLEND_MIN_Y,
            (float)SKYLANDS_MIN_Y,
            (float)worldY
        );

        verticalGradient =
            -0.57f - fade * 3.0f;
    }
    else if (worldY > SKYLANDS_MAX_Y) {
        /*
         * Upper transition.
         */
        const float fade = terrainSmoothstep(
            (float)SKYLANDS_MAX_Y,
            (float)SKYLANDS_BLEND_MAX_Y,
            (float)worldY
        );

        verticalGradient =
            -0.57f - fade * 3.0f;
    }
    else {
        /*
         * Original skylands vertical profile.
         */
        const float verticalDistance =
            fabsf((float)(worldY - SKYLANDS_CENTER_Y)) /
            (float)SKYLANDS_HALF_HEIGHT;

        verticalGradient =
            0.28f -
            verticalDistance * verticalDistance * 0.85f;
    }

    return
        continental * 0.55f +
        mass * 0.80f +
        detail * 0.12f +
        verticalGradient;
}

static void skylandsDensityCacheGenerate(
    SkylandsNoiseBatch *batch
) {
    if (!batch || !batch->scratch)
        return;

    const int width = TERRAIN_NOISE_GRID_SIZE;
    const int height = SKYLANDS_NOISE_HEIGHT;

    const int64_t originX = batch->baseX - CORNER_PAD;
    const int64_t originY =
        batch->baseY - SKYLANDS_NOISE_VERTICAL_PAD;
    const int64_t originZ = batch->baseZ - CORNER_PAD;

    for (int z = 0; z < width; ++z) {
        const int64_t worldZ = originZ + z;

        for (int y = 0; y < height; ++y) {
            const int64_t worldY = originY + y;

            const size_t row =
                ((size_t)z * height + y) * width;

            for (int x = 0; x < width; ++x) {
                const size_t index = row + x;

                batch->scratch[index] = skylandsDensity(
                    batch,
                    originX + x,
                    worldY,
                    worldZ
                );
            }
        }
    }

    batch->densityReady = true;
}

static inline float skylandsDensityCached(
    const SkylandsNoiseBatch *batch,
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ
) {
    if (!batch || !batch->densityReady)
        return -1.0f;

    if (
        worldY < SKYLANDS_BLEND_MIN_Y ||
        worldY > SKYLANDS_BLEND_MAX_Y
    ) {
        return -1.0f;
    }

    if (
        worldX < batch->baseX - CORNER_PAD ||
        worldX >= batch->baseX + CORNER_SIZE + CORNER_PAD ||
        worldY < batch->baseY - SKYLANDS_NOISE_VERTICAL_PAD ||
        worldY >= batch->baseY + CORNER_SIZE +
            SKYLANDS_NOISE_VERTICAL_PAD ||
        worldZ < batch->baseZ - CORNER_PAD ||
        worldZ >= batch->baseZ + CORNER_SIZE + CORNER_PAD
    ) {
        return skylandsDensity(
            batch, worldX, worldY, worldZ
        );
    }

    return batch->scratch[
        skylandsNoiseIndex(
            batch,
            worldX,
            worldY,
            worldZ
        )
    ];
}


static bool skylandsNoiseBatchPrepare(
    SkylandsNoiseBatch *batch,
    void *generator,
    int64_t baseX,
    int64_t baseY,
    int64_t baseZ
) {
    if (!batch || !generator)
        return false;

    /*
     * First use: allocate and generate everything.
     */
    if (!batch->storage) {
        if (!skylandsNoiseBatchInit(
            batch,
            generator,
            baseX,
            baseY,
            baseZ
        )) {
            return false;
        }

        if (!skylandsNoiseBatchGenerate(batch))
            return false;

        skylandsDensityCacheGenerate(batch);
        return batch->densityReady;
    }

    batch->generator = generator;

    const bool sameHorizontalPosition =
        batch->baseX == baseX &&
        batch->baseZ == baseZ;

    const int64_t verticalDifference =
        baseY - batch->baseY;

    /*
     * Exact cache hit.
     */
    if (
        sameHorizontalPosition &&
        verticalDifference == 0 &&
        batch->densityReady
    ) {
        return true;
    }

    if (
        !sameHorizontalPosition ||
        verticalDifference != 0 ||
        !batch->densityReady
    ) {
        batch->baseX = baseX;
        batch->baseY = baseY;
        batch->baseZ = baseZ;
        batch->densityReady = false;

        if (!skylandsNoiseBatchGenerate(batch))
            return false;

        skylandsDensityCacheGenerate(batch);
    }

    return batch->densityReady;
}

/*
 * Smooth maximum.
 *
 * This is the density equivalent of a smooth union:
 * two nearby solid fields merge without a sharp seam.
 */
static float terrainSmoothMax(
    float a,
    float b,
    float blendDistance
) {
    float h = fmaxf(
        blendDistance - fabsf(a - b),
        0.0f
    ) / blendDistance;

    return fmaxf(a, b) +
        h * h * blendDistance * 0.25f;
}

/*
 * Signed density of the original thick cloud cover.
 *
 * Positive values are inside the cloud layer.
 * Negative values are outside it.
 */
static float cloudCoverTerrainDensity(
    int64_t worldY,
    int64_t cloudTop,
    int64_t cloudBottom
) {
    const float distanceFromBottom =
        (float)(worldY - cloudBottom) + 0.5f;

    const float distanceFromTop =
        (float)(cloudTop - worldY) + 0.5f;

    return fminf(
        distanceFromBottom,
        distanceFromTop
    );
}

/*
 * Extend the cloud cover upward using the skylands'
 * independent 3D cloud noise.
 *
 * This produces irregular cloud formations rather than
 * simply extending the entire cloud layer vertically.
 */
static float cloudCoverBridgeDensity(
    const SkylandsNoiseBatch *batch,
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ,
    int64_t cloudTop
) {
    if (worldY <= cloudTop)
        return -1000000.0f;

    const float cloudNoise = skylandsNoiseBatchGet(
        batch,
        batch->clouds,
        worldX,
        worldY,
        worldZ
    );

    return
        cloudNoise * SKYLANDS_CLOUD_BRIDGE_HEIGHT -
        (float)(worldY - cloudTop);
}

#define SKYLANDS_DENSITY_THRESHOLD 0.35f

static uint8_t getSkylandsTerrainBlock(
    const SkylandsNoiseBatch *batch,
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ,
    float density
) {
    if (density < SKYLANDS_DENSITY_THRESHOLD)
        return BLOCK_AIR;

    const float above1 = skylandsDensityCached(
        batch, worldX, worldY + 1, worldZ
    );

    if (above1 < SKYLANDS_DENSITY_THRESHOLD)
        return BLOCK_GRASS;

    for (int depth = 2; depth <= 4; ++depth) {
        const float above = skylandsDensityCached(
            batch,
            worldX,
            worldY + depth,
            worldZ
        );

        if (above < SKYLANDS_DENSITY_THRESHOLD)
            return BLOCK_DIRT;
    }

    return BLOCK_STONE;
}

#define SKYLANDS_CLOUD_SUPPORT_DEPTH 4

#define SKYLANDS_CLOUD_SUPPORT_THRESHOLD -0.15f
#define SKYLANDS_CLOUD_SUPPORT_DEPTH_STEP 0.10f

#define SKYLANDS_CLOUD_DETACHED_THRESHOLD 0.55f

static bool skylandsShouldPlaceCloud(
    const SkylandsNoiseBatch *batch,
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ
) {
    if (
        worldY < SKYLANDS_MIN_Y ||
        worldY > SKYLANDS_MAX_Y
    ) {
        return false;
    }

    /*
     * Never place clouds inside solid terrain.
     */
    if (
        skylandsDensityCached(
            batch,
            worldX,
            worldY,
            worldZ
        ) >= SKYLANDS_DENSITY_THRESHOLD
    ) {
        return false;
    }

    const float cloudNoise = skylandsNoiseBatchGet(
        batch,
        batch->clouds,
        worldX,
        worldY,
        worldZ
    );

    /*
     * Support clouds.
     *
     * Search upward for nearby solid terrain. The further
     * away the underside is, the more selective placement
     * becomes.
     */
    for (
        int depth = 1;
        depth <= SKYLANDS_CLOUD_SUPPORT_DEPTH;
        ++depth
    ) {
        const float above = skylandsDensityCached(
            batch,
            worldX,
            worldY + depth,
            worldZ
        );

        if (above >= SKYLANDS_DENSITY_THRESHOLD) {
            const float threshold =
                SKYLANDS_CLOUD_SUPPORT_THRESHOLD +
                (float)(depth - 1) *
                SKYLANDS_CLOUD_SUPPORT_DEPTH_STEP;

            return cloudNoise > threshold;
        }
    }

    /*
     * Detached cloud formations.
     *
     * These use their own 3D noise field, with a small
     * contribution from the other fields to create
     * broad, irregular cloud clusters.
     */
    const float continental = skylandsNoiseBatchGet(
        batch,
        batch->continental,
        worldX,
        worldY,
        worldZ
    );

    const float detail = skylandsNoiseBatchGet(
        batch,
        batch->detail,
        worldX,
        worldY,
        worldZ
    );

    const float verticalDistance =
        fabsf((float)(worldY - SKYLANDS_CENTER_Y)) /
        (float)SKYLANDS_HALF_HEIGHT;

    const float cloudDensity =
        cloudNoise * 0.70f +
        continental * 0.20f +
        detail * 0.10f -
        verticalDistance * 0.12f;

    return cloudDensity > SKYLANDS_CLOUD_DETACHED_THRESHOLD;
}

static bool terrainNoiseBatchGenerateHeight(
    TerrainNoiseBatch *batch
) {
    if (!batch || !batch->storage || !batch->generator)
        return false;

    const int64_t originX = batch->baseX - CORNER_PAD;
    const int64_t originZ = batch->baseZ - CORNER_PAD;

    terrainGenerateFractalGrid2D(
        batch->generator,
        batch->noise2D[0], batch->scratch,
        originX, originZ,
        TERRAIN_CONTINENTAL_FREQUENCY,
        TERRAIN_NOISE_CONTINENTAL, 4
    );

    terrainGenerateFractalGrid2D(
        batch->generator,
        batch->noise2D[1], batch->scratch,
        originX, originZ,
        TERRAIN_HILLS_FREQUENCY,
        TERRAIN_NOISE_HILLS, 4
    );

    terrainGenerateFractalGrid2D(
        batch->generator,
        batch->noise2D[2], batch->scratch,
        originX, originZ,
        TERRAIN_MOUNTAINS_FREQUENCY,
        TERRAIN_NOISE_MOUNTAINS, 4
    );

    terrainGenerateFractalGrid2D(
        batch->generator,
        batch->noise2D[3], batch->scratch,
        originX, originZ,
        TERRAIN_DETAIL_FREQUENCY,
        TERRAIN_NOISE_DETAIL, 4
    );

    terrainGenerateFractalGrid2D(
        batch->generator,
        batch->noise2D[4], batch->scratch,
        originX, originZ,
        TERRAIN_LAKES_FREQUENCY,
        TERRAIN_NOISE_LAKES, 4
    );

    terrainGenerateFractalGrid2D(
        batch->generator,
        batch->noise2D[5],
        batch->scratch,
        originX, originZ,
        CLOUD_TERRAIN_CONTINENTAL_FREQUENCY,
        CLOUD_TERRAIN_NOISE_CONTINENTAL,
        4
    );

    terrainGenerateFractalGrid2D(
        batch->generator,
        batch->noise2D[6],
        batch->scratch,
        originX, originZ,
        CLOUD_TERRAIN_FORMATION_FREQUENCY,
        CLOUD_TERRAIN_NOISE_FORMATIONS,
        4
    );

    terrainGenerateFractalGrid2D(
        batch->generator,
        batch->noise2D[7],
        batch->scratch,
        originX, originZ,
        CLOUD_TERRAIN_DETAIL_FREQUENCY,
        CLOUD_TERRAIN_NOISE_DETAIL,
        3
    );

    return true;
}

static bool terrainNoiseBatchGenerateCaves(
    TerrainNoiseBatch *batch,
    int64_t minY,
    int64_t maxY
) {
    if (!batch || !batch->storage || !batch->generator)
        return false;

    const int64_t gridMinY =
        batch->baseY - CORNER_PAD;

    const int64_t gridMaxY =
        batch->baseY + CORNER_SIZE + CORNER_PAD - 1;

    if (minY < gridMinY)
        minY = gridMinY;

    if (maxY > gridMaxY)
        maxY = gridMaxY;

    if (maxY < minY)
        return false;

    batch->caveMinY = minY;
    batch->caveHeight = (int)(maxY - minY + 1);

    const int64_t originX =
        batch->baseX - CORNER_PAD;

    const int64_t originZ =
        batch->baseZ - CORNER_PAD;

    const size_t count =
        (size_t)TERRAIN_NOISE_GRID_SIZE *
        (size_t)batch->caveHeight *
        (size_t)TERRAIN_NOISE_GRID_SIZE;

    terrainGenerateFractalGrid3D(
        batch->generator,
        batch->noise3D[0],
        batch->scratch,
        originX, minY, originZ,
        CAVE_TUNNEL_FREQUENCY,
        CAVE_NOISE_TUNNEL_A, 3,
        batch->caveHeight
    );

    terrainGenerateFractalGrid3D(
        batch->generator,
        batch->noise3D[1],
        batch->scratch,
        originX, minY, originZ,
        CAVE_TUNNEL_FREQUENCY,
        CAVE_NOISE_TUNNEL_B, 3,
        batch->caveHeight
    );

    terrainGenerateFractalGrid3D(
        batch->generator,
        batch->noise3D[2],
        batch->scratch,
        originX, minY, originZ,
        CAVE_CAVERN_FREQUENCY,
        CAVE_NOISE_CAVERN, 4,
        batch->caveHeight
    );

    terrainGenerateFractalGrid3D(
        batch->generator,
        batch->noise3D[3],
        batch->scratch,
        originX, minY, originZ,
        CAVE_DETAIL_FREQUENCY,
        CAVE_NOISE_CAVERN_DETAIL, 2,
        batch->caveHeight
    );

    batch->caveNoiseReady = count > 0;

    return batch->caveNoiseReady;
}

static size_t terrainNoiseIndex2D(
    const TerrainNoiseBatch *batch,
    int64_t worldX,
    int64_t worldZ
) {
    size_t x = (size_t)(worldX - batch->baseX + CORNER_PAD);
    size_t z = (size_t)(worldZ - batch->baseZ + CORNER_PAD);
    return z * TERRAIN_NOISE_GRID_SIZE + x;
}

static size_t terrainNoiseIndex3D(
    const TerrainNoiseBatch *batch,
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ
) {
    size_t x =
        (size_t)(worldX - batch->baseX + CORNER_PAD);

    size_t y =
        (size_t)(worldY - batch->caveMinY);

    size_t z =
        (size_t)(worldZ - batch->baseZ + CORNER_PAD);

    return (
        z * (size_t)batch->caveHeight + y
    ) * TERRAIN_NOISE_GRID_SIZE + x;
}

static int terrainNoiseBatch2DSlot(uint64_t layer)
{
    if (
        layer >= TERRAIN_NOISE_CONTINENTAL &&
        layer <= TERRAIN_NOISE_LAKES
    ) {
        return (int)(layer - TERRAIN_NOISE_CONTINENTAL);
    }

    if (
        layer >= CLOUD_TERRAIN_NOISE_CONTINENTAL &&
        layer <= CLOUD_TERRAIN_NOISE_DETAIL
    ) {
        return 5 + (int)(
            layer - CLOUD_TERRAIN_NOISE_CONTINENTAL
        );
    }

    return -1;
}

static float terrainNoiseBatch2D(
    const TerrainNoiseBatch *batch,
    uint64_t layer,
    int64_t worldX,
    int64_t worldZ
) {
    int slot = terrainNoiseBatch2DSlot(layer);

    if (!batch || slot < 0 || slot >= 12)
        return 0.0f;

    return batch->noise2D[slot][
        terrainNoiseIndex2D(batch, worldX, worldZ)
    ];
}

static float terrainNoiseBatch3D(
    const TerrainNoiseBatch *batch,
    uint64_t layer,
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ
) {
    return batch->noise3D[layer - CAVE_NOISE_TUNNEL_A][
        terrainNoiseIndex3D(batch, worldX, worldY, worldZ)
    ];
}

// --------------------------------------------------
// Cave generation
// --------------------------------------------------

static bool isCave(void *generator, int64_t worldX, int64_t worldY, int64_t worldZ, const TerrainNoiseBatch *batch, bool _isTopSoil) {
    float tunnelA = 0.0f;
    float tunnelB = 0.0f;
    float cavern = 0.0f;
    float detail = 0.0f;

    if (batch) {
        tunnelA = terrainNoiseBatch3D(
            batch, CAVE_NOISE_TUNNEL_A,
            worldX, worldY, worldZ
        );

        tunnelB = terrainNoiseBatch3D(
            batch, CAVE_NOISE_TUNNEL_B,
            worldX, worldY, worldZ
        );

        if (!_isTopSoil) {
            cavern = terrainNoiseBatch3D(
                batch, CAVE_NOISE_CAVERN,
                worldX, worldY, worldZ
            );

            detail = terrainNoiseBatch3D(
                batch, CAVE_NOISE_CAVERN_DETAIL,
                worldX, worldY, worldZ
            );
        }
    }
    else {
        tunnelA = terrainNoise3D(
            generator,
            worldX, worldY, worldZ,
            CAVE_TUNNEL_FREQUENCY,
            CAVE_NOISE_TUNNEL_A, 3
        );

        tunnelB = terrainNoise3D(
            generator,
            worldX, worldY, worldZ,
            CAVE_TUNNEL_FREQUENCY,
            CAVE_NOISE_TUNNEL_B, 3
        );

        if (!_isTopSoil) {
            cavern = terrainNoise3D(
                generator,
                worldX, worldY, worldZ,
                CAVE_CAVERN_FREQUENCY,
                CAVE_NOISE_CAVERN, 4
            );

            detail = terrainNoise3D(
                generator,
                worldX, worldY, worldZ,
                CAVE_DETAIL_FREQUENCY,
                CAVE_NOISE_CAVERN_DETAIL, 2
            );
        }
    }

    bool tunnel =
        fabsf(tunnelA) < CAVE_TUNNEL_THRESHOLD &&
        fabsf(tunnelB) < CAVE_TUNNEL_THRESHOLD;

    if (tunnel)
        return true;

    float cavernThreshold =
        CAVE_CAVERN_THRESHOLD +
        detail * CAVE_DETAIL_THRESHOLD;

    return cavern > cavernThreshold;
}

// --------------------------------------------------
// Terrain heightmap
// --------------------------------------------------

static int64_t getTerrainHeight(void *generator, int64_t worldX, int64_t worldZ) {
    float continental = terrainNoise2D(
        generator,
        worldX, worldZ, 0.0012f,
        TERRAIN_NOISE_CONTINENTAL
    );

    float hills = terrainNoise2D(
        generator,
        worldX, worldZ, 0.008f,
        TERRAIN_NOISE_HILLS
    );

    float mountainNoise = terrainNoise2D(
        generator,
        worldX, worldZ, 0.0028f,
        TERRAIN_NOISE_MOUNTAINS
    );

    float mountains = 1.0f - fabsf(mountainNoise);

    float landMask = terrainSmoothstep(
        -0.15f, 0.35f, continental
    );

    float detail = terrainNoise2D(
        generator,
        worldX, worldZ, 0.035f,
        TERRAIN_NOISE_DETAIL
    );

    float lakeNoise = terrainNoise2D(
        generator,
        worldX, worldZ, 0.004f,
        TERRAIN_NOISE_LAKES
    );

    float height =
        -1.0f +
        continental * 12.0f +
        hills * 5.0f +
        mountains * landMask * 24.0f +
        detail * 2.0f;

    if (landMask > 0.45f && lakeNoise > 0.35f) {
        float lakeMask = terrainSmoothstep(
            0.35f, 0.7f, lakeNoise
        );

        height -= lakeMask * 18.0f;
    }

    return (int64_t)floorf(height);
}

static void getCloudTerrainHeightsBatch(
    const TerrainNoiseBatch *batch,
    int64_t worldX,
    int64_t worldZ,
    int64_t *outTop,
    int64_t *outBottom
) {
    float continental = terrainNoiseBatch2D(
        batch,
        CLOUD_TERRAIN_NOISE_CONTINENTAL,
        worldX,
        worldZ
    );

    float formations = terrainNoiseBatch2D(
        batch,
        CLOUD_TERRAIN_NOISE_FORMATIONS,
        worldX,
        worldZ
    );

    float detail = terrainNoiseBatch2D(
        batch,
        CLOUD_TERRAIN_NOISE_DETAIL,
        worldX,
        worldZ
    );

    /*
     * Large formations establish the overall cloudscape.
     * Medium noise creates hills, ridges and valleys.
     * Detail adds smaller surface irregularities.
     */
    float topHeight =
        CLOUD_TERRAIN_BASE_HEIGHT +
        continental * 220.0f +
        formations * 110.0f +
        detail * 24.0f;

    /*
     * The thickness always remains above the minimum.
     * Formation noise also influences the underside.
     */
    float thicknessFactor = terrainClamp01(
        0.5f + formations * 0.25f
    );

    float thickness =
        CLOUD_TERRAIN_MIN_THICKNESS +
        thicknessFactor * CLOUD_TERRAIN_THICKNESS_VARIATION;

    int64_t top = (int64_t)floorf(topHeight);

    *outTop = top;
    *outBottom = top - (int64_t)floorf(thickness);
}

static int64_t getTerrainHeightBatch(
    const TerrainNoiseBatch *batch,
    int64_t worldX,
    int64_t worldZ
) {
    float continental = terrainNoiseBatch2D(
        batch, TERRAIN_NOISE_CONTINENTAL, worldX, worldZ
    );

    float hills = terrainNoiseBatch2D(
        batch, TERRAIN_NOISE_HILLS, worldX, worldZ
    );

    float mountainNoise = terrainNoiseBatch2D(
        batch, TERRAIN_NOISE_MOUNTAINS, worldX, worldZ
    );

    float mountains = 1.0f - fabsf(mountainNoise);

    float landMask = terrainSmoothstep(
        -0.15f, 0.35f, continental
    );

    float detail = terrainNoiseBatch2D(
        batch, TERRAIN_NOISE_DETAIL, worldX, worldZ
    );

    float lakeNoise = terrainNoiseBatch2D(
        batch, TERRAIN_NOISE_LAKES, worldX, worldZ
    );

    float height =
        -1.0f +
        continental * 12.0f +
        hills * 5.0f +
        mountains * landMask * 24.0f +
        detail * 2.0f;

    if (landMask > 0.45f && lakeNoise > 0.35f) {
        float lakeMask = terrainSmoothstep(
            0.35f, 0.7f, lakeNoise
        );
        height -= lakeMask * 18.0f;
    }

    return (int64_t)floorf(height);
}

static TerrainHeightCacheEntry *terrainHeightCacheAcquire(
    TerrainWorkerContext *context,
    int64_t cornerX,
    int64_t cornerZ,
    bool *cacheHit
) {
    if (!context || !cacheHit)
        return NULL;

    TerrainHeightCache *cache = &context->heightCache;

    *cacheHit = false;

    /*
     * Look for an existing horizontal corner.
     */
    for (int i = 0; i < TERRAIN_HEIGHT_CACHE_ENTRIES; ++i) {
        TerrainHeightCacheEntry *entry =
            &cache->entries[i];

        if (
            entry->valid &&
            entry->cornerX == cornerX &&
            entry->cornerZ == cornerZ
        ) {
            entry->lastUse = ++cache->clock;
            *cacheHit = true;
            return entry;
        }
    }

    /*
     * Select an unused entry first, otherwise evict
     * the least recently used entry.
     */
    TerrainHeightCacheEntry *selected = NULL;

    for (int i = 0; i < TERRAIN_HEIGHT_CACHE_ENTRIES; ++i) {
        TerrainHeightCacheEntry *entry =
            &cache->entries[i];

        if (!entry->valid) {
            selected = entry;
            break;
        }

        if (
            !selected ||
            entry->lastUse < selected->lastUse
        ) {
            selected = entry;
        }
    }

    if (!selected)
        return NULL;

    selected->valid = false;
    selected->cornerX = cornerX;
    selected->cornerZ = cornerZ;
    selected->lastUse = ++cache->clock;

    return selected;
}

// --------------------------------------------------
// Procedural terrain block lookup
// --------------------------------------------------

static uint8_t getGeneratedTerrainBlock(
    void *generator,
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ,
    int64_t terrainHeight,
    const TerrainNoiseBatch *noiseBatch
) {
    uint8_t blockType;

    if (worldY > terrainHeight)
        return BLOCK_AIR;

    bool beach =
        terrainHeight <= TERRAIN_SEA_LEVEL + TERRAIN_BEACH_DEPTH;

    if (worldY == terrainHeight) {
        blockType = beach ? BLOCK_SAND : BLOCK_GRASS;
    }
    else if (
        beach &&
        worldY >= terrainHeight - TERRAIN_BEACH_DEPTH
    ) {
        blockType = BLOCK_SAND;
    }
    else if (worldY >= terrainHeight - TERRAIN_DIRT_DEPTH) {
        blockType = BLOCK_DIRT;
    }
    else {
        blockType = BLOCK_STONE;
    }

    int64_t depth = terrainHeight - worldY;
    bool isTopSoil = (blockType == BLOCK_DIRT || blockType == BLOCK_GRASS);

    if (blockType == BLOCK_STONE || isTopSoil) {
        if (depth >= CAVE_MINIMUM_DEPTH
            && isCave(generator, worldX, worldY, worldZ, noiseBatch, isTopSoil)) {
            return BLOCK_AIR;
        }
    }

    return blockType;
}

/*
 * Counts the six cardinal neighbours that provide actual
 * collision geometry.
 *
 * Water does not count as a covered face. Crossed geometry
 * likewise does not count as a solid neighbour.
 */
static int terrainCountCoveredFaces(
    const Block *blocks,
    int x,
    int y,
    int z
) {
    const Block neighbours[6] = {
        blocks[CORNER_BLOCK_INDEX(x - 1, y, z)],
        blocks[CORNER_BLOCK_INDEX(x + 1, y, z)],

        blocks[CORNER_BLOCK_INDEX(x, y - 1, z)],
        blocks[CORNER_BLOCK_INDEX(x, y + 1, z)],

        blocks[CORNER_BLOCK_INDEX(x, y, z - 1)],
        blocks[CORNER_BLOCK_INDEX(x, y, z + 1)]
    };

    int covered = 0;

    for (int i = 0; i < 6; ++i) {
        if (voxelBlockHasCollision(neighbours[i]))
            ++covered;
    }

    return covered;
}


/*
 * Returns true when at least four of the six cardinal faces
 * are covered by collidable blocks.
 */
static inline bool terrainHasFourCoveredFaces(
    const Block *blocks,
    int x,
    int y,
    int z,
    bool aboveSolid,
    bool belowSolid
) {
    int covered = (int)aboveSolid + (int)belowSolid;

    if (covered >= 4)
        return true;

    if (voxelBlockHasCollision(
        blocks[CORNER_BLOCK_INDEX(x - 1, y, z)]
    ) && ++covered >= 4)
        return true;

    if (voxelBlockHasCollision(
        blocks[CORNER_BLOCK_INDEX(x + 1, y, z)]
    ) && ++covered >= 4)
        return true;

    if (voxelBlockHasCollision(
        blocks[CORNER_BLOCK_INDEX(x, y, z - 1)]
    ) && ++covered >= 4)
        return true;

    if (voxelBlockHasCollision(
        blocks[CORNER_BLOCK_INDEX(x, y, z + 1)]
    ) && ++covered >= 4)
        return true;

    return false;
}

/*
 * Converts exposed terrain blocks into half-height slabs.
 */
static void terrainShapeExposedBlock(
    Block *blocks,
    int x,
    int y,
    int z
) {
    Block *block = &blocks[
        CORNER_BLOCK_INDEX(x, y, z)
    ];

    if (
        block->type == BLOCK_AIR ||
        block->type == BLOCK_CLOUD ||
        block->type == BLOCK_THICK_CLOUD ||
        block->type == BLOCK_WOOD
    ) {
        return;
    }

    if (!voxelBlockHasCollision(*block))
        return;

    const bool aboveSolid = voxelBlockHasCollision(
        blocks[CORNER_BLOCK_INDEX(x, y + 1, z)]
    );

    const bool belowSolid = voxelBlockHasCollision(
        blocks[CORNER_BLOCK_INDEX(x, y - 1, z)]
    );

    /*
     * A block enclosed vertically must remain a full cube.
     *
     * This is also the most important performance shortcut:
     * most blocks inside solid terrain can be rejected after
     * checking just two neighbors.
     */
    if (aboveSolid && belowSolid)
        return;

    if (terrainHasFourCoveredFaces(
        blocks,
        x,
        y,
        z,
        aboveSolid,
        belowSolid
    )) {
        return;
    }

    block->shape = BLOCK_SHAPE_SLAB;
    block->height = BLOCK_MAX_DIMENSION / 2;

    block->rotation = (
        block->rotation & BLOCK_ROT_YAW_MASK
    ) | (
        aboveSolid
            ? BLOCK_ROT_FLIP_Y_MASK
            : 0
    );
}


#define TERRAIN_MAX_DYNAMIC_POND_COLUMNS 24
#define TERRAIN_FLUID_CAPACITY_CACHE_SIZE 64

typedef struct {
    uint32_t key;
    uint16_t capacity;
    bool valid;
} TerrainFluidCapacityCacheEntry;

/*
 * Classify connected underwater terrain columns.
 *
 * Small, enclosed components remain simulated.
 * Large components, and components touching the padded
 * heightmap boundary, are static.
 *
 * The padded boundary is important: it prevents a lake
 * crossing a corner boundary from being misclassified
 * as a small pond.
 */
static void terrainClassifyWaterColumns(
    const int64_t *heights,
    bool *dynamicColumns
) {
    enum {
        GRID = TERRAIN_HEIGHT_CACHE_GRID_SIZE,
        PLANE = TERRAIN_HEIGHT_CACHE_GRID_PLANE
    };

    uint8_t visited[PLANE] = {0};
    int queue[PLANE];

    memset(dynamicColumns, 0, PLANE * sizeof(bool));

    static const int8_t directions[4][2] = {
        {-1,  0},
        { 1,  0},
        { 0, -1},
        { 0,  1}
    };

    for (int start = 0; start < PLANE; ++start) {
        if (visited[start])
            continue;

        if (heights[start] > TERRAIN_SEA_LEVEL) {
            visited[start] = 1;
            continue;
        }

        int head = 0;
        int tail = 0;

        bool touchesBoundary = false;

        queue[tail++] = start;
        visited[start] = 1;

        while (head < tail) {
            int index = queue[head++];

            int x = index % GRID;
            int z = index / GRID;

            if (
                x == 0 || x == GRID - 1 ||
                z == 0 || z == GRID - 1
            ) {
                touchesBoundary = true;
            }

            for (int d = 0; d < 4; ++d) {
                int nx = x + directions[d][0];
                int nz = z + directions[d][1];

                if (
                    nx < 0 || nx >= GRID ||
                    nz < 0 || nz >= GRID
                ) {
                    continue;
                }

                int neighbor = nz * GRID + nx;

                if (visited[neighbor])
                    continue;

                visited[neighbor] = 1;

                if (heights[neighbor] > TERRAIN_SEA_LEVEL)
                    continue;

                queue[tail++] = neighbor;
            }
        }

        /*
         * Only small components completely contained
         * inside the padded heightmap are simulated.
         */
        if (
            !touchesBoundary &&
            tail <= TERRAIN_MAX_DYNAMIC_POND_COLUMNS
        ) {
            for (int i = 0; i < tail; ++i)
                dynamicColumns[queue[i]] = true;
        }
    }
}

/*
 * Most generated water cells are air. Avoid invoking the
 * geometry-based capacity calculation for every one.
 *
 * The cache is local to a terrain-generation job, so it
 * needs no locking between terrain worker threads.
 */
static uint16_t terrainGetFluidCapacity(
    Block block,
    TerrainFluidCapacityCacheEntry *cache
) {
    if (
        block.type == BLOCK_AIR ||
        block.shape == BLOCK_SHAPE_CROSS
    ) {
        return FLUID_MAX_AMOUNT;
    }

    uint32_t key;
    SDL_memcpy(&key, &block, sizeof(key));

    size_t index =
        (key * UINT32_C(2654435761)) %
        TERRAIN_FLUID_CAPACITY_CACHE_SIZE;

    TerrainFluidCapacityCacheEntry *entry = &cache[index];

    if (entry->valid && entry->key == key)
        return entry->capacity;

    uint16_t capacity = voxelBlockFluidCapacity(block);

    entry->key = key;
    entry->capacity = capacity;
    entry->valid = true;

    return capacity;
}

// --------------------------------------------------
// Terrain block generation
// --------------------------------------------------

static uint64_t terrainHashCoordinates(
    int64_t x,
    int64_t z
) {
    uint64_t hash = terrainMix64(
        worldSeed ^
        terrainMix64((uint64_t)x) ^
        terrainMix64((uint64_t)z + UINT64_C(0x9e3779b97f4a7c15))
    );

    return hash;
}

static int terrainPositiveMod(int value, int divisor) {
    int result = value % divisor;
    return result < 0 ? result + divisor : result;
}

static bool generateTerrainBlocks(
    TerrainWorkerContext *context,
    Block *blocks,
    FluidCell *fluids,
    int64_t globalCornerX,
    int64_t globalCornerY,
    int64_t globalCornerZ,
    bool *outHasFluids
) {
    if (!context || !context->perlinNode || !blocks || !fluids)
        return false;

    if (outHasFluids)
        *outHasFluids = false;

    void *generator = context->perlinNode;

    bool hasBlocks = false;
    bool hasFluids = false;

    const int64_t baseWorldX =
        globalCornerX * CORNER_SIZE;

    const int64_t baseWorldY =
        globalCornerY * CORNER_SIZE;

    const int64_t baseWorldZ =
        globalCornerZ * CORNER_SIZE;

    TerrainNoiseBatch noiseBatch;

    if (!terrainNoiseBatchInit(
        &noiseBatch,
        generator,
        baseWorldX,
        baseWorldY,
        baseWorldZ
    )) {
        return false;
    }

    /*
     * Reuse both the heightmap and water-column classification
     * for every vertical corner sharing this horizontal coordinate.
     */
    bool heightCacheHit = false;

    TerrainHeightCacheEntry *heightEntry =
        terrainHeightCacheAcquire(
            context,
            globalCornerX,
            globalCornerZ,
            &heightCacheHit
        );

    if (!heightEntry) {
        terrainNoiseBatchDestroy(&noiseBatch);
        return false;
    }

    if (!heightCacheHit) {
        if (!terrainNoiseBatchGenerateHeight(&noiseBatch)) {
            terrainNoiseBatchDestroy(&noiseBatch);
            return false;
        }

        for (int z = -CORNER_PAD;
             z < CORNER_SIZE + CORNER_PAD;
             ++z) {
            for (int x = -CORNER_PAD;
                 x < CORNER_SIZE + CORNER_PAD;
                 ++x) {

                const size_t index =
                    (size_t)(z + CORNER_PAD) *
                    TERRAIN_NOISE_GRID_SIZE +
                    (size_t)(x + CORNER_PAD);

                heightEntry->heights[index] =
                    getTerrainHeightBatch(
                        &noiseBatch,
                        baseWorldX + x,
                        baseWorldZ + z
                    );

                getCloudTerrainHeightsBatch(
                    &noiseBatch,
                    baseWorldX + x,
                    baseWorldZ + z,
                    &heightEntry->cloudTopHeights[index],
                    &heightEntry->cloudBottomHeights[index]
                );

                
            }
        }

        /*
         * This flood fill depends only on the heightmap and sea
         * level, not on the vertical corner being generated.
         * Calculate it once and keep it with the cached heights.
         */
        terrainClassifyWaterColumns(
            heightEntry->heights,
            heightEntry->dynamicWaterColumns
        );

        heightEntry->valid = true;
    }

    const int64_t *heights = heightEntry->heights;
    const bool *dynamicWaterColumns = heightEntry->dynamicWaterColumns;

    /*
     * Find the highest surface in the padded heightmap.
     * Include the padded boundary so caves can cross corners.
     */
    int64_t maximumHeight = INT64_MIN;

    for (size_t i = 0; i < TERRAIN_HEIGHT_CACHE_GRID_PLANE; ++i) {
        if (heights[i] > maximumHeight)
            maximumHeight = heights[i];
    }

    /*
     * Generate cave noise only where terrain can exist.
     * Include maximumHeight so surface blocks can be removed.
     */
    const int64_t caveMinY =
        baseWorldY - CORNER_PAD;

    const int64_t caveGridMaxY =
        baseWorldY + CORNER_SIZE + CORNER_PAD - 1;

    const int64_t caveMaxY =
        maximumHeight < caveGridMaxY
            ? maximumHeight
            : caveGridMaxY;

    const bool hasCaveEligibleTerrain =
        caveMaxY >= caveMinY;

    if (hasCaveEligibleTerrain) {
        if (!terrainNoiseBatchGenerateCaves(
            &noiseBatch,
            caveMinY,
            caveMaxY
        )) {
            terrainNoiseBatchDestroy(&noiseBatch);
            return false;
        }
    }


    /*
     * Skylands have their own 3D density batch.
     * Only allocate it for corners intersecting the skylands layer.
     */
    
    SkylandsNoiseBatch *skylandsBatch = NULL;

    const int64_t cornerMinY =
        baseWorldY - CORNER_PAD;

    const int64_t cornerMaxY =
        baseWorldY + CORNER_SIZE + CORNER_PAD - 1;

    const bool skylandsActive =
        cornerMaxY >= SKYLANDS_TRANSITION_MIN_Y &&
        cornerMinY <= SKYLANDS_TRANSITION_MAX_Y;

    if (skylandsActive) {
        skylandsBatch = context->skylandsNoiseCache;

        if (!skylandsBatch) {
            skylandsBatch = SDL_calloc(
                1,
                sizeof(*skylandsBatch)
            );

            if (!skylandsBatch) {
                terrainNoiseBatchDestroy(&noiseBatch);
                return false;
            }

            context->skylandsNoiseCache = skylandsBatch;
        }

        if (!skylandsNoiseBatchPrepare(
            skylandsBatch,
            generator,
            baseWorldX,
            baseWorldY,
            baseWorldZ
        )) {
            terrainNoiseBatchDestroy(&noiseBatch);
            return false;
        }
    }


    /*
     * First pass: populate the entire padded block and fluid arrays.
     */
    for (int z = -CORNER_PAD;
         z < CORNER_SIZE + CORNER_PAD;
         ++z) {
        for (int y = -CORNER_PAD;
             y < CORNER_SIZE + CORNER_PAD;
             ++y) {
            for (int x = -CORNER_PAD;
                 x < CORNER_SIZE + CORNER_PAD;
                 ++x) {

                const int64_t worldX = baseWorldX + x;
                const int64_t worldY = baseWorldY + y;
                const int64_t worldZ = baseWorldZ + z;

                const size_t heightIndex =
                    (size_t)(z + CORNER_PAD) *
                    TERRAIN_NOISE_GRID_SIZE +
                    (size_t)(x + CORNER_PAD);

                const int64_t height =
                    heights[heightIndex];

                const int64_t cloudTop =
                    heightEntry->cloudTopHeights[heightIndex];

                const int64_t cloudBottom =
                    heightEntry->cloudBottomHeights[heightIndex];

                /*
                * Always generate the ordinary overworld first.
                *
                * Floating terrain must never influence overworld generation.
                */
                uint8_t blockType = getGeneratedTerrainBlock(
                    generator,
                    worldX,
                    worldY,
                    worldZ,
                    height,
                    hasCaveEligibleTerrain
                        ? &noiseBatch
                        : NULL
                );

                /*
                * Cloud cover and skylands.
                *
                * The two generators contribute to a shared density field.
                * Their union creates a continuous transition between
                * the cloud layer and the floating islands.
                */
                const float cloudCoreDensity =
                    cloudCoverTerrainDensity(
                        worldY,
                        cloudTop,
                        cloudBottom
                    );

                /*
                * Outside the transition region, retain the original
                * cloud-cover behavior.
                */
                if (!skylandsActive) {
                    if (
                        worldY >= cloudBottom &&
                        worldY <= cloudTop
                    ) {
                        blockType = BLOCK_THICK_CLOUD;
                    }
                }
                else {
                    const float cloudBridgeDensity =
                        cloudCoverBridgeDensity(
                            skylandsBatch,
                            worldX,
                            worldY,
                            worldZ,
                            cloudTop
                        );

                    /*
                    * First combine the solid cloud layer with its
                    * upward-extending cloud formations.
                    */
                    const float cloudDensity = terrainSmoothMax(
                        cloudCoreDensity,
                        cloudBridgeDensity,
                        SKYLANDS_CLOUD_BLEND_DISTANCE
                    );

                    /*
                    * Convert skylands density to approximately the
                    * same distance scale as the cloud density.
                    */
                    const float skylandsRawDensity =
                        skylandsDensityCached(
                            skylandsBatch,
                            worldX,
                            worldY,
                            worldZ
                        );

                    const float skylandsFieldDensity =
                        (
                            skylandsRawDensity -
                            SKYLANDS_DENSITY_THRESHOLD
                        ) * SKYLANDS_DENSITY_SCALE;

                    /*
                    * Smoothly merge the two terrain fields.
                    */
                    const float combinedDensity = terrainSmoothMax(
                        cloudDensity,
                        skylandsFieldDensity,
                        SKYLANDS_CLOUD_BLEND_DISTANCE
                    );

                    if (combinedDensity >= 0.0f) {
                        /*
                        * Preserve the original material identities
                        * wherever one of the two fields dominates.
                        */
                        if (skylandsFieldDensity > 0.0f) {
                            blockType = getSkylandsTerrainBlock(
                                skylandsBatch,
                                worldX,
                                worldY,
                                worldZ,
                                skylandsRawDensity
                            );
                        }
                        else if (
                            cloudCoreDensity > cloudBridgeDensity &&
                            cloudCoreDensity > 0.0f
                        ) {
                            blockType = BLOCK_THICK_CLOUD;
                        }
                        else {
                            blockType = BLOCK_CLOUD;
                        }
                    }
                }

                const size_t index = CORNER_INDEX(
                    x + CORNER_PAD,
                    y + CORNER_PAD,
                    z + CORNER_PAD
                );

                /* Store the final terrain block. */
                blocks[index] = voxelBlockCreate(
                    (BlockType)blockType
                );

                fluids[index] = (FluidCell){0};

                if (
                    x >= 0 && x < CORNER_SIZE &&
                    y >= 0 && y < CORNER_SIZE &&
                    z >= 0 && z < CORNER_SIZE
                ) {
                    if (blockType != BLOCK_AIR)
                        hasBlocks = true;
                }
            }
        }
    }

    /*
    * Skylands cloud formations.
    *
    * This pass only fills existing air voxels. It never replaces
    * terrain, cloud cover, or any other previously generated block.
    */
    if (skylandsActive) {
        for (
            int z = -CORNER_PAD;
            z < CORNER_SIZE + CORNER_PAD;
            ++z
        ) {
            for (
                int y = -CORNER_PAD;
                y < CORNER_SIZE + CORNER_PAD;
                ++y
            ) {
                const int64_t worldY = baseWorldY + y;

                if (
                    worldY < SKYLANDS_MIN_Y ||
                    worldY > SKYLANDS_MAX_Y
                ) {
                    continue;
                }

                for (
                    int x = -CORNER_PAD;
                    x < CORNER_SIZE + CORNER_PAD;
                    ++x
                ) {
                    const size_t index = CORNER_INDEX(
                        x + CORNER_PAD,
                        y + CORNER_PAD,
                        z + CORNER_PAD
                    );

                    if (blocks[index].type != BLOCK_AIR)
                        continue;

                    if (!skylandsShouldPlaceCloud(
                        skylandsBatch,
                        baseWorldX + x,
                        worldY,
                        baseWorldZ + z
                    )) {
                        continue;
                    }

                    blocks[index] = voxelBlockCreate(BLOCK_CLOUD);

                    if (
                        x >= 0 && x < CORNER_SIZE &&
                        y >= 0 && y < CORNER_SIZE &&
                        z >= 0 && z < CORNER_SIZE
                    ) {
                        hasBlocks = true;
                    }
                }
            }
        }
    }

    /*
    //TODO FIX LAKES
    if (skylandsActive) {
        for (int z = 0; z < CORNER_SIZE; ++z) {
            for (int x = 0; x < CORNER_SIZE; ++x) {
                const int64_t worldX = baseWorldX + x;
                const int64_t worldZ = baseWorldZ + z;

                const float lakeNoise = skylandsLakeNoiseGet(
                    skylandsBatch,
                    worldX,
                    worldZ
                );

                const float lakeStrength = terrainSmoothstep(
                    SKYLANDS_LAKE_THRESHOLD,
                    SKYLANDS_LAKE_FULL_THRESHOLD,
                    lakeNoise
                );

                if (lakeStrength <= 0.05f)
                    continue;


                int surfaceY = -1;

                for (
                    int y = CORNER_SIZE - 2;
                    y >= 1;
                    --y
                ) {
                    const int64_t worldY = baseWorldY + y;

                    if (
                        worldY < SKYLANDS_MIN_Y ||
                        worldY > SKYLANDS_MAX_Y
                    ) {
                        continue;
                    }

                    const size_t index = CORNER_INDEX(
                        x + CORNER_PAD,
                        y + CORNER_PAD,
                        z + CORNER_PAD
                    );

                    if (blocks[index].type != BLOCK_GRASS)
                        continue;

                    if (
                        skylandsDensity(
                            skylandsBatch,
                            worldX,
                            worldY + 1,
                            worldZ
                        ) >= SKYLANDS_DENSITY_THRESHOLD
                    ) {
                        continue;
                    }

                    surfaceY = y;
                    break;
                }

                if (surfaceY < 0)
                    continue;


                const int depth =
                    SKYLANDS_LAKE_MIN_DEPTH +
                    (int)(
                        lakeStrength *
                        (
                            SKYLANDS_LAKE_MAX_DEPTH -
                            SKYLANDS_LAKE_MIN_DEPTH
                        )
                    );

                const int floorY = surfaceY - depth;
                const int waterTopY = surfaceY - 1;


                if (floorY < 0)
                    continue;


                for (
                    int y = floorY + 1;
                    y <= surfaceY;
                    ++y
                ) {
                    const size_t index = CORNER_INDEX(
                        x + CORNER_PAD,
                        y + CORNER_PAD,
                        z + CORNER_PAD
                    );

                    blocks[index] = voxelBlockCreate(BLOCK_AIR);

                    if (y > waterTopY)
                        continue;

                    fluids[index] = (FluidCell) {
                        .amount = FLUID_MAX_AMOUNT,
                        .type = FLUID_WATER,
                        .flags = FLUID_FLAG_STATIC
                    };

                    hasFluids = true;
                }
            }
        }
    }*/

    /*
    * Living skylands trees.
    *
    * These are separate from the overworld dead trees.
    * Their positions are deterministic in world space.
    */
    if (skylandsActive) {
        for (int z = 0; z < CORNER_SIZE; ++z) {
            for (int x = 0; x < CORNER_SIZE; ++x) {
                const int64_t worldX = baseWorldX + x;
                const int64_t worldZ = baseWorldZ + z;

                /*
                * One candidate per world-space grid cell.
                */
                if (
                    (worldX % SKYLANDS_TREE_CELL_SIZE +
                        SKYLANDS_TREE_CELL_SIZE) %
                        SKYLANDS_TREE_CELL_SIZE !=
                        SKYLANDS_TREE_CELL_SIZE / 2 ||
                    (worldZ % SKYLANDS_TREE_CELL_SIZE +
                        SKYLANDS_TREE_CELL_SIZE) %
                        SKYLANDS_TREE_CELL_SIZE !=
                        SKYLANDS_TREE_CELL_SIZE / 2
                ) {
                    continue;
                }

                const uint64_t hash =
                    terrainHashCoordinates(worldX, worldZ);

                if (hash % 100 >= SKYLANDS_TREE_CHANCE)
                    continue;

                /*
                * Don't grow trees in lake regions.
                */
                const float lakeNoise = skylandsLakeNoiseGet(
                    skylandsBatch,
                    worldX,
                    worldZ
                );

                if (lakeNoise > SKYLANDS_LAKE_THRESHOLD)
                    continue;

                /*
                * Find the highest exposed grass surface.
                */
                int surfaceY = -1;

                for (
                    int y = CORNER_SIZE - 2;
                    y >= 1;
                    --y
                ) {
                    const int64_t worldY = baseWorldY + y;

                    if (
                        worldY < SKYLANDS_MIN_Y ||
                        worldY > SKYLANDS_MAX_Y
                    ) {
                        continue;
                    }

                    const size_t index = CORNER_INDEX(
                        x + CORNER_PAD,
                        y + CORNER_PAD,
                        z + CORNER_PAD
                    );

                    if (blocks[index].type != BLOCK_GRASS)
                        continue;

                    if (
                        skylandsDensityCached(
                            skylandsBatch,
                            worldX,
                            worldY + 1,
                            worldZ
                        )
                    ) {
                        continue;
                    }

                    surfaceY = y;
                    break;
                }

                if (surfaceY < 0)
                    continue;

                const int treeHeight =
                    SKYLANDS_TREE_MIN_HEIGHT +
                    (int)(
                        (hash >> 8) %
                        (
                            SKYLANDS_TREE_MAX_HEIGHT -
                            SKYLANDS_TREE_MIN_HEIGHT + 1
                        )
                    );

                const int treeTopY = surfaceY + treeHeight;

                /*
                * Keep the entire tree inside this vertical corner.
                * The canopy needs two additional blocks of headroom.
                */
                if (treeTopY + 2 >= CORNER_SIZE)
                    continue;

                /*
                * Trunk.
                */
                for (
                    int y = surfaceY + 1;
                    y <= treeTopY;
                    ++y
                ) {
                    const size_t index = CORNER_INDEX(
                        x + CORNER_PAD,
                        y + CORNER_PAD,
                        z + CORNER_PAD
                    );

                    if (blocks[index].type != BLOCK_AIR)
                        continue;

                    blocks[index] = voxelBlockCreate(BLOCK_WOOD);
                    hasBlocks = true;
                }

                /*
                * Rounded leaf canopy.
                *
                * The middle layers are wider, while the top
                * and bottom taper toward the center.
                */
                for (int dy = -2; dy <= 2; ++dy) {
                    const int radius = abs(dy) == 2 ? 1 : 2;

                    for (int dz = -radius; dz <= radius; ++dz) {
                        for (int dx = -radius; dx <= radius; ++dx) {
                            if (
                                dx * dx + dz * dz >
                                radius * radius + 1
                            ) {
                                continue;
                            }

                            const int tx = x + dx;
                            const int ty = treeTopY + dy;
                            const int tz = z + dz;

                            if (
                                tx < 0 || tx >= CORNER_SIZE ||
                                ty < 0 || ty >= CORNER_SIZE ||
                                tz < 0 || tz >= CORNER_SIZE
                            ) {
                                continue;
                            }

                            const size_t index = CORNER_INDEX(
                                tx + CORNER_PAD,
                                ty + CORNER_PAD,
                                tz + CORNER_PAD
                            );

                            /*
                            * Never replace terrain, clouds, or
                            * the tree's wooden trunk.
                            */
                            if (blocks[index].type != BLOCK_AIR)
                                continue;

                            blocks[index] = voxelBlockCreate(BLOCK_LEAVES);
                            hasBlocks = true;
                        }
                    }
                }
            }
        }
    }

    /*
    * Overworld dead-tree pass.
    */
    for (
        int z = -CORNER_PAD;
        z < CORNER_SIZE + CORNER_PAD;
        ++z
    ) {
        for (
            int x = -CORNER_PAD;
            x < CORNER_SIZE + CORNER_PAD;
            ++x
        ) {
            const int64_t worldX = baseWorldX + x;
            const int64_t worldZ = baseWorldZ + z;

            /*
            * One candidate per world-space grid cell.
            * The same anchor is evaluated by every relevant corner.
            */
            if (
                terrainPositiveMod(
                    (int)worldX,
                    SURFACE_TREE_CELL_SIZE
                ) != SURFACE_TREE_CELL_SIZE / 2 ||
                terrainPositiveMod(
                    (int)worldZ,
                    SURFACE_TREE_CELL_SIZE
                ) != SURFACE_TREE_CELL_SIZE / 2
            ) {
                continue;
            }

            const size_t heightIndex =
                (size_t)(z + CORNER_PAD) *
                TERRAIN_NOISE_GRID_SIZE +
                (size_t)(x + CORNER_PAD);

            const int64_t treeBase = heights[heightIndex];

            /*
            * No trees on beaches or underwater terrain.
            * The ordinary overworld surface uses grass above this limit.
            */
            if (
                treeBase <=
                TERRAIN_SEA_LEVEL + TERRAIN_BEACH_DEPTH
            ) {
                continue;
            }

            const uint64_t hash =
                terrainHashCoordinates(worldX, worldZ);

            if (hash % 100 >= SURFACE_DEAD_TREE_CHANCE)
                continue;

            const int treeHeight =
                SURFACE_DEAD_TREE_MIN_HEIGHT +
                (int)(
                    (hash >> 8) %
                    (
                        SURFACE_DEAD_TREE_MAX_HEIGHT -
                        SURFACE_DEAD_TREE_MIN_HEIGHT + 1
                    )
                );

            const int localBaseY =
                (int)(treeBase - baseWorldY);

            /*
            * Main trunk.
            */
            for (int ty = 1; ty <= treeHeight; ++ty) {
                const int localY = localBaseY + ty;

                if (
                    localY < -CORNER_PAD ||
                    localY >= CORNER_SIZE + CORNER_PAD
                ) {
                    continue;
                }

                const size_t index = CORNER_INDEX(
                    x + CORNER_PAD,
                    localY + CORNER_PAD,
                    z + CORNER_PAD
                );

                if (blocks[index].type != BLOCK_AIR)
                    continue;

                blocks[index] = voxelBlockCreate(BLOCK_WOOD);

                if (
                    x >= 0 && x < CORNER_SIZE &&
                    localY >= 0 && localY < CORNER_SIZE &&
                    z >= 0 && z < CORNER_SIZE
                ) {
                    hasBlocks = true;
                }
            }

            /*
            * Dead branches.
            *
            * Branches are deterministic, grow diagonally and
            * upward, and have no leaves or canopy.
            */
            const int branchCount =
                SURFACE_DEAD_TREE_MIN_BRANCHES +
                (int)(
                    (hash >> 16) %
                    (
                        SURFACE_DEAD_TREE_MAX_BRANCHES -
                        SURFACE_DEAD_TREE_MIN_BRANCHES + 1
                    )
                );

            static const int8_t branchDirections[8][2] = {
                { 1,  0},
                {-1,  0},
                { 0,  1},
                { 0, -1},
                { 1,  1},
                {-1,  1},
                { 1, -1},
                {-1, -1}
            };

            for (int branch = 0; branch < branchCount; ++branch) {
                const uint64_t branchHash =
                    terrainMix64(
                        hash + (uint64_t)branch
                    );

                const int direction =
                    (int)(branchHash % 8);

                const int dx =
                    branchDirections[direction][0];

                const int dz =
                    branchDirections[direction][1];

                const int branchLength =
                    SURFACE_DEAD_TREE_MIN_LENGTH +
                    (int)(
                        (branchHash >> 8) %
                        (
                            SURFACE_DEAD_TREE_MAX_LENGTH -
                            SURFACE_DEAD_TREE_MIN_LENGTH + 1
                        )
                    );

                /*
                * Branches originate at different heights.
                */
                const int branchStart =
                    2 + (int)(
                        (branchHash >> 16) %
                        (uint64_t)(treeHeight - 2)
                    );

                for (
                    int step = 1;
                    step <= branchLength;
                    ++step
                ) {
                    const int tx = x + dx * step;
                    const int tz = z + dz * step;

                    /*
                    * Each branch rises slightly toward its tip.
                    */
                    const int upward =
                        (int)((branchHash >> 32) & 1)
                            ? step / 2
                            : step / 3;

                    const int ty =
                        localBaseY + branchStart + upward;

                    if (
                        tx < -CORNER_PAD ||
                        tx >= CORNER_SIZE + CORNER_PAD ||
                        ty < -CORNER_PAD ||
                        ty >= CORNER_SIZE + CORNER_PAD ||
                        tz < -CORNER_PAD ||
                        tz >= CORNER_SIZE + CORNER_PAD
                    ) {
                        continue;
                    }

                    const size_t index = CORNER_INDEX(
                        tx + CORNER_PAD,
                        ty + CORNER_PAD,
                        tz + CORNER_PAD
                    );

                    if (blocks[index].type != BLOCK_AIR)
                        continue;

                    blocks[index] = voxelBlockCreate(BLOCK_WOOD);

                    if (
                        tx >= 0 && tx < CORNER_SIZE &&
                        ty >= 0 && ty < CORNER_SIZE &&
                        tz >= 0 && tz < CORNER_SIZE
                    ) {
                        hasBlocks = true;
                    }
                }
            }
        }
    }

    /*
     * Second pass: shape exposed interior blocks.
     */
    for (int z = 0; z < CORNER_SIZE; ++z) {
        for (int y = 0; y < CORNER_SIZE; ++y) {
            for (int x = 0; x < CORNER_SIZE; ++x) {
                terrainShapeExposedBlock(
                    blocks,
                    x,
                    y,
                    z
                );
            }
        }
    }

    /*
     * Third pass: populate water after terrain shaping.
     *
     * Large bodies are static. Only small enclosed bodies are
     * eligible for fluid simulation.
     */
    TerrainFluidCapacityCacheEntry fluidCapacityCache[
        TERRAIN_FLUID_CAPACITY_CACHE_SIZE
    ] = {0};

    for (int z = 0; z < CORNER_SIZE; ++z) {
        for (int y = 0; y < CORNER_SIZE; ++y) {
            const int64_t worldY = baseWorldY + y;

            if (worldY > TERRAIN_SEA_LEVEL)
                continue;

            for (int x = 0; x < CORNER_SIZE; ++x) {
                const size_t index = CORNER_INDEX(
                    x + CORNER_PAD,
                    y + CORNER_PAD,
                    z + CORNER_PAD
                );

                const size_t heightIndex =
                    (size_t)(z + CORNER_PAD) *
                    TERRAIN_NOISE_GRID_SIZE +
                    (size_t)(x + CORNER_PAD);

                const int64_t height = heights[heightIndex];

                /*
                 * Do not fill terrain below its surface.
                 * Surface slabs below sea level can still
                 * contain water in their available volume.
                 */
                if (worldY < height)
                    continue;

                const Block block = blocks[index];

                if (
                    block.shape == BLOCK_SHAPE_SLAB &&
                    worldY == height &&
                    height == TERRAIN_SEA_LEVEL
                ) {
                    continue;
                }

                const uint16_t capacity = terrainGetFluidCapacity(
                    block,
                    fluidCapacityCache
                );

                if (capacity == 0)
                    continue;

                const bool source =
                    worldY == TERRAIN_SEA_LEVEL;

                const uint16_t amount = source
                    ? capacity / 2
                    : capacity;

                if (amount == 0)
                    continue;

                const bool dynamic =
                    dynamicWaterColumns[heightIndex];

                fluids[index] = (FluidCell) {
                    .amount = amount,
                    .type = FLUID_WATER,
                    .flags =
                        (source ? FLUID_FLAG_SOURCE : 0) |
                        (dynamic ? 0 : FLUID_FLAG_STATIC)
                };

                hasFluids = true;
            }
        }
    }

    terrainNoiseBatchDestroy(&noiseBatch);

    if (outHasFluids)
        *outHasFluids = hasFluids;

    return hasBlocks || hasFluids;
}

// --------------------------------------------------
// Terrain worker thread
// --------------------------------------------------

static int SDLCALL terrainWorkerThread(void *userdata) {
    TerrainWorkerContext *context = userdata;
    TerrainWorkers *workers = context->workers;

    for (;;) {
        TerrainJob job;

        SDL_LockMutex(workers->mutex);

        while (
            workers->running &&
            workers->jobCount == 0
        ) {
            SDL_WaitCondition(
                workers->workCondition,
                workers->mutex
            );
        }

        if (!workers->running) {
            SDL_UnlockMutex(workers->mutex);
            break;
        }

        job = workers->jobs[workers->jobRead];

        workers->jobRead =
            (workers->jobRead + 1) %
            TERRAIN_JOB_QUEUE_CAPACITY;

        --workers->jobCount;

        SDL_UnlockMutex(workers->mutex);

        TerrainResult result = {0};

        result.coord = job.coord;

        result.blocks = SDL_calloc(
            CORNER_PADDED_VOLUME,
            sizeof(Block)
        );

        result.fluids = SDL_calloc(
            CORNER_PADDED_VOLUME,
            sizeof(FluidCell)
        );

        if (result.blocks && result.fluids) {
            result.hasBlocks = generateTerrainBlocks(
                context,
                result.blocks,
                result.fluids,
                job.coord.x,
                job.coord.y,
                job.coord.z,
                &result.hasFluids
            );

            if (result.hasBlocks) {
                bool blockMeshReady = voxelBuildMeshFromBlocks(
                    result.blocks,
                    &result.mesh,
                    true
                );

                bool fluidMeshReady = blockMeshReady &&
                    voxelBuildFluidMeshFromBlocksAndFluids(
                        result.blocks,
                        result.fluids,
                        &result.fluidMesh
                    );

                result.meshReady = blockMeshReady && fluidMeshReady;
            }
        }
        else {
            terrainFreeResult(&result);
        }

        SDL_LockMutex(workers->mutex);

        while (
            workers->running &&
            workers->resultCount >= TERRAIN_RESULT_QUEUE_CAPACITY
        ) {
            SDL_WaitCondition(
                workers->resultCondition,
                workers->mutex
            );
        }

        if (!workers->running) {
            SDL_UnlockMutex(workers->mutex);
            terrainFreeResult(&result);
            break;
        }

        workers->results[workers->resultWrite] = result;

        workers->resultWrite =
            (workers->resultWrite + 1) %
            TERRAIN_RESULT_QUEUE_CAPACITY;

        ++workers->resultCount;

        SDL_SignalCondition(workers->resultCondition);

        SDL_UnlockMutex(workers->mutex);
    }

    return 0;
}

// --------------------------------------------------
// Worker pool lifecycle
// --------------------------------------------------

static bool terrainWorkersInit(void) {
    if (terrainWorkers.initialized)
        return true;

    if (!terrainNoiseInitialized) {
        SDL_Log("Cannot start terrain workers without noise metadata.");
        return false;
    }

    SDL_memset(&terrainWorkers, 0, sizeof(terrainWorkers));

    terrainWorkers.mutex = SDL_CreateMutex();
    terrainWorkers.workCondition = SDL_CreateCondition();
    terrainWorkers.resultCondition = SDL_CreateCondition();

    if (
        !terrainWorkers.mutex ||
        !terrainWorkers.workCondition ||
        !terrainWorkers.resultCondition
    ) {
        SDL_Log(
            "Failed to create terrain worker synchronization: %s",
            SDL_GetError()
        );

        goto fail;
    }

    terrainWorkers.running = true;

    /*
     * Create one independent Perlin node per worker.
     * Each node is configured identically, but never shared.
     */
    for (int i = 0; i < TERRAIN_WORKER_COUNT; ++i) {
        TerrainWorkerContext *context =
            &terrainWorkers.contexts[i];

        context->workers = &terrainWorkers;
        context->index = i;
        context->perlinNode = terrainNoiseCreateWorkerNode();

        if (!context->perlinNode) {
            SDL_Log(
                "Failed to create Perlin node for terrain worker %d.",
                i
            );

            goto fail;
        }

        SDL_Log(
            "Created Perlin generator for terrain worker %d (SIMD feature set %u).",
            i,
            fnGetActiveFeatureSet(context->perlinNode)
        );
    }

    /*
     * All worker-owned resources are ready. Start the threads.
     */
    for (int i = 0; i < TERRAIN_WORKER_COUNT; ++i) {
        TerrainWorkerContext *context =
            &terrainWorkers.contexts[i];

        terrainWorkers.threads[i] = SDL_CreateThread(
            terrainWorkerThread,
            "Terrain Worker",
            context
        );

        if (!terrainWorkers.threads[i]) {
            SDL_Log(
                "Failed to create terrain worker %d: %s",
                i,
                SDL_GetError()
            );

            goto fail;
        }

        ++terrainWorkers.threadCount;
    }

    terrainWorkers.initialized = true;

    SDL_Log(
        "Terrain worker pool started with %d threads, each with its own Perlin generator.",
        terrainWorkers.threadCount
    );

    return true;

fail:
    terrainWorkers.running = false;

    if (terrainWorkers.workCondition)
        SDL_BroadcastCondition(terrainWorkers.workCondition);

    if (terrainWorkers.resultCondition)
        SDL_BroadcastCondition(terrainWorkers.resultCondition);

    for (int i = 0; i < terrainWorkers.threadCount; ++i) {
        if (terrainWorkers.threads[i]) {
            SDL_WaitThread(terrainWorkers.threads[i], NULL);
            terrainWorkers.threads[i] = NULL;
        }
    }

    for (int i = 0; i < TERRAIN_WORKER_COUNT; ++i) {
        terrainWorkerSkylandsCacheDestroy(
            &terrainWorkers.contexts[i]
        );

        if (terrainWorkers.contexts[i].perlinNode) {
            fnDeleteNodeRef(
                terrainWorkers.contexts[i].perlinNode
            );

            terrainWorkers.contexts[i].perlinNode = NULL;
        }
    }

    if (terrainWorkers.workCondition)
        SDL_DestroyCondition(terrainWorkers.workCondition);

    if (terrainWorkers.resultCondition)
        SDL_DestroyCondition(terrainWorkers.resultCondition);

    if (terrainWorkers.mutex)
        SDL_DestroyMutex(terrainWorkers.mutex);

    SDL_memset(&terrainWorkers, 0, sizeof(terrainWorkers));

    return false;
}

static void terrainWorkersShutdown(void) {
    if (
        !terrainWorkers.initialized &&
        terrainWorkers.threadCount == 0
    ) {
        return;
    }

    if (terrainWorkers.mutex) {
        SDL_LockMutex(terrainWorkers.mutex);

        terrainWorkers.running = false;

        if (terrainWorkers.workCondition)
            SDL_BroadcastCondition(terrainWorkers.workCondition);

        if (terrainWorkers.resultCondition)
            SDL_BroadcastCondition(terrainWorkers.resultCondition);

        SDL_UnlockMutex(terrainWorkers.mutex);
    }

    for (int i = 0; i < terrainWorkers.threadCount; ++i) {
        if (terrainWorkers.threads[i]) {
            SDL_WaitThread(
                terrainWorkers.threads[i],
                NULL
            );

            terrainWorkers.threads[i] = NULL;
        }
    }

    for (size_t i = 0; i < terrainWorkers.resultCount; ++i) {
        size_t index =
            (terrainWorkers.resultRead + i) %
            TERRAIN_RESULT_QUEUE_CAPACITY;

        terrainFreeResult(&terrainWorkers.results[index]);
    }

    /*
     * The workers are no longer running, so their generator
     * instances can now safely be released.
     */
    for (int i = 0; i < TERRAIN_WORKER_COUNT; ++i) {
        terrainWorkerSkylandsCacheDestroy(
            &terrainWorkers.contexts[i]
        );

        if (terrainWorkers.contexts[i].perlinNode) {
            fnDeleteNodeRef(
                terrainWorkers.contexts[i].perlinNode
            );

            terrainWorkers.contexts[i].perlinNode = NULL;
        }
    }

    if (terrainWorkers.workCondition)
        SDL_DestroyCondition(terrainWorkers.workCondition);

    if (terrainWorkers.resultCondition)
        SDL_DestroyCondition(terrainWorkers.resultCondition);

    if (terrainWorkers.mutex)
        SDL_DestroyMutex(terrainWorkers.mutex);

    SDL_memset(&terrainWorkers, 0, sizeof(terrainWorkers));
}

// --------------------------------------------------
// Terrain job queue
// --------------------------------------------------

static bool terrainQueueJob(TerrainCoord coord) {
    if (!terrainWorkers.initialized)
        return false;

    if (terrainCoordPending(coord))
        return true;

    if (
        terrainWorkers.pendingCount >=
        TERRAIN_PENDING_CAPACITY
    ) {
        return false;
    }

    SDL_LockMutex(terrainWorkers.mutex);

    if (
        !terrainWorkers.running ||
        terrainWorkers.jobCount >= TERRAIN_JOB_QUEUE_CAPACITY
    ) {
        SDL_UnlockMutex(terrainWorkers.mutex);
        return false;
    }

    terrainWorkers.jobs[terrainWorkers.jobWrite].coord = coord;

    terrainWorkers.jobWrite =
        (terrainWorkers.jobWrite + 1) %
        TERRAIN_JOB_QUEUE_CAPACITY;

    ++terrainWorkers.jobCount;

    terrainWorkers.pending[
        terrainWorkers.pendingCount++
    ] = coord;

    SDL_SignalCondition(terrainWorkers.workCondition);

    SDL_UnlockMutex(terrainWorkers.mutex);

    return true;
}

static void terrainCancelQueuedJobs(void) {
    if (!terrainWorkers.initialized)
        return;

    SDL_LockMutex(terrainWorkers.mutex);

    while (terrainWorkers.jobCount > 0) {
        TerrainJob *job =
            &terrainWorkers.jobs[terrainWorkers.jobRead];

        terrainRemovePending(job->coord);

        terrainWorkers.jobRead =
            (terrainWorkers.jobRead + 1) %
            TERRAIN_JOB_QUEUE_CAPACITY;

        --terrainWorkers.jobCount;
    }

    terrainWorkers.jobRead = 0;
    terrainWorkers.jobWrite = 0;

    SDL_UnlockMutex(terrainWorkers.mutex);

}

// --------------------------------------------------
// Corner creation
// --------------------------------------------------

static Corner *ensureCorner(
    int64_t globalCornerX,
    int64_t globalCornerY,
    int64_t globalCornerZ,
    bool *created
) {
    if (created)
        *created = false;

    int64_t districtX = floorDiv32(globalCornerX);
    int64_t districtY = floorDiv32(globalCornerY);
    int64_t districtZ = floorDiv32(globalCornerZ);

    uint8_t localX = positiveMod32(globalCornerX);
    uint8_t localY = positiveMod32(globalCornerY);
    uint8_t localZ = positiveMod32(globalCornerZ);

    District *district = voxelWorldFindDistrict(
        &theWorld,
        districtX,
        districtY,
        districtZ
    );

    if (!district) {
        if (!voxelWorldAddDistrict(
            &theWorld,
            districtX,
            districtY,
            districtZ
        )) {
            district = voxelWorldFindDistrict(
                &theWorld,
                districtX,
                districtY,
                districtZ
            );

            if (!district)
                return NULL;
        }
        else {
            district = voxelWorldFindDistrict(
                &theWorld,
                districtX,
                districtY,
                districtZ
            );
        }
    }

    if (!district)
        return NULL;

    Corner *corner = voxelDistrictFindCorner(
        district,
        localX,
        localY,
        localZ
    );

    if (!corner) {
        if (!voxelDistrictAddCorner(
            district,
            localX,
            localY,
            localZ
        )) {
            corner = voxelDistrictFindCorner(
                district,
                localX,
                localY,
                localZ
            );

            if (!corner)
                return NULL;
        }
        else {
            corner = voxelDistrictFindCorner(
                district,
                localX,
                localY,
                localZ
            );

            if (!corner)
                return NULL;

            if (created)
                *created = true;
        }
    }

    return corner;
}

// --------------------------------------------------
// Island hashing
// --------------------------------------------------

static uint64_t mixHash(uint64_t value) {
    value ^= value >> 30;
    value *= UINT64_C(0xbf58476d1ce4e5b9);
    value ^= value >> 27;
    value *= UINT64_C(0x94d049bb133111eb);
    value ^= value >> 31;

    return value;
}

static float randomSignedFloat(uint64_t *state) {
    *state = mixHash(
        *state + UINT64_C(0x9e3779b97f4a7c15)
    );

    float value = (float)(*state >> 40) / 16777215.0f;

    return value * 2.0f - 1.0f;
}

static uint64_t islandHash(
    int64_t x,
    int64_t y,
    int64_t z
) {
    uint64_t hx = mixHash(
        (uint64_t)x + UINT64_C(0x9e3779b97f4a7c15)
    );

    uint64_t hy = mixHash(
        (uint64_t)y + UINT64_C(0x6a09e667f3bcc909)
    );

    uint64_t hz = mixHash(
        (uint64_t)z + UINT64_C(0xbb67ae8584caa73b)
    );

    return mixHash(hx ^ hy ^ hz);
}

static bool islandAlreadyGenerated(
    int64_t x,
    int64_t y,
    int64_t z
) {
    if (!islandAssembliesInitialized)
        return false;

    IslandKey key = {
        .x = x,
        .y = y,
        .z = z
    };

    IslandAssemblyMap_iter it = IslandAssemblyMap_find(
        &islandAssemblies,
        key
    );

    return it.ref != NULL;
}

// --------------------------------------------------
// Terrain collision
// --------------------------------------------------

static bool rebuildTerrainCornerCollision(
    Corner *corner,
    int64_t globalCornerX,
    int64_t globalCornerY,
    int64_t globalCornerZ
) {
    if (!corner || !corner->collisionDirty)
        return true;

    b3Pos position = {
        (double)(globalCornerX * CORNER_SIZE),
        (double)(globalCornerY * CORNER_SIZE),
        (double)(globalCornerZ * CORNER_SIZE)
    };

    bool result = voxelRebuildCornerCollision(
        corner,
        position
    );

    if (!result) {
        SDL_Log(
            "Failed to rebuild terrain collision (%lld, %lld, %lld)",
            (long long)globalCornerX,
            (long long)globalCornerY,
            (long long)globalCornerZ
        );

        return false;
    }

    return true;
}

// --------------------------------------------------
// Terrain collision queue
// --------------------------------------------------

static TerrainCoord *terrainCollisionQueue = NULL;
static size_t terrainCollisionQueueRead = 0;
static size_t terrainCollisionQueueCount = 0;
static size_t terrainCollisionQueueCapacity = 0;

static bool terrainCollisionQueueFallback = false;


static bool queueTerrainCornerCollision(
    Corner *corner,
    int64_t x,
    int64_t y,
    int64_t z
) {
    if (!corner || !corner->collisionDirty)
        return true;

    if (corner->collisionQueued)
        return true;

    /*
     * If allocation previously failed, the fallback scan
     * will find this corner. No need to attempt another
     * allocation here.
     */
    if (terrainCollisionQueueFallback)
        return true;

    /*
     * Reset the queue when everything has been consumed.
     */
    if (terrainCollisionQueueRead == terrainCollisionQueueCount) {
        terrainCollisionQueueRead = 0;
        terrainCollisionQueueCount = 0;
    }

    /*
     * Compact consumed entries if the queue is full.
     */
    if (
        terrainCollisionQueueCount >= terrainCollisionQueueCapacity &&
        terrainCollisionQueueRead > 0
    ) {
        size_t remaining =
            terrainCollisionQueueCount - terrainCollisionQueueRead;

        SDL_memmove(
            terrainCollisionQueue,
            terrainCollisionQueue + terrainCollisionQueueRead,
            remaining * sizeof(TerrainCoord)
        );

        terrainCollisionQueueCount = remaining;
        terrainCollisionQueueRead = 0;
    }

    /*
     * Grow the queue if necessary.
     */
    if (terrainCollisionQueueCount >= terrainCollisionQueueCapacity) {
        size_t newCapacity =
            terrainCollisionQueueCapacity == 0
                ? 128
                : terrainCollisionQueueCapacity * 2;

        if (
            newCapacity < terrainCollisionQueueCapacity ||
            newCapacity > SIZE_MAX / sizeof(TerrainCoord)
        ) {
            terrainCollisionQueueFallback = true;
            return true;
        }

        TerrainCoord *newQueue = SDL_realloc(
            terrainCollisionQueue,
            newCapacity * sizeof(TerrainCoord)
        );

        if (!newQueue) {
            terrainCollisionQueueFallback = true;
            return true;
        }

        terrainCollisionQueue = newQueue;
        terrainCollisionQueueCapacity = newCapacity;
    }

    terrainCollisionQueue[terrainCollisionQueueCount++] = (TerrainCoord) {
        .x = x,
        .y = y,
        .z = z
    };

    corner->collisionQueued = true;

    return true;
}


static Corner *findTerrainCorner(TerrainCoord coord) {
    int64_t districtX = floorDiv32(coord.x);
    int64_t districtY = floorDiv32(coord.y);
    int64_t districtZ = floorDiv32(coord.z);

    District *district = voxelWorldFindDistrict(
        &theWorld,
        districtX,
        districtY,
        districtZ
    );

    if (!district)
        return NULL;

    return voxelDistrictFindCorner(
        district,
        positiveMod32(coord.x),
        positiveMod32(coord.y),
        positiveMod32(coord.z)
    );
}

static void rebuildAllDirtyTerrainMeshes(void) {
    bool failed = false;

    for (c_each(dit, DistrictMap, theWorld.districts)) {
        District *district = dit.ref->second;

        for (c_each(cit, CornerMap, district->corners)) {
            Corner *corner = cit.ref->second;

            corner->meshQueued = false;

            if (!corner->dirty)
                continue;

            if (!voxelRebuildCorner(corner)) {
                failed = true;
                continue;
            }

            corner->collisionDirty = true;

            int64_t globalX =
                district->x * DISTRICT_CORNER_COUNT + corner->x;

            int64_t globalY =
                district->y * DISTRICT_CORNER_COUNT + corner->y;

            int64_t globalZ =
                district->z * DISTRICT_CORNER_COUNT + corner->z;

            queueTerrainCornerCollision(
                corner,
                globalX,
                globalY,
                globalZ
            );
        }
    }

    terrainMeshQueueRead = 0;
    terrainMeshQueueCount = 0;
    terrainMeshQueueFallback = failed;
}

static void processTerrainMeshQueue(size_t maxSubmissions)
{
    if (!theWorldInitialized || !terrainMeshJobs.initialized)
        return;

    size_t submitted = 0;

    while (
        terrainMeshQueueRead < terrainMeshQueueCount &&
        submitted < maxSubmissions
    ) {
        /*
         * Promote an urgent corner ahead of background entries.
         * This scan is cheap because it only examines queued
         * coordinates, not every loaded corner in the world.
         */
        size_t priorityIndex = SIZE_MAX;

        for (
            size_t i = terrainMeshQueueRead;
            i < terrainMeshQueueCount;
            ++i
        ) {
            Corner *candidate =
                findTerrainCorner(terrainMeshQueue[i]);

            if (candidate && candidate->meshPriority) {
                priorityIndex = i;
                break;
            }
        }

        if (priorityIndex != SIZE_MAX &&
            priorityIndex != terrainMeshQueueRead) {
            TerrainCoord temp =
                terrainMeshQueue[terrainMeshQueueRead];

            terrainMeshQueue[terrainMeshQueueRead] =
                terrainMeshQueue[priorityIndex];

            terrainMeshQueue[priorityIndex] = temp;
        }

        TerrainCoord coord =
            terrainMeshQueue[terrainMeshQueueRead++];

        Corner *corner = findTerrainCorner(coord);

        if (!corner)
            continue;

        corner->meshQueued = false;

        if (!corner->dirty)
            continue;

        if (corner->meshInFlight)
            continue;

        bool highPriority = corner->meshPriority;

        bool success = terrainMeshJobsSubmit(
            &terrainMeshJobs,
            (TerrainMeshCoord) {
                .x = coord.x,
                .y = coord.y,
                .z = coord.z
            },
            corner->blockRevision,
            corner->fluidRevision,
            terrainWorldEpoch,
            corner->blocks,
            NULL,
            highPriority
        );

        if (!success) {
            queueTerrainCornerMesh(
                corner,
                coord.x,
                coord.y,
                coord.z
            );

            break;
        }

        corner->meshPriority = false;
        corner->meshInFlight = true;

        ++submitted;
    }

    if (terrainMeshQueueRead == terrainMeshQueueCount) {
        terrainMeshQueueRead = 0;
        terrainMeshQueueCount = 0;
    }
}

static void processTerrainMeshResults(double budgetMilliseconds)
{
    if (!terrainMeshJobs.initialized)
        return;

    const uint64_t start = SDL_GetPerformanceCounter();
    const double frequency =
        (double)SDL_GetPerformanceFrequency();

    TerrainMeshResult result;

    while (terrainMeshJobsPoll(&terrainMeshJobs, &result)) {
        if (result.worldEpoch != terrainWorldEpoch) {
            terrainMeshResultDestroy(&result);
            goto check_budget;
        }

        TerrainCoord coord = {
            .x = result.coord.x,
            .y = result.coord.y,
            .z = result.coord.z
        };

        Corner *corner = findTerrainCorner(coord);

        if (!corner) {
            terrainMeshResultDestroy(&result);
            goto check_budget;
        }

        /*
         * Collision results are applied independently from render
         * results. They must still match the current block revision.
         */
        if (result.collisionOnly) {
            if (
                result.revision != corner->blockRevision ||
                !corner->collisionDirty
            ) {
                terrainMeshResultDestroy(&result);
                goto check_budget;
            }

            if (!result.success) {
                terrainMeshResultDestroy(&result);

                /*
                 * Retry through the normal worker pipeline.
                 * This is an exceptional failure path.
                 */
                corner->dirty = true;

                queueTerrainCornerMesh(
                    corner,
                    coord.x,
                    coord.y,
                    coord.z
                );

                goto check_budget;
            }

            /*
             * Replace only the collision geometry. Keep the
             * opaque and translucent render meshes untouched.
             */
            primitiveDestroy(&corner->mesh.collision);

            corner->mesh.collision = result.mesh.collision;

            SDL_memset(
                &result.mesh.collision,
                0,
                sizeof(result.mesh.collision)
            );

            /*
             * Physics creation remains on the main thread.
             */
            queueTerrainCornerCollision(
                corner,
                coord.x,
                coord.y,
                coord.z
            );

            terrainMeshResultDestroy(&result);

            goto check_budget;
        }

        if (result.fluidOnly) {
            corner->fluidInFlight = false;

            bool needsResubmit = corner->fluidResubmit;
            corner->fluidResubmit = false;

            /*
            * Never upload a mesh built from an outdated snapshot.
            */
            if (
                needsResubmit ||
                result.revision != corner->blockRevision ||
                result.fluidRevision != corner->fluidRevision ||
                !corner->fluidDirty
            ) {
                terrainMeshResultDestroy(&result);

                if (corner->fluidDirty) {
                    queueTerrainCornerFluidMesh(
                        corner,
                        coord.x,
                        coord.y,
                        coord.z
                    );
                }

                goto check_budget;
            }

            /*
            * Worker-side mesh generation failed.
            * Retry using the latest fluid state.
            */
            if (!result.success) {
                terrainMeshResultDestroy(&result);

                queueTerrainCornerFluidMesh(
                    corner,
                    coord.x,
                    coord.y,
                    coord.z
                );

                goto check_budget;
            }

            GPUMesh generatedFluidGPU = {0};

            generatedFluidGPU.vertexBuffer.idx = UINT16_MAX;
            generatedFluidGPU.indexBuffer.idx = UINT16_MAX;

            /*
            * Upload the replacement mesh before destroying the
            * currently visible one.
            */
            if (
                result.mesh.translucent.indexCount > 0 &&
                !rendererUploadMesh(
                    &generatedFluidGPU,
                    &result.mesh.translucent
                )
            ) {
                terrainMeshResultDestroy(&result);

                queueTerrainCornerFluidMesh(
                    corner,
                    coord.x,
                    coord.y,
                    coord.z
                );

                goto check_budget;
            }

            rendererDestroyMesh(&corner->fluidGpuMesh);

            corner->fluidGpuMesh = generatedFluidGPU;
            corner->fluidMeshRevision = result.fluidRevision;
            corner->fluidDirty = false;

            terrainMeshResultDestroy(&result);

            goto check_budget;
        }

        /*
         * From here onward, this is a render result.
         */
        corner->meshInFlight = false;

        if (
            result.revision != corner->blockRevision ||
            !corner->dirty
        ) {
            terrainMeshResultDestroy(&result);

            if (corner->dirty) {
                queueTerrainCornerMesh(
                    corner,
                    coord.x,
                    coord.y,
                    coord.z
                );
            }

            goto check_budget;
        }

        if (!result.success) {
            terrainMeshResultDestroy(&result);

            queueTerrainCornerMesh(
                corner,
                coord.x,
                coord.y,
                coord.z
            );

            goto check_budget;
        }

        /*
         * GPU uploads remain main-thread-only.
         * Upload both replacement batches before destroying
         * the currently visible meshes.
         */
        GPUMesh generatedOpaqueGPU = {0};
        GPUMesh generatedTranslucentGPU = {0};

        if (!uploadVoxelMesh(
            &result.mesh,
            &generatedOpaqueGPU,
            &generatedTranslucentGPU
        )) {
            terrainMeshResultDestroy(&result);

            queueTerrainCornerMesh(
                corner,
                coord.x,
                coord.y,
                coord.z
            );

            goto check_budget;
        }

        rendererDestroyMesh(&corner->opaqueGpuMesh);
        rendererDestroyMesh(&corner->translucentGpuMesh);

        primitiveDestroy(&corner->mesh.opaque);
        primitiveDestroy(&corner->mesh.translucent);

        corner->opaqueGpuMesh = generatedOpaqueGPU;
        corner->translucentGpuMesh = generatedTranslucentGPU;

        corner->mesh.opaque = result.mesh.opaque;
        corner->mesh.translucent = result.mesh.translucent;

        SDL_memset(&result.mesh.opaque, 0, sizeof(result.mesh.opaque));
        SDL_memset(&result.mesh.translucent, 0, sizeof(result.mesh.translucent));

        corner->meshRevision = result.revision;
        corner->dirty = false;

        terrainMeshResultDestroy(&result);

check_budget:
        if (
            ((double)(SDL_GetPerformanceCounter() - start) *
             1000.0 / frequency) >= budgetMilliseconds
        ) {
            break;
        }
    }
}

static void terrainMeshQueueShutdown(void) {
    SDL_free(terrainMeshQueue);

    terrainMeshQueue = NULL;
    terrainMeshQueueRead = 0;
    terrainMeshQueueCount = 0;
    terrainMeshQueueCapacity = 0;
    terrainMeshQueueFallback = false;

    SDL_free(terrainFluidMeshQueue);

    terrainFluidMeshQueue = NULL;
    terrainFluidMeshQueueRead = 0;
    terrainFluidMeshQueueCount = 0;
    terrainFluidMeshQueueCapacity = 0;
    terrainFluidMeshQueueFallback = false;
}


/*
 * Emergency path used only if queue allocation fails.
 *
 * It scans all loaded corners, rebuilding dirty collision
 * meshes and clearing their queued flags. This is deliberately
 * a recovery path, not the normal per-frame path.
 */
static void rebuildAllDirtyTerrainCollisions(void) {
    bool failed = false;

    for (c_each(dit, DistrictMap, theWorld.districts)) {
        District *district = dit.ref->second;

        for (c_each(cit, CornerMap, district->corners)) {
            Corner *corner = cit.ref->second;

            corner->collisionQueued = false;

            if (!corner->collisionDirty)
                continue;

            int64_t globalX =
                district->x * DISTRICT_CORNER_COUNT + corner->x;

            int64_t globalY =
                district->y * DISTRICT_CORNER_COUNT + corner->y;

            int64_t globalZ =
                district->z * DISTRICT_CORNER_COUNT + corner->z;

            if (!rebuildTerrainCornerCollision(
                corner,
                globalX,
                globalY,
                globalZ
            )) {
                failed = true;
            }
        }
    }

    terrainCollisionQueueRead = 0;
    terrainCollisionQueueCount = 0;

    /*
     * Keep fallback enabled if any rebuild failed.
     * The next processing pass will retry dirty corners.
     */
    terrainCollisionQueueFallback = failed;
}


static void processTerrainCollisionQueue(size_t maxRebuilds) {
    if (!theWorldInitialized)
        return;

    if (terrainCollisionQueueFallback) {
        rebuildAllDirtyTerrainCollisions();
        return;
    }

    const size_t queueEnd = terrainCollisionQueueCount;
    size_t rebuilt = 0;

    while (
        terrainCollisionQueueRead < queueEnd &&
        rebuilt < maxRebuilds
    ) {
        TerrainCoord coord =
            terrainCollisionQueue[terrainCollisionQueueRead++];

        Corner *corner = findTerrainCorner(coord);

        if (!corner)
            continue;

        corner->collisionQueued = false;

        if (!corner->collisionDirty)
            continue;

        ++rebuilt;

        if (!rebuildTerrainCornerCollision(
            corner,
            coord.x,
            coord.y,
            coord.z
        )) {
            continue;
        }
    }

    if (terrainCollisionQueueRead == terrainCollisionQueueCount) {
        terrainCollisionQueueRead = 0;
        terrainCollisionQueueCount = 0;
    }
}

static void terrainCollisionQueueShutdown(void) {
    SDL_free(terrainCollisionQueue);

    terrainCollisionQueue = NULL;
    terrainCollisionQueueRead = 0;
    terrainCollisionQueueCount = 0;
    terrainCollisionQueueCapacity = 0;
    terrainCollisionQueueFallback = false;
}

// --------------------------------------------------
// Terrain result application
// --------------------------------------------------

static bool terrainCoordInsideStreamingRange(
    TerrainCoord coord,
    int64_t centerX,
    int64_t centerY,
    int64_t centerZ
) {
    return
        coord.x >= centerX - TERRAIN_RENDER_DISTANCE &&
        coord.x <= centerX + TERRAIN_RENDER_DISTANCE &&
        coord.y >= centerY - TERRAIN_VERTICAL_RENDER_DISTANCE &&
        coord.y <= centerY + TERRAIN_VERTICAL_RENDER_DISTANCE &&
        coord.z >= centerZ - TERRAIN_RENDER_DISTANCE &&
        coord.z <= centerZ + TERRAIN_RENDER_DISTANCE;
}

static void refreshTerrainCornerNeighborhood(
    int64_t globalCornerX,
    int64_t globalCornerY,
    int64_t globalCornerZ
);

static void applyTerrainResult(TerrainResult *result)
{
    if (!result || (!result->blocks && !result->fluids))
        return;

    bool created = false;

    Corner *corner = ensureCorner(
        result->coord.x,
        result->coord.y,
        result->coord.z,
        &created
    );

    if (!corner) {
        SDL_Log(
            "Failed to create terrain corner (%lld, %lld, %lld)",
            (long long)result->coord.x,
            (long long)result->coord.y,
            (long long)result->coord.z
        );

        return;
    }

    if (!created && (corner->hasBlocks || corner->hasFluids))
        return;

    SDL_free(corner->blocks);
    SDL_free(corner->fluids);

    corner->blocks = NULL;
    corner->fluids = NULL;

    if (result->hasBlocks) {
        corner->blocks = result->blocks;
        result->blocks = NULL;
    }

    if (result->hasFluids) {
        corner->fluids = result->fluids;
        result->fluids = NULL;
    }

    corner->hasBlocks = result->hasBlocks;
    corner->hasFluids = result->hasFluids;

    ++corner->blockRevision;
    ++corner->fluidRevision;

    corner->fluidDirty = result->hasFluids;
    corner->collisionDirty = true;

    if (result->hasFluids) {
        fluidSimulationActivateCorner(
            corner,
            result->coord.x,
            result->coord.y,
            result->coord.z
        );
    }

    if (result->meshReady) {
        GPUMesh generatedOpaqueGPU = {0};
        GPUMesh generatedTranslucentGPU = {0};

        bool uploaded = uploadVoxelMesh(
            &result->mesh,
            &generatedOpaqueGPU,
            &generatedTranslucentGPU
        );

        GPUMesh generatedFluidGPU = {0};

        generatedFluidGPU.vertexBuffer.idx = UINT16_MAX;
        generatedFluidGPU.indexBuffer.idx = UINT16_MAX;

        if (
            uploaded &&
            result->fluidMesh.translucent.indexCount > 0
        ) {
            uploaded = rendererUploadMesh(
                &generatedFluidGPU,
                &result->fluidMesh.translucent
            );
        }

        if (uploaded) {
            rendererDestroyMesh(&corner->fluidGpuMesh);
            corner->fluidGpuMesh = generatedFluidGPU;

            corner->fluidMeshRevision = corner->fluidRevision;
            corner->fluidDirty = false;
            rendererDestroyMesh(&corner->opaqueGpuMesh);
            rendererDestroyMesh(&corner->translucentGpuMesh);

            voxelMeshDestroy(&corner->mesh);

            corner->mesh = result->mesh;

            /*
             * The GPU now owns the render geometry.
             * Keep the collision mesh on the CPU.
             */
            primitiveDestroy(&corner->mesh.opaque);
            primitiveDestroy(&corner->mesh.translucent);

            SDL_memset(&result->mesh, 0, sizeof(result->mesh));

            corner->opaqueGpuMesh = generatedOpaqueGPU;
            corner->translucentGpuMesh = generatedTranslucentGPU;

            corner->meshRevision = corner->blockRevision;
            corner->dirty = false;
            corner->fluidDirty = false;
        }
        else {
            rendererDestroyMesh(&generatedOpaqueGPU);
            rendererDestroyMesh(&generatedTranslucentGPU);

            corner->dirty = true;
            corner->fluidDirty = true;

            queueTerrainCornerMesh(
                corner,
                result->coord.x,
                result->coord.y,
                result->coord.z
            );

            queueTerrainCornerFluidMesh(
                corner,
                result->coord.x,
                result->coord.y,
                result->coord.z
            );
        }
    }
    else {
        corner->dirty = true;

        queueTerrainCornerMesh(
            corner,
            result->coord.x,
            result->coord.y,
            result->coord.z
        );
    }

    refreshTerrainCornerNeighborhood(
        result->coord.x,
        result->coord.y,
        result->coord.z
    );
}

static void processTerrainResults(
    int64_t centerX,
    int64_t centerY,
    int64_t centerZ
) {
    if (!terrainWorkers.initialized)
        return;

    for (int i = 0; i < TERRAIN_RESULTS_PER_FRAME; ++i) {
        TerrainResult result = {0};

        SDL_LockMutex(terrainWorkers.mutex);

        if (terrainWorkers.resultCount == 0) {
            SDL_UnlockMutex(terrainWorkers.mutex);
            break;
        }

        result = terrainWorkers.results[
            terrainWorkers.resultRead
        ];

        SDL_memset(
            &terrainWorkers.results[terrainWorkers.resultRead],
            0,
            sizeof(TerrainResult)
        );

        terrainWorkers.resultRead =
            (terrainWorkers.resultRead + 1) %
            TERRAIN_RESULT_QUEUE_CAPACITY;

        --terrainWorkers.resultCount;

        SDL_SignalCondition(terrainWorkers.resultCondition);

        SDL_UnlockMutex(terrainWorkers.mutex);

        terrainRemovePending(result.coord);

        if (terrainCoordInsideStreamingRange(
            result.coord,
            centerX,
            centerY,
            centerZ
        )) {
            applyTerrainResult(&result);
        }

        terrainFreeResult(&result);
    }
}

// --------------------------------------------------
// Terrain scheduling
// --------------------------------------------------

typedef struct {
    TerrainCoord coord;
    float priority;
} TerrainCandidate;

static bool terrainCornerAlreadyGenerated(TerrainCoord coord) {
    int64_t districtX = floorDiv32(coord.x);
    int64_t districtY = floorDiv32(coord.y);
    int64_t districtZ = floorDiv32(coord.z);

    District *district = voxelWorldFindDistrict(
        &theWorld,
        districtX,
        districtY,
        districtZ
    );

    if (!district)
        return false;

    Corner *corner = voxelDistrictFindCorner(
        district,
        positiveMod32(coord.x),
        positiveMod32(coord.y),
        positiveMod32(coord.z)
    );
    return corner;
}

static void terrainInsertCandidate(
    TerrainCandidate *candidates,
    size_t *candidateCount,
    size_t capacity,
    TerrainCandidate candidate
) {
    size_t insertAt = *candidateCount;

    if (insertAt == capacity) {
        if (candidate.priority >= candidates[capacity - 1].priority)
            return;

        insertAt = capacity - 1;
    }
    else {
        ++(*candidateCount);
    }

    while (
        insertAt > 0 &&
        candidates[insertAt - 1].priority > candidate.priority
    ) {
        candidates[insertAt] = candidates[insertAt - 1];
        --insertAt;
    }

    candidates[insertAt] = candidate;
}

/*
 * Select the best jobs from the whole streaming cube each frame.
 * Distance keeps generation expanding out from the player, while
 * the camera-forward term moves visible chunks to the front of the
 * queue. The worker queue remains FIFO, so the selected order is
 * the execution priority.
 */
static void queueTerrainAroundCamera(
    int64_t centerX,
    int64_t centerY,
    int64_t centerZ
) {
    if (!terrainWorkers.initialized)
        return;

    /*
     * Keep only a small look-ahead window outstanding. This avoids
     * flooding the FIFO with stale chunks while the player turns or
     * moves, and bounds the pending-coordinate lookup cost.
     */
    const size_t pendingLimit =
        (size_t)(TERRAIN_WORKER_COUNT * 2);

    if (terrainWorkers.pendingCount >= pendingLimit)
        return;

    size_t queueBudget = pendingLimit - terrainWorkers.pendingCount;

    if (queueBudget > TERRAIN_QUEUE_PER_FRAME)
        queueBudget = TERRAIN_QUEUE_PER_FRAME;

    TerrainCandidate candidates[TERRAIN_QUEUE_PER_FRAME];
    size_t candidateCount = 0;

    vec3 forward = {
        camera.direction[0],
        camera.direction[1],
        camera.direction[2]
    };

    if (glm_vec3_norm(forward) > 0.0001f)
        glm_vec3_normalize(forward);
    else
        glm_vec3_copy((vec3){ 0.0f, 0.0f, -1.0f }, forward);

    for (
        int64_t x = centerX - TERRAIN_RENDER_DISTANCE;
        x <= centerX + TERRAIN_RENDER_DISTANCE;
        ++x
    ) {
        for (
            int64_t y = centerY - TERRAIN_VERTICAL_RENDER_DISTANCE;
            y <= centerY + TERRAIN_VERTICAL_RENDER_DISTANCE;
            ++y
        ) {
            for (
                int64_t z = centerZ - TERRAIN_RENDER_DISTANCE;
                z <= centerZ + TERRAIN_RENDER_DISTANCE;
                ++z
            ) {
                TerrainCoord coord = { x, y, z };

                if (
                    terrainCoordPending(coord) ||
                    terrainCornerAlreadyGenerated(coord)
                ) {
                    continue;
                }

                float dx = (float)(
                    x * CORNER_SIZE + CORNER_SIZE * 0.5 -
                    camera.position[0]
                );

                float dy = (float)(
                    y * CORNER_SIZE + CORNER_SIZE * 0.5 -
                    camera.position[1]
                );

                float dz = (float)(
                    z * CORNER_SIZE + CORNER_SIZE * 0.5 -
                    camera.position[2]
                );

                float distanceSquared =
                    dx * dx + dy * dy + dz * dz;

                float inverseDistance =
                    distanceSquared > 0.0001f
                        ? 1.0f / sqrtf(distanceSquared)
                        : 0.0f;

                float forwardDot =
                    (dx * forward[0] +
                     dy * forward[1] +
                     dz * forward[2]) * inverseDistance;

                /*
                 * Distance is the dominant term. Looking directly
                 * at a chunk gives it a meaningful priority boost;
                 * chunks behind the camera are correspondingly
                 * delayed, not permanently excluded.
                 */
                float priority =
                    distanceSquared /
                        ((float)CORNER_SIZE * (float)CORNER_SIZE) -
                    forwardDot * 4.0f;

                terrainInsertCandidate(
                    candidates,
                    &candidateCount,
                    queueBudget,
                    (TerrainCandidate) {
                        .coord = coord,
                        .priority = priority
                    }
                );
            }
        }
    }

    for (size_t i = 0; i < candidateCount; ++i) {
        if (!terrainQueueJob(candidates[i].coord))
            break;
    }
}

// --------------------------------------------------
// Floating island assembly generation
// --------------------------------------------------

static void generateFloatingIsland(
    int64_t cornerX,
    int64_t cornerY,
    int64_t cornerZ,
    uint64_t *outAssemblyId
) {
    if (outAssemblyId)
        *outAssemblyId = 0;

    VoxelAssembly *assembly =
        voxelWorldCreateAssembly(&theWorld);

    if (!assembly) {
        SDL_Log("Failed to create floating island assembly.");
        return;
    }

    assembly->position = (b3Pos) {
        (double)(cornerX * CORNER_SIZE),
        (double)(cornerY * CORNER_SIZE),
        (double)(cornerZ * CORNER_SIZE)
    };

    Block *blocks = SDL_calloc(
        CORNER_PADDED_VOLUME,
        sizeof(Block)
    );

    if (!blocks)
        goto fail;

    const float centerX = 16.0f;
    const float centerY = 16.0f;
    const float centerZ = 16.0f;

    const float radiusX = 10.0f;
    const float radiusY = 5.0f;
    const float radiusZ = 10.0f;

    /*
     * First pass: generate the island's materials.
     */
    for (int z = 0; z < CORNER_SIZE; ++z) {
        for (int x = 0; x < CORNER_SIZE; ++x) {
            float dx = (x - centerX) / radiusX;
            float dz = (z - centerZ) / radiusZ;

            float remaining = 1.0f - dx * dx - dz * dz;

            if (remaining <= 0.0f)
                continue;

            float halfHeight = radiusY * sqrtf(remaining);

            int bottom = (int)ceilf(centerY - halfHeight);
            int top = (int)floorf(centerY + halfHeight);

            for (int y = bottom; y <= top; ++y) {
                BlockType blockType;

                if (y == top)
                    blockType = BLOCK_GRASS;
                else if (y >= top - TERRAIN_DIRT_DEPTH)
                    blockType = BLOCK_DIRT;
                else
                    blockType = BLOCK_STONE;

                blocks[CORNER_BLOCK_INDEX(x, y, z)] =
                    voxelBlockCreate(blockType);
            }

            int cloudY = bottom - 1;

            if (cloudY >= 0 && cloudY < CORNER_SIZE) {
                blocks[CORNER_BLOCK_INDEX(x, cloudY, z)] =
                    voxelBlockCreate(BLOCK_CLOUD);
            }
        }
    }

    /*
     * Second pass: shape exposed island blocks.
     */
    for (int z = 0; z < CORNER_SIZE; ++z) {
        for (int y = 0; y < CORNER_SIZE; ++y) {
            for (int x = 0; x < CORNER_SIZE; ++x) {
                terrainShapeExposedBlock(
                    blocks,
                    x,
                    y,
                    z
                );
            }
        }
    }

    /*
     * Third pass: transfer the finished blocks into the assembly.
     */
    for (int z = 0; z < CORNER_SIZE; ++z) {
        for (int y = 0; y < CORNER_SIZE; ++y) {
            for (int x = 0; x < CORNER_SIZE; ++x) {
                Block block = blocks[
                    CORNER_BLOCK_INDEX(x, y, z)
                ];

                if (block.type == BLOCK_AIR)
                    continue;

                if (!voxelAssemblySetBlockShape(
                    assembly,
                    x,
                    y,
                    z,
                    block
                )) {
                    SDL_free(blocks);
                    goto fail;
                }
            }
        }
    }

    SDL_free(blocks);

    IslandKey key = {
        .x = cornerX,
        .y = cornerY,
        .z = cornerZ
    };

    IslandAssemblyMap_insert(
        &islandAssemblies,
        key,
        assembly->id
    );

    if (outAssemblyId)
        *outAssemblyId = assembly->id;

    return;

fail:
    SDL_Log(
        "Failed to populate floating island at (%lld, %lld, %lld)",
        (long long)cornerX,
        (long long)cornerY,
        (long long)cornerZ
    );

    voxelWorldRemoveAssembly(
        &theWorld,
        assembly->id
    );
}

// --------------------------------------------------
// Unloading
// --------------------------------------------------

static void unloadDistantIslandAssemblies(
    int64_t centerX,
    int64_t centerY,
    int64_t centerZ
) {
    const int64_t minX = centerX - TERRAIN_RENDER_DISTANCE;
    const int64_t maxX = centerX + TERRAIN_RENDER_DISTANCE;

    const int64_t minY =
        centerY - TERRAIN_VERTICAL_RENDER_DISTANCE;
    const int64_t maxY =
        centerY + TERRAIN_VERTICAL_RENDER_DISTANCE;

    const int64_t minZ = centerZ - TERRAIN_RENDER_DISTANCE;
    const int64_t maxZ = centerZ + TERRAIN_RENDER_DISTANCE;

    IslandAssemblyMap_iter it =
        IslandAssemblyMap_begin(&islandAssemblies);

    while (it.ref) {
        IslandKey key = it.ref->first;
        uint64_t assemblyId = it.ref->second;

        bool outside =
            key.x < minX || key.x > maxX ||
            key.y < minY || key.y > maxY ||
            key.z < minZ || key.z > maxZ;

        IslandAssemblyMap_iter next = it;
        IslandAssemblyMap_next(&next);

        if (outside) {
            voxelWorldRemoveAssembly(
                &theWorld,
                assemblyId
            );

            IslandAssemblyMap_erase(
                &islandAssemblies,
                key
            );
        }

        it = next;
    }
}

static void unloadDistantTerrainCorners(
    int64_t centerX,
    int64_t centerY,
    int64_t centerZ
) {
    const int64_t minX = centerX - TERRAIN_RENDER_DISTANCE;
    const int64_t maxX = centerX + TERRAIN_RENDER_DISTANCE;

    const int64_t minY =
        centerY - TERRAIN_VERTICAL_RENDER_DISTANCE;
    const int64_t maxY =
        centerY + TERRAIN_VERTICAL_RENDER_DISTANCE;

    const int64_t minZ = centerZ - TERRAIN_RENDER_DISTANCE;
    const int64_t maxZ = centerZ + TERRAIN_RENDER_DISTANCE;

    DistrictMap_iter dit = DistrictMap_begin(&theWorld.districts);

    while (dit.ref) {
        District *district = dit.ref->second;

        CornerMap_iter cit = CornerMap_begin(&district->corners);

        while (cit.ref) {
            Corner *corner = cit.ref->second;

            int64_t globalX =
                district->x * DISTRICT_CORNER_COUNT + corner->x;

            int64_t globalY =
                district->y * DISTRICT_CORNER_COUNT + corner->y;

            int64_t globalZ =
                district->z * DISTRICT_CORNER_COUNT + corner->z;

            bool outside =
                globalX < minX || globalX > maxX ||
                globalY < minY || globalY > maxY ||
                globalZ < minZ || globalZ > maxZ;

            CornerMap_iter next = cit;
            CornerMap_next(&next);

            if (outside) {
                uint8_t localX = corner->x;
                uint8_t localY = corner->y;
                uint8_t localZ = corner->z;

                if (voxelDistrictRemoveCorner(
                    district,
                    localX,
                    localY,
                    localZ
                )) {
                    /*
                     * The removed corner must now be treated
                     * as air by the padding of its neighbours.
                     */
                    refreshTerrainCornerNeighborhood(
                        globalX,
                        globalY,
                        globalZ
                    );
                }
            }

            cit = next;
        }

        DistrictMap_iter next = dit;
        DistrictMap_next(&next);

        if (voxelDistrictIsEmpty(district)) {
            voxelWorldRemoveDistrict(
                &theWorld,
                district->x,
                district->y,
                district->z
            );
        }

        dit = next;
    }

    unloadDistantIslandAssemblies(
        centerX,
        centerY,
        centerZ
    );
}

// --------------------------------------------------
// World generation around camera
// --------------------------------------------------

static void ensureTerrainAroundCamera(void) {
    enum {
        HORIZONTAL_DIAMETER =
            TERRAIN_RENDER_DISTANCE * 2 + 1,

        VERTICAL_DIAMETER =
            TERRAIN_VERTICAL_RENDER_DISTANCE * 2 + 1,

        MAX_NEW_ISLANDS =
            HORIZONTAL_DIAMETER *
            HORIZONTAL_DIAMETER *
            VERTICAL_DIAMETER
    };

    uint64_t newlyGeneratedIslandIds[MAX_NEW_ISLANDS];

    size_t newlyGeneratedIslandCount = 0;

    int64_t centerX = floorDiv32(
        (int64_t)floorf(camera.position[0])
    );

    int64_t centerY = floorDiv32(
        (int64_t)floorf(camera.position[1])
    );

    int64_t centerZ = floorDiv32(
        (int64_t)floorf(camera.position[2])
    );

    bool centerChanged =
        centerX != lastTerrainCenterX ||
        centerY != lastTerrainCenterY ||
        centerZ != lastTerrainCenterZ;

    if (centerChanged) {
        lastTerrainCenterX = centerX;
        lastTerrainCenterY = centerY;
        lastTerrainCenterZ = centerZ;

        terrainCancelQueuedJobs();

        unloadDistantTerrainCorners(
            centerX,
            centerY,
            centerZ
        );

        //Debug floating islands, dunno if they will ever return
        /*const int64_t minX = centerX - TERRAIN_RENDER_DISTANCE;
        const int64_t maxX = centerX + TERRAIN_RENDER_DISTANCE;

        const int64_t minY =
            centerY - TERRAIN_VERTICAL_RENDER_DISTANCE;
        const int64_t maxY =
            centerY + TERRAIN_VERTICAL_RENDER_DISTANCE;

        const int64_t minZ = centerZ - TERRAIN_RENDER_DISTANCE;
        const int64_t maxZ = centerZ + TERRAIN_RENDER_DISTANCE;

        for (int64_t x = minX; x <= maxX; ++x) {
            for (int64_t z = minZ; z <= maxZ; ++z) {
                int64_t sampleX =
                    x * CORNER_SIZE + CORNER_SIZE / 2;

                int64_t sampleZ =
                    z * CORNER_SIZE + CORNER_SIZE / 2;

                int64_t groundHeight = (int64_t)getTerrainHeight(
                    terrainMainPerlinNode,
                    sampleX,
                    sampleZ
                );

                for (int64_t y = minY; y <= maxY; ++y) {
                    uint64_t hash = islandHash(x, y, z);

                    if ((hash & UINT64_C(127)) != 0)
                        continue;

                    int64_t islandBottom =
                        y * CORNER_SIZE + 11;

                    if (islandBottom <= groundHeight + 32)
                        continue;

                    if (islandAlreadyGenerated(x, y, z))
                        continue;

                    uint64_t newIslandId = 0;

                    generateFloatingIsland(
                        x,
                        y,
                        z,
                        &newIslandId
                    );

                    if (
                        newIslandId != 0 &&
                        newlyGeneratedIslandCount < MAX_NEW_ISLANDS
                    ) {
                        newlyGeneratedIslandIds[
                            newlyGeneratedIslandCount++
                        ] = newIslandId;
                    }
                }
            }
        }*/

        if (!voxelWorldRebuildDirtyAssemblies(&theWorld)) {
            SDL_Log("One or more voxel assemblies failed to rebuild.");
        }

        for (size_t i = 0; i < newlyGeneratedIslandCount; ++i) {
            uint64_t islandId = newlyGeneratedIslandIds[i];

            AssemblyMap_iter it = AssemblyMap_find(
                &theWorld.assemblies,
                islandId
            );

            if (!it.ref)
                continue;

            VoxelAssembly *assembly = it.ref->second;

            if (!assembly || !b3Body_IsValid(assembly->physicsBody))
                continue;

            uint64_t randomState = mixHash(islandId);

            b3Vec3 velocity = {
                .x = randomSignedFloat(&randomState) * 0.25f,
                .y = randomSignedFloat(&randomState) * 0.08f,
                .z = randomSignedFloat(&randomState) * 0.25f
            };

            b3Body_SetLinearVelocity(
                assembly->physicsBody,
                velocity
            );
        }
    }

    processTerrainResults(centerX, centerY, centerZ);

    processTerrainMeshQueue(4);
    processTerrainFluidMeshQueue(8);
    processTerrainMeshResults(1.5);

    processTerrainCollisionQueue(
        TERRAIN_COLLISION_REBUILDS_PER_FRAME
    );

    queueTerrainAroundCamera(
        centerX,
        centerY,
        centerZ
    );

    processTerrainCollisionQueue(
        TERRAIN_COLLISION_REBUILDS_PER_FRAME
    );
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
    if (block.type >= BLOCK_TYPE_COUNT ||
        block.shape >= BLOCK_SHAPE_COUNT ||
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
    FluidType type
) {
    if (
        type <= FLUID_NONE ||
        type >= FLUID_TYPE_COUNT
    ) {
        return false;
    }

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

    if (selectedBlockType >= BLOCK_TYPE_COUNT) {
        if (createAssembly)
            return false;

        if (hit->source != VOXEL_SOURCE_TERRAIN)
            return false;

        FluidType selectedFluid = (FluidType)(
            selectedBlockType - BLOCK_TYPE_COUNT + 1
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
    terrainMeshJobsShutdown(&terrainMeshJobs);

    ++terrainWorldEpoch;

    terrainWorkersShutdown();
    terrainMeshQueueShutdown();
    terrainCollisionQueueShutdown();
    terrainNoiseShutdown();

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

    islandAssemblies = IslandAssemblyMap_init();
    islandAssembliesInitialized = true;

    camera.position[1] = 4.0f;

    if (!terrainNoiseInit()) {
        SDL_Log("Failed to initialize FastNoise2 Perlin.");
        loadingFailed = true;
        return;
    }

    if (!terrainWorkersInit()) {
        loadingFailed = true;
        return;
    }

    if (!terrainMeshJobsInit(&terrainMeshJobs, 2)) {
        terrainWorkersShutdown();
        loadingFailed = true;
        return;
    }

    lastTerrainCenterX = INT64_MIN;
    lastTerrainCenterY = INT64_MIN;
    lastTerrainCenterZ = INT64_MIN;

    /*
     * Queue the initial region, but remain in LOADING. The loading
     * tick keeps applying completed results and schedules further
     * work until the playable bubble is fully meshed and collidable.
     */
    ensureTerrainAroundCamera();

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

    versor portalRotation = {
        destinationPortal->transform.q.v.x,
        destinationPortal->transform.q.v.y,
        destinationPortal->transform.q.v.z,
        destinationPortal->transform.q.s
    };

    vec3 localRight = { 1.0f, 0.0f, 0.0f };
    vec3 localUp = { 0.0f, 1.0f, 0.0f };
    vec3 portalRight;
    vec3 portalUp;

    glm_quat_rotatev(portalRotation, localRight, portalRight);
    glm_quat_rotatev(portalRotation, localUp, portalUp);

    const float halfWidth = destinationPortal->width * 0.5f;
    const float halfHeight = destinationPortal->height * 0.5f;

    const float cornerX[4] = {
        -halfWidth, halfWidth, halfWidth, -halfWidth
    };

    const float cornerY[4] = {
        -halfHeight, -halfHeight, halfHeight, halfHeight
    };

    float left = 1e30f;
    float right = -1e30f;
    float bottom = 1e30f;
    float top = -1e30f;

    const float nearPlane = fmaxf(outCamera->zNear, 0.01f);
    bool validFrustum = true;

    for (int i = 0; i < 4; ++i) {
        vec3 corner = {
            (float)destinationPortal->transform.p.x,
            (float)destinationPortal->transform.p.y,
            (float)destinationPortal->transform.p.z
        };

        vec3 offsetRight;
        vec3 offsetUp;

        glm_vec3_scale(portalRight, cornerX[i], offsetRight);
        glm_vec3_scale(portalUp, cornerY[i], offsetUp);

        glm_vec3_add(corner, offsetRight, corner);
        glm_vec3_add(corner, offsetUp, corner);

        vec3 fromCamera;
        glm_vec3_sub(corner, outCamera->position, fromCamera);

        const float depth =
            glm_vec3_dot(fromCamera, outCamera->direction);

        if (depth <= 0.001f) {
            validFrustum = false;
            break;
        }

        const float projectedX =
            glm_vec3_dot(fromCamera, outCamera->right) *
            nearPlane / depth;

        const float projectedY =
            glm_vec3_dot(fromCamera, outCamera->up) *
            nearPlane / depth;

        if (projectedX < left) left = projectedX;
        if (projectedX > right) right = projectedX;
        if (projectedY < bottom) bottom = projectedY;
        if (projectedY > top) top = projectedY;
    }

    if (validFrustum &&
        right - left > 0.0001f &&
        top - bottom > 0.0001f) {
        glm_frustum(
            left,
            right,
            bottom,
            top,
            nearPlane,
            outCamera->zFar,
            outCamera->proj
        );
    } else {
        glm_perspective(
            glm_rad(outCamera->fov),
            aspect,
            nearPlane,
            outCamera->zFar,
            outCamera->proj
        );
    }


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

    if (terrainGenEnabled) {
        ensureTerrainAroundCamera();
    }
    else {
        processTerrainMeshQueue(4);
        processTerrainFluidMeshQueue(8);
        processTerrainMeshResults(1.5);

        processTerrainCollisionQueue(
            TERRAIN_COLLISION_REBUILDS_PER_FRAME
        );
    }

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
                    const int blockCount = BLOCK_TYPE_COUNT - 1;
                    const int fluidCount = FLUID_TYPE_COUNT - 1;
                    const int totalCount = blockCount + fluidCount;

                    int selected = selectedBlockType - 1;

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

    if (!theWorldInitialized || !terrainWorkers.initialized)
        return;

    ensureTerrainAroundCamera();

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