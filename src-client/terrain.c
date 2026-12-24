#include "terrain.h"

#include "camera.h"
#include "voxelWorld.h"
#include "district.h"
#include "corner.h"
#include "assembly.h"
#include "voxel_geometry.h"
#include "terrain_mesh_jobs.h"
#include "fluid_sim.h"
#include "cloudCover.h"
#include "renderer.h"
#include "luaengine.h"
#include "definition_loader.h"

#include <FastNoise/FastNoise_C.h>

bool terrainGenEnabled = true;
uint8_t TERRAIN_RENDER_DISTANCE = 16;
uint8_t TERRAIN_VERTICAL_RENDER_DISTANCE = 16;

static int terrainPerlinMetadataId = -1;
static bool terrainNoiseInitialized = false;
static void *terrainMainPerlinNode = NULL;
static TerrainMeshJobs terrainMeshJobs;
static uint64_t terrainWorldEpoch = 1;

static int64_t lastTerrainCenterX = INT64_MIN;
static int64_t lastTerrainCenterY = INT64_MIN;
static int64_t lastTerrainCenterZ = INT64_MIN;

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
#define CAVE_CAVERN_FREQUENCY       0.004f
#define CAVE_DETAIL_FREQUENCY       0.04f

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

    lua_State *generatorLua;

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

static bool terrainLuaRegisterDefinitions(
    TerrainWorkerContext *context
) {
    if (!context || !context->generatorLua)
        return false;

    const DefinitionRegistry *registry =
        &voxelContentDefinitions;

    if (!registry->initialized)
        return false;

    lua_State *L = context->generatorLua;
    const int stackBase = lua_gettop(L);

    /*
     * Transfer the parsed definitions to Lua.
     */
    lua_newtable(L);

    /* Block definitions. */
    lua_newtable(L);

    for (size_t i = 0; i < registry->blockCount; ++i) {
        const ContentDefinition *definition =
            &registry->blocks[i];

        if (!definition->name)
            goto fail;

        lua_newtable(L);

        lua_pushstring(L, definition->name);
        lua_setfield(L, -2, "name");

        lua_pushinteger(L, definition->id);
        lua_setfield(L, -2, "id");

        lua_rawseti(L, -2, (lua_Integer)i + 1);
    }

    lua_setfield(L, -2, "blocks");

    /* Fluid definitions. */
    lua_newtable(L);

    for (size_t i = 0; i < registry->fluidCount; ++i) {
        const ContentDefinition *definition =
            &registry->fluids[i];

        if (!definition->name)
            goto fail;

        lua_newtable(L);

        lua_pushstring(L, definition->name);
        lua_setfield(L, -2, "name");

        lua_pushinteger(L, definition->id);
        lua_setfield(L, -2, "id");

        lua_rawseti(L, -2, (lua_Integer)i + 1);
    }

    lua_setfield(L, -2, "fluids");

    lua_setglobal(L, "terrainDefinitionInput");

    return true;

fail:
    lua_settop(L, stackBase);

    SDL_Log(
        "Failed to transfer voxel definitions to terrain worker %d.",
        context->index
    );

    return false;
}

static void terrainWorkerLuaShutdown(
    TerrainWorkerContext *context
) {
    if (!context || !context->generatorLua)
        return;

    lua_close(context->generatorLua);
    context->generatorLua = NULL;
}

static bool terrainWorkerLuaInit(
    TerrainWorkerContext *context
) {
    if (!context)
        return false;

    context->generatorLua = luaL_newstate();

    if (!context->generatorLua) {
        SDL_Log(
            "Failed to create Lua state for terrain worker %d.",
            context->index
        );

        return false;
    }

    luaL_openlibs(context->generatorLua);

    if (!terrainLuaRegisterDefinitions(context)) {
        terrainWorkerLuaShutdown(context);
        return false;
    }

    if (
        luaL_dofile(
            context->generatorLua,
            "./resources/scripts/terrain/generator.lua"
        ) != LUA_OK
    ) {
        const char *error = lua_tostring(
            context->generatorLua,
            -1
        );

        SDL_Log(
            "Failed to load terrain generator for worker %d: %s",
            context->index,
            error ? error : "unknown Lua error"
        );

        lua_close(context->generatorLua);
        context->generatorLua = NULL;

        return false;
    }

    return true;
}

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

static bool terrainLuaGenerateHeightmap(
    TerrainWorkerContext *context,
    const TerrainNoiseBatch *batch,
    TerrainHeightCacheEntry *heightEntry,
    int64_t baseWorldX,
    int64_t baseWorldZ
) {
    if (
        !context ||
        !context->generatorLua ||
        !batch ||
        !heightEntry
    ) {
        return false;
    }

    lua_State *L = context->generatorLua;

    const int stackBase = lua_gettop(L);

    lua_getglobal(L, "terrainGenerateHeightmap");

    if (!lua_isfunction(L, -1)) {
        SDL_Log(
            "Terrain worker %d: terrainGenerateHeightmap is not a Lua function.",
            context->index
        );

        lua_settop(L, stackBase);
        return false;
    }

    for (int i = 0; i < 8; ++i)
        lua_pushlightuserdata(L, batch->noise2D[i]);

    lua_pushlightuserdata(L, heightEntry->heights);
    lua_pushlightuserdata(L, heightEntry->cloudTopHeights);
    lua_pushlightuserdata(L, heightEntry->cloudBottomHeights);

    lua_pushinteger(L, TERRAIN_NOISE_GRID_SIZE);

    const int64_t originX = baseWorldX - CORNER_PAD;
    const int64_t originZ = baseWorldZ - CORNER_PAD;

    lua_pushlightuserdata(L, (void *)&originX);
    lua_pushlightuserdata(L, (void *)&originZ);

    lua_pushnumber(
        L,
        (double)CLOUD_TERRAIN_BASE_HEIGHT
    );

    const int result = lua_pcall(L, 15, 0, 0);

    if (result != LUA_OK) {
        const char *error = lua_tostring(L, -1);

        SDL_Log(
            "Terrain heightmap Lua error in worker %d: %s",
            context->index,
            error ? error : "unknown Lua error"
        );

        lua_settop(L, stackBase);
        return false;
    }

    lua_settop(L, stackBase);

    return true;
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

static bool terrainLuaGenerateCaveMasks(
    TerrainWorkerContext *context,
    TerrainNoiseBatch *batch
) {
    if (
        !context ||
        !context->generatorLua ||
        !batch ||
        !batch->storage ||
        !batch->caveNoiseReady ||
        batch->caveHeight <= 0
    ) {
        return false;
    }

    lua_State *L = context->generatorLua;

    lua_getglobal(L, "terrainGenerateCaveMasks");

    if (!lua_isfunction(L, -1)) {
        SDL_Log(
            "Terrain worker %d has no terrainGenerateCaveMasks Lua function.",
            context->index
        );

        lua_pop(L, 1);
        return false;
    }

    const size_t volume =
        (size_t)TERRAIN_NOISE_GRID_SIZE *
        (size_t)batch->caveHeight *
        (size_t)TERRAIN_NOISE_GRID_SIZE;

    /*
     * The noise batch's scratch allocation is large enough
     * to hold two byte masks.
     *
     * All four noise arrays have already been generated, so
     * the scratch memory is no longer needed by FastNoise2.
     */
    uint8_t *tunnelMask =
        (uint8_t *)batch->scratch;

    uint8_t *cavernMask =
        tunnelMask + volume;

    lua_pushlightuserdata(L, batch->noise3D[0]);
    lua_pushlightuserdata(L, batch->noise3D[1]);
    lua_pushlightuserdata(L, batch->noise3D[2]);
    lua_pushlightuserdata(L, batch->noise3D[3]);

    lua_pushlightuserdata(L, tunnelMask);
    lua_pushlightuserdata(L, cavernMask);

    lua_pushinteger(L, TERRAIN_NOISE_GRID_SIZE);
    lua_pushinteger(L, batch->caveHeight);

    if (lua_pcall(L, 8, 0, 0) != LUA_OK) {
        const char *error = lua_tostring(L, -1);

        SDL_Log(
            "Terrain cave Lua error in worker %d: %s",
            context->index,
            error ? error : "unknown Lua error"
        );

        lua_pop(L, 1);
        return false;
    }

    return true;
}

static bool terrainLuaGenerateOverworldBlocks(
    TerrainWorkerContext *context,
    const TerrainNoiseBatch *batch,
    const TerrainHeightCacheEntry *heightEntry,
    int64_t baseWorldY,
    bool hasCaveMasks,
    uint8_t *output
) {
    if (
        !context ||
        !context->generatorLua ||
        !batch ||
        !heightEntry ||
        !output
    ) {
        return false;
    }

    lua_State *L = context->generatorLua;

    lua_getglobal(L, "terrainGenerateOverworldBlocks");

    if (!lua_isfunction(L, -1)) {
        SDL_Log(
            "Terrain worker %d has no terrainGenerateOverworldBlocks Lua function.",
            context->index
        );

        lua_pop(L, 1);
        return false;
    }

    const size_t volume =
        (size_t)TERRAIN_NOISE_GRID_SIZE *
        (size_t)batch->caveHeight *
        (size_t)TERRAIN_NOISE_GRID_SIZE;

    const uint8_t *tunnelMask = NULL;
    const uint8_t *cavernMask = NULL;

    if (hasCaveMasks) {
        tunnelMask = (const uint8_t *)batch->scratch;
        cavernMask = tunnelMask + volume;
    }

    lua_pushlightuserdata(L, (void *)heightEntry->heights);
    lua_pushlightuserdata(L, (void *)tunnelMask);
    lua_pushlightuserdata(L, (void *)cavernMask);
    lua_pushlightuserdata(L, output);

    lua_pushinteger(L, TERRAIN_NOISE_GRID_SIZE);
    lua_pushinteger(L, TERRAIN_NOISE_GRID_SIZE);
    lua_pushinteger(L, baseWorldY - CORNER_PAD);

    lua_pushinteger(L, TERRAIN_SEA_LEVEL);
    lua_pushinteger(L, TERRAIN_DIRT_DEPTH);
    lua_pushinteger(L, TERRAIN_BEACH_DEPTH);

    lua_pushinteger(L, batch->caveMinY);
    lua_pushinteger(L, batch->caveHeight);
    lua_pushboolean(L, hasCaveMasks);

    if (lua_pcall(L, 13, 0, 0) != LUA_OK) {
        const char *error = lua_tostring(L, -1);

        SDL_Log(
            "Terrain overworld Lua error in worker %d: %s",
            context->index,
            error ? error : "unknown Lua error"
        );

        lua_pop(L, 1);
        return false;
    }

    return true;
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

        if (!terrainLuaGenerateHeightmap(
            context,
            &noiseBatch,
            heightEntry,
            baseWorldX,
            baseWorldZ
        )) {
            terrainNoiseBatchDestroy(&noiseBatch);
            return false;
        }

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

        if (!terrainLuaGenerateCaveMasks(
            context,
            &noiseBatch
        )) {
            terrainNoiseBatchDestroy(&noiseBatch);
            return false;
        }
    }

    /*
     * Generate overworld materials in Lua.
     *
     * The output contains one registry block ID per voxel
     * in the complete padded corner.
     */
    uint8_t *overworldTypes = SDL_malloc(
        CORNER_PADDED_VOLUME * sizeof(uint8_t)
    );

    if (!overworldTypes) {
        terrainNoiseBatchDestroy(&noiseBatch);
        return false;
    }

    if (!terrainLuaGenerateOverworldBlocks(
        context,
        &noiseBatch,
        heightEntry,
        baseWorldY,
        hasCaveEligibleTerrain,
        overworldTypes
    )) {
        SDL_free(overworldTypes);
        terrainNoiseBatchDestroy(&noiseBatch);
        return false;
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

                const size_t index = CORNER_INDEX(
                    x + CORNER_PAD,
                    y + CORNER_PAD,
                    z + CORNER_PAD
                );

                uint8_t blockType = overworldTypes[index];

                /*
                * Cloud cover and skylands.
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

    SDL_free(overworldTypes);
    overworldTypes = NULL;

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

        if (!terrainWorkerLuaInit(context))
            goto fail;

        context->perlinNode = terrainNoiseCreateWorkerNode();

        if (!context->perlinNode) {
            SDL_Log(
                "Failed to create Perlin node for terrain worker %d.",
                i
            );

            goto fail;
        }

        SDL_Log(
            "Created Perlin generator and Lua state for terrain worker %d.",
            i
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

        terrainWorkerLuaShutdown(
            &terrainWorkers.contexts[i]
        );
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
        // This is a hack and should be fixed at some point
        HORIZONTAL_DIAMETER =
            16 * 2 + 1,

        VERTICAL_DIAMETER =
            16 * 2 + 1,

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

                Block block = terrainGetBlock(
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
// Initial loading region
// --------------------------------------------------

bool terrainInitialRegionReady(void) {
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

bool terrainIsInitialized(void)
{
    return terrainWorkers.initialized;
}

bool terrainInit(void)
{
    if (!terrainNoiseInit()) {
        SDL_Log("Failed to initialize FastNoise2 Perlin.");
        return false;
    }

    if (!terrainWorkersInit())
        return false;

    if (!terrainMeshJobsInit(&terrainMeshJobs, 2)) {
        terrainWorkersShutdown();
        return false;
    }

    lastTerrainCenterX = INT64_MIN;
    lastTerrainCenterY = INT64_MIN;
    lastTerrainCenterZ = INT64_MIN;

    terrainGenEnabled = true;

    return true;
}

void terrainUpdate(void)
{
    if (terrainGenEnabled) {
        ensureTerrainAroundCamera();
        return;
    }

    processTerrainMeshQueue(4);
    processTerrainFluidMeshQueue(8);
    processTerrainMeshResults(1.5);

    processTerrainCollisionQueue(
        TERRAIN_COLLISION_REBUILDS_PER_FRAME
    );
}

void terrainShutdown(void)
{
    terrainMeshJobsShutdown(&terrainMeshJobs);

    ++terrainWorldEpoch;

    terrainWorkersShutdown();
    terrainMeshQueueShutdown();
    terrainCollisionQueueShutdown();
    terrainNoiseShutdown();

    if (islandAssembliesInitialized) {
        IslandAssemblyMap_drop(&islandAssemblies);
        islandAssembliesInitialized = false;
    }

    lastTerrainCenterX = INT64_MIN;
    lastTerrainCenterY = INT64_MIN;
    lastTerrainCenterZ = INT64_MIN;

    terrainGenEnabled = false;
}

// --------------------------------------------------
// Terrain block access
// --------------------------------------------------

Block terrainGetBlock(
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

// --------------------------------------------------
// Terrain editing
// --------------------------------------------------

bool terrainSetBlock(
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

bool terrainSetFluid(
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

void terrainProcessFluidMeshUpdates(void)
{
    int64_t cornerX;
    int64_t cornerY;
    int64_t cornerZ;

    while (fluidSimulationPopDirtyCorner(
        &cornerX,
        &cornerY,
        &cornerZ
    )) {
        Corner *corner = findTerrainCorner((TerrainCoord) {
            .x = cornerX,
            .y = cornerY,
            .z = cornerZ
        });

        if (!corner)
            continue;

        queueTerrainCornerFluidMesh(
            corner,
            cornerX,
            cornerY,
            cornerZ
        );
    }
}