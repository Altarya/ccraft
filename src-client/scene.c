
#include "scene.h"

#include "gui.h"
#include "renderer.h"
#include "voxelWorld.h"
#include "district.h"
#include "corner.h"
#include "assembly.h"
#include "physics.h"
#include "window.h"

gameStateList gameState = 0;
gameScene gameSceneList[3] = {0};

static bool theWorldInitialized = false;

static void *loadingScreenDoc = NULL;

static int64_t lastTerrainCenterX = INT64_MIN;
static int64_t lastTerrainCenterY = INT64_MIN;
static int64_t lastTerrainCenterZ = INT64_MIN;

typedef struct {
    int64_t x;
    int64_t z;
} IslandKey;

static inline size_t islandKeyHash(const IslandKey *key) {
    const int64_t coords[2] = { key->x, key->z };
    return (size_t)XXH3_64bits(coords, sizeof(coords));
}

static inline bool islandKeyEqual(const IslandKey *a, const IslandKey *b) {
    return a->x == b->x && a->z == b->z;
}

#define T IslandAssemblyMap, IslandKey, uint64_t
#define i_hash islandKeyHash
#define i_eq islandKeyEqual
#include <stc/hashmap.h>

static IslandAssemblyMap islandAssemblies;
static bool islandAssembliesInitialized = false;

static b3BodyId physicsTestPlatformBody = {0};
static b3BodyId physicsTestBodies[3] = {0};
static GPUMesh physicsTestMeshes[5];

static bool physicsTestMeshReady[5] = { false };
static bool physicsTestSceneInitialized = false;

static vec3 physicsTestPlatformPosition = { 0.0f, 0.0f, 0.0f };

#define MAX_THROWN_CUBES 256

static b3BodyId thrownCubes[MAX_THROWN_CUBES] = {0};
static int thrownCubeCount = 0;

#define BLOCK_INTERACTION_RANGE 8.0f

static BlockType selectedBlockType = BLOCK_GRASS;

typedef enum {
    VOXEL_SOURCE_NONE,
    VOXEL_SOURCE_TERRAIN,
    VOXEL_SOURCE_ASSEMBLY
} VoxelSource;

typedef struct {
    bool hit;
    VoxelSource source;

    BlockType blockType;

    // Integer coordinates of the hit voxel.
    int64_t x, y, z;

    // Face normal in the coordinate system of the hit voxel.
    // For assemblies, this is assembly-local.
    int normalX, normalY, normalZ;

    float distance;

    // Only valid for assembly hits.
    uint64_t assemblyId;
} VoxelRayHit;

static int64_t floorDivInt64(int64_t value, int64_t divisor) {
    int64_t quotient = value / divisor;
    int64_t remainder = value % divisor;

    if (remainder < 0)
        --quotient;

    return quotient;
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
        glm_vec3_copy((vec3){ 0.0f, 0.0f, -1.0f }, forward);
    }

    glm_vec3_normalize(forward);

    vec3 right = {
        -forward[2],
        0.0f,
        forward[0]
    };

    glm_vec3_scale(forward, 7.0f, physicsTestPlatformPosition);

    glm_vec3_add(
        physicsTestPlatformPosition,
        camera.position,
        physicsTestPlatformPosition
    );

    physicsTestPlatformPosition[1] = camera.position[1] + 2.5f;

    const float platformWidth = 10.0f;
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

    // Cube: left side.
    glm_vec3_scale(right, -2.5f, objectPosition);
    glm_vec3_add(objectPosition, physicsTestPlatformPosition, objectPosition);
    objectPosition[1] += 8.0f;

    physicsTestBodies[0] = physicsCreateDynamicBox(
        (b3Pos){
            objectPosition[0],
            objectPosition[1],
            objectPosition[2]
        },
        (b3Vec3){ 0.5f, 0.5f, 0.5f },
        1.0f
    );

    if (!b3Body_IsValid(physicsTestBodies[0]))
        goto fail;

    // Sphere: middle.
    glm_vec3_copy(physicsTestPlatformPosition, objectPosition);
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

    // Capsule: right side.
    glm_vec3_scale(right, 2.5f, objectPosition);
    glm_vec3_add(objectPosition, physicsTestPlatformPosition, objectPosition);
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

    bool result = voxelRebuildCornerCollision(corner, position);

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

static bool cornerInFrustum(const vec3 position) {
    const float halfSize = CORNER_SIZE * 0.5f;

    const float centerX = position[0] + halfSize;
    const float centerY = position[1] + halfSize;
    const float centerZ = position[2] + halfSize;

    for (int i = 0; i < 6; ++i) {
        const float *plane = camera.frustum[i];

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

// --------------------------------------------------
// Terrain generation settings
// --------------------------------------------------

#define TERRAIN_RENDER_DISTANCE 16

#define TERRAIN_SURFACE_Y (-1)
#define TERRAIN_DIRT_DEPTH 3

static void setScene(gameStateList _scene) {
    gameState = _scene;
}

static int64_t floorDiv32(int64_t value) {
    int64_t quotient = value / 32;
    int64_t remainder = value % 32;

    if (remainder < 0)
        --quotient;

    return quotient;
}

static uint8_t positiveMod32(int64_t value) {
    int64_t remainder = value % 32;

    if (remainder < 0)
        remainder += 32;

    return (uint8_t)remainder;
}

// --------------------------------------------------
// Terrain corner generation
// --------------------------------------------------

static void generateTerrainCorner(Corner *corner, int64_t globalCornerY) {
    for (int z = -CORNER_PAD; z < CORNER_SIZE + CORNER_PAD; ++z) {
        for (int y = -CORNER_PAD; y < CORNER_SIZE + CORNER_PAD; ++y) {
            for (int x = -CORNER_PAD; x < CORNER_SIZE + CORNER_PAD; ++x) {

                int64_t worldY =
                    globalCornerY * CORNER_SIZE + y;

                uint8_t blockType;

                if (worldY > TERRAIN_SURFACE_Y) {
                    blockType = BLOCK_AIR;
                }
                else if (worldY == TERRAIN_SURFACE_Y) {
                    blockType = BLOCK_GRASS;
                }
                else if (worldY >= TERRAIN_SURFACE_Y - TERRAIN_DIRT_DEPTH) {
                    blockType = BLOCK_DIRT;
                }
                else {
                    blockType = BLOCK_STONE;
                }

                corner->blocks[CORNER_INDEX(
                    x + CORNER_PAD,
                    y + CORNER_PAD,
                    z + CORNER_PAD
                )] = blockType;
            }
        }
    }

    corner->hasBlocks = true;
    corner->dirty = true;
}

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
        &theWorld, districtX, districtY, districtZ
    );

    if (!district) {
        if (!voxelWorldAddDistrict(
            &theWorld, districtX, districtY, districtZ
        )) {
            district = voxelWorldFindDistrict(
                &theWorld, districtX, districtY, districtZ
            );

            if (!district)
                return NULL;
        }
        else {
            district = voxelWorldFindDistrict(
                &theWorld, districtX, districtY, districtZ
            );
        }
    }

    if (!district)
        return NULL;

    Corner *corner = voxelDistrictFindCorner(
        district, localX, localY, localZ
    );

    if (!corner) {
        if (!voxelDistrictAddCorner(
            district, localX, localY, localZ
        )) {
            corner = voxelDistrictFindCorner(
                district, localX, localY, localZ
            );

            if (!corner)
                return NULL;
        }
        else {
            corner = voxelDistrictFindCorner(
                district, localX, localY, localZ
            );

            if (!corner)
                return NULL;

            if (created)
                *created = true;
        }
    }

    return corner;
}

static void unloadDistantIslandAssemblies(
    int64_t centerX,
    int64_t centerZ
) {
    const int64_t minX = centerX - TERRAIN_RENDER_DISTANCE;
    const int64_t maxX = centerX + TERRAIN_RENDER_DISTANCE;
    const int64_t minZ = centerZ - TERRAIN_RENDER_DISTANCE;
    const int64_t maxZ = centerZ + TERRAIN_RENDER_DISTANCE;

    IslandAssemblyMap_iter it = IslandAssemblyMap_begin(&islandAssemblies);

    while (it.ref) {
        IslandKey key = it.ref->first;
        uint64_t assemblyId = it.ref->second;

        bool outside =
            key.x < minX || key.x > maxX ||
            key.z < minZ || key.z > maxZ;

        // Advance before potentially erasing the current entry.
        IslandAssemblyMap_iter next = it;
        IslandAssemblyMap_next(&next);

        if (outside) {
            voxelWorldRemoveAssembly(&theWorld, assemblyId);
            IslandAssemblyMap_erase(&islandAssemblies, key);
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
    const int64_t minY = centerY - TERRAIN_RENDER_DISTANCE;
    const int64_t maxY = centerY + TERRAIN_RENDER_DISTANCE;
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

            if (outside || !corner->hasBlocks) {
                voxelDistrictRemoveCorner(
                    district,
                    corner->x,
                    corner->y,
                    corner->z
                );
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
    unloadDistantIslandAssemblies(centerX, centerZ);
}

// --------------------------------------------------
// Terrain corner loading
// --------------------------------------------------

static Corner *ensureTerrainCorner(
    int64_t globalCornerX,
    int64_t globalCornerY,
    int64_t globalCornerZ
) {
    bool created = false;

    Corner *corner = ensureCorner(
        globalCornerX,
        globalCornerY,
        globalCornerZ,
        &created
    );

    if (!corner)
        return NULL;

    if (created)
        generateTerrainCorner(corner, globalCornerY);

    if (corner->dirty) {
        if (!voxelRebuildCorner(corner)) {
            SDL_Log(
                "Failed to rebuild terrain corner (%lld, %lld, %lld)",
                (long long)globalCornerX,
                (long long)globalCornerY,
                (long long)globalCornerZ
            );
        }

        rebuildTerrainCornerCollision(
            corner,
            globalCornerX,
            globalCornerY,
            globalCornerZ
        );
    }

    return corner;
}

// --------------------------------------------------
// Deterministic island placement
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
    *state = mixHash(*state + UINT64_C(0x9e3779b97f4a7c15));

    // Convert the upper 24 bits into a float in [-1, 1].
    float value = (float)(*state >> 40) / 16777215.0f;
    return value * 2.0f - 1.0f;
}

static uint64_t islandHash(int64_t x, int64_t z) {
    uint64_t hx = mixHash(
        (uint64_t)x + UINT64_C(0x9e3779b97f4a7c15)
    );

    uint64_t hz = mixHash(
        (uint64_t)z + UINT64_C(0x6a09e667f3bcc909)
    );

    return mixHash(hx ^ hz);
}

static bool islandAlreadyGenerated(int64_t x, int64_t z) {
    if (!islandAssembliesInitialized)
        return false;

    IslandKey key = {
        .x = x,
        .z = z
    };

    IslandAssemblyMap_iter it = IslandAssemblyMap_find(
        &islandAssemblies,
        key
    );

    return it.ref != NULL;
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
    if (outAssemblyId) {
        *outAssemblyId = 0;
    }

    VoxelAssembly *assembly = voxelWorldCreateAssembly(&theWorld);

    if (!assembly) {
        SDL_Log("Failed to create floating island assembly.");
        return;
    }

    // The assembly's local origin is the original corner origin.
    assembly->position = (b3Pos) {
        (double)(cornerX * CORNER_SIZE),
        (double)(cornerY * CORNER_SIZE),
        (double)(cornerZ * CORNER_SIZE)
    };

    const float centerX = 16.0f;
    const float centerY = 16.0f;
    const float centerZ = 16.0f;

    const float radiusX = 10.0f;
    const float radiusY = 5.0f;
    const float radiusZ = 10.0f;

    // Generate the ellipsoid using assembly-local block coordinates.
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

                if (!voxelAssemblySetBlock(
                    assembly,
                    x, y, z,
                    blockType
                )) {
                    goto fail;
                }
            }

            // Cloud layer beneath the island.
            int cloudY = bottom - 1;

            if (cloudY >= 0 && cloudY < CORNER_SIZE) {
                if (!voxelAssemblySetBlock(
                    assembly,
                    x, cloudY, z,
                    BLOCK_CLOUD
                )) {
                    goto fail;
                }
            }
        }
    }

    // Register this island so camera movement cannot duplicate it.
    IslandKey key = {.x = cornerX, .z = cornerZ};
    IslandAssemblyMap_insert(&islandAssemblies, key, assembly->id);

    if (outAssemblyId) {
        *outAssemblyId = assembly->id;
    }

    return;

fail:
    SDL_Log(
        "Failed to populate floating island at (%lld, %lld, %lld)",
        (long long)cornerX,
        (long long)cornerY,
        (long long)cornerZ
    );

    voxelWorldRemoveAssembly(&theWorld, assembly->id);
    return;
}

// --------------------------------------------------
// World generation around camera
// --------------------------------------------------

static void ensureTerrainAroundCamera(void) {

    uint64_t newlyGeneratedIslandIds[
        (2 * TERRAIN_RENDER_DISTANCE + 1) *
        (2 * TERRAIN_RENDER_DISTANCE + 1)
    ];

    size_t newlyGeneratedIslandCount = 0;

    int64_t centerX = floorDiv32((int64_t)floorf(camera.position[0]));
    int64_t centerY = floorDiv32((int64_t)floorf(camera.position[1]));
    int64_t centerZ = floorDiv32((int64_t)floorf(camera.position[2]));

    if (
        centerX == lastTerrainCenterX &&
        centerY == lastTerrainCenterY &&
        centerZ == lastTerrainCenterZ
    ) {
        return;
    }

    lastTerrainCenterX = centerX;
    lastTerrainCenterY = centerY;
    lastTerrainCenterZ = centerZ;

    const int64_t minX = centerX - TERRAIN_RENDER_DISTANCE;
    const int64_t maxX = centerX + TERRAIN_RENDER_DISTANCE;
    const int64_t minY = centerY - TERRAIN_RENDER_DISTANCE;
    const int64_t maxY = centerY + TERRAIN_RENDER_DISTANCE;
    const int64_t minZ = centerZ - TERRAIN_RENDER_DISTANCE;
    const int64_t maxZ = centerZ + TERRAIN_RENDER_DISTANCE;

    const int64_t terrainY = floorDiv32(TERRAIN_SURFACE_Y);

    for (int64_t x = minX; x <= maxX; ++x) {
        for (int64_t z = minZ; z <= maxZ; ++z) {

            // Generate the static terrain surface.
            if (terrainY >= minY && terrainY <= maxY) {
                ensureTerrainCorner(x, terrainY, z);
            }

            // Determine whether this horizontal position has an island.
            uint64_t hash = islandHash(x, z);

            if ((hash & UINT64_C(127)) != 0)
                continue;

            // Island height: corner Y = 2 through 13.
            int64_t islandY = 2 + (int64_t)((hash >> 8) % 12);

            if (islandY < minY || islandY > maxY)
                continue;

            if (!islandAlreadyGenerated(x, z)) {
                    uint64_t newIslandId = 0;

                    generateFloatingIsland(x, islandY, z, &newIslandId);

                    if (newIslandId != 0) {
                        newlyGeneratedIslandIds[newlyGeneratedIslandCount++] = newIslandId;
                    }
                }
            }
    }

    // Rebuild any newly generated or otherwise dirty assemblies.
    if (!voxelWorldRebuildDirtyAssemblies(&theWorld)) {
        SDL_Log("One or more voxel assemblies failed to rebuild.");
    }

    for (size_t i = 0; i < newlyGeneratedIslandCount; ++i) {
        uint64_t islandId = newlyGeneratedIslandIds[i];

        AssemblyMap_iter it = AssemblyMap_find(&theWorld.assemblies, islandId);
        if (!it.ref) {
            continue;
        }

        VoxelAssembly *assembly = it.ref->second;

        if (!assembly || !b3Body_IsValid(assembly->physicsBody)) {
            continue;
        }

        uint64_t randomState = mixHash(islandId);

        b3Vec3 velocity = {
            .x = randomSignedFloat(&randomState) * 0.25f,
            .y = randomSignedFloat(&randomState) * 0.08f,
            .z = randomSignedFloat(&randomState) * 0.25f
        };

        b3Body_SetLinearVelocity(assembly->physicsBody, velocity);
    }

    unloadDistantTerrainCorners(centerX, centerY, centerZ);
}

// --------------------------------------------------
// Rendering helpers
// --------------------------------------------------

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

static void renderPhysicsTestBody(
    b3BodyId bodyId,
    const GPUMesh *mesh,
    GPUTexture *tex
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

    rendererDrawMesh(
        mesh,
        basicProgram,
        0,
        transform,
        tex
    );
}

static void renderVoxelAssembly(const VoxelAssembly *assembly) {
    if (!assembly || assembly->mesh.indexCount == 0)
        return;

    if (!b3Body_IsValid(assembly->physicsBody))
        return;

    b3WorldTransform bodyTransform;

    if (!physicsGetBodyTransform(assembly->physicsBody, &bodyTransform))
        return;

    // The assembly occupies a corner-sized region.
    // Use its current body position because islands can move.
    vec3 position = {
        (float)bodyTransform.p.x,
        (float)bodyTransform.p.y,
        (float)bodyTransform.p.z
    };

    if (!cornerInFrustum(position))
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

    rendererDrawMesh(
        &assembly->gpuMesh,
        basicProgram,
        0,
        transform,
        NULL
    );
}

static bool raycastVoxelGrid(
    vec3 origin,
    vec3 direction,
    float maxDistance,
    BlockType (*getBlock)(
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
        ? fabsf(1.0f / direction[0]) : infinity;

    const float deltaY = direction[1] != 0.0f
        ? fabsf(1.0f / direction[1]) : infinity;

    const float deltaZ = direction[2] != 0.0f
        ? fabsf(1.0f / direction[2]) : infinity;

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

    float distance = 0.0f;

    int normalX = 0;
    int normalY = 0;
    int normalZ = 0;

    while (distance <= maxDistance) {
        BlockType block = (BlockType)getBlock(
            x, y, z, context
        );

        if (block != BLOCK_AIR) {
            outHit->hit = true;
            outHit->blockType = block;

            outHit->x = x;
            outHit->y = y;
            outHit->z = z;

            outHit->normalX = normalX;
            outHit->normalY = normalY;
            outHit->normalZ = normalZ;

            outHit->distance = distance;

            return true;
        }

        if (maxX < maxY && maxX < maxZ) {
            distance = maxX;
            maxX += deltaX;

            x += stepX;
            normalX = -stepX;
            normalY = 0;
            normalZ = 0;
        }
        else if (maxY < maxZ) {
            distance = maxY;
            maxY += deltaY;

            y += stepY;
            normalX = 0;
            normalY = -stepY;
            normalZ = 0;
        }
        else {
            distance = maxZ;
            maxZ += deltaZ;

            z += stepZ;
            normalX = 0;
            normalY = 0;
            normalZ = -stepZ;
        }
    }

    return false;
}

static BlockType getTerrainBlock(
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ
) {
    int64_t cornerX = floorDivInt64(worldX, CORNER_SIZE);
    int64_t cornerY = floorDivInt64(worldY, CORNER_SIZE);
    int64_t cornerZ = floorDivInt64(worldZ, CORNER_SIZE);

    int64_t districtX = floorDivInt64(cornerX, DISTRICT_CORNER_COUNT);
    int64_t districtY = floorDivInt64(cornerY, DISTRICT_CORNER_COUNT);
    int64_t districtZ = floorDivInt64(cornerZ, DISTRICT_CORNER_COUNT);

    District *district = voxelWorldFindDistrict(
        &theWorld,
        districtX,
        districtY,
        districtZ
    );

    if (!district)
        return BLOCK_AIR;

    int64_t localX =
        positiveMod32(cornerX) * CORNER_SIZE +
        positiveMod32(worldX);

    int64_t localY =
        positiveMod32(cornerY) * CORNER_SIZE +
        positiveMod32(worldY);

    int64_t localZ =
        positiveMod32(cornerZ) * CORNER_SIZE +
        positiveMod32(worldZ);

    return (BlockType)voxelDistrictGetBlock(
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

    if (outCornerX) *outCornerX = cornerX;
    if (outCornerY) *outCornerY = cornerY;
    if (outCornerZ) *outCornerZ = cornerZ;

    return ensureCorner(cornerX, cornerY, cornerZ, NULL);
}

static BlockType getTerrainBlockCallback(
    int64_t x,
    int64_t y,
    int64_t z,
    void *context
) {
    (void)context;

    return getTerrainBlock(x, y, z);
}

static BlockType getAssemblyBlockCallback(
    int64_t x,
    int64_t y,
    int64_t z,
    void *context
) {
    const VoxelAssembly *assembly = context;

    return voxelAssemblyGetBlock(assembly, x, y, z);
}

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

    // --------------------------------------------------
    // Static terrain
    // --------------------------------------------------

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

    // --------------------------------------------------
    // Moving assemblies
    // --------------------------------------------------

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

        /*
         * Transform the ray into assembly-local coordinates.
         *
         * The inverse of a normalized quaternion is its conjugate.
         */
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

        // Keep whichever hit is closest to the camera.
        if (!outHit->hit || assemblyHit.distance < outHit->distance) {
            assemblyHit.source = VOXEL_SOURCE_ASSEMBLY;
            assemblyHit.assemblyId = assembly->id;

            *outHit = assemblyHit;
        }
    }

    return outHit->hit;
}

static void refreshTerrainCornerPadding(
    Corner *corner,
    int64_t globalCornerX,
    int64_t globalCornerY,
    int64_t globalCornerZ
) {
    if (!corner)
        return;

    bool changed = false;

    for (int z = -CORNER_PAD; z < CORNER_SIZE + CORNER_PAD; ++z) {
        for (int y = -CORNER_PAD; y < CORNER_SIZE + CORNER_PAD; ++y) {
            for (int x = -CORNER_PAD; x < CORNER_SIZE + CORNER_PAD; ++x) {
                // Interior voxels are already stored in their own corner.
                if (x >= 0 && x < CORNER_SIZE &&
                    y >= 0 && y < CORNER_SIZE &&
                    z >= 0 && z < CORNER_SIZE) {
                    continue;
                }

                int64_t worldX = globalCornerX * CORNER_SIZE + x;
                int64_t worldY = globalCornerY * CORNER_SIZE + y;
                int64_t worldZ = globalCornerZ * CORNER_SIZE + z;

                uint8_t block = (uint8_t)getTerrainBlock(
                    worldX, worldY, worldZ
                );

                size_t index = CORNER_INDEX(
                    x + CORNER_PAD,
                    y + CORNER_PAD,
                    z + CORNER_PAD
                );

                if (corner->blocks[index] != block) {
                    corner->blocks[index] = block;
                    changed = true;
                }
            }
        }
    }

    if (changed) {
        corner->dirty = true;
        corner->collisionDirty = true;
    }
}

static bool terrainCornerHasBlocks(const Corner *corner) {
    for (int z = 0; z < CORNER_SIZE; ++z) {
        for (int y = 0; y < CORNER_SIZE; ++y) {
            for (int x = 0; x < CORNER_SIZE; ++x) {
                if (corner->blocks[CORNER_BLOCK_INDEX(x, y, z)] != BLOCK_AIR)
                    return true;
            }
        }
    }

    return false;
}

static bool setTerrainBlock(
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ,
    BlockType blockType
) {
    if (blockType < BLOCK_AIR || blockType >= BLOCK_TYPE_COUNT) return false;

    int64_t targetCornerX;
    int64_t targetCornerY;
    int64_t targetCornerZ;

    Corner *target = getOrCreateTerrainCorner(
        worldX, worldY, worldZ,
        &targetCornerX,
        &targetCornerY,
        &targetCornerZ
    );

    if (!target)
        return false;

    int localX = (int)(worldX - targetCornerX * CORNER_SIZE);
    int localY = (int)(worldY - targetCornerY * CORNER_SIZE);
    int localZ = (int)(worldZ - targetCornerZ * CORNER_SIZE);

    size_t index = CORNER_BLOCK_INDEX(localX, localY, localZ);

    if (blockType == BLOCK_AIR) {
        // Breaking: the target must currently contain a block.
        if (target->blocks[index] == BLOCK_AIR)
    return false;
    } else {
        // Placement: the target must currently be empty.
        if (target->blocks[index] != BLOCK_AIR)
            return false;
    }

    target->blocks[index] = (uint8_t)blockType;
    target->dirty = true;
    target->collisionDirty = true;

    /*
     * A one-voxel padding border means only the target corner and
     * immediately neighbouring corners can be affected.
     */
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                int64_t cx = targetCornerX + dx;
                int64_t cy = targetCornerY + dy;
                int64_t cz = targetCornerZ + dz;

                int64_t districtX = floorDivInt64(
                    cx, DISTRICT_CORNER_COUNT
                );
                int64_t districtY = floorDivInt64(
                    cy, DISTRICT_CORNER_COUNT
                );
                int64_t districtZ = floorDivInt64(
                    cz, DISTRICT_CORNER_COUNT
                );

                District *district = voxelWorldFindDistrict(
                    &theWorld,
                    districtX,
                    districtY,
                    districtZ
                );

                if (!district)
                    continue;

                Corner *corner = voxelDistrictFindCorner(
                    district,
                    positiveMod32(cx),
                    positiveMod32(cy),
                    positiveMod32(cz)
                );

                if (!corner)
                    continue;

                refreshTerrainCornerPadding(
                    corner, cx, cy, cz
                );
            }
        }
    }

    /*
     * Rebuild the target and any neighbours whose padding changed.
     */
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                int64_t cx = targetCornerX + dx;
                int64_t cy = targetCornerY + dy;
                int64_t cz = targetCornerZ + dz;

                int64_t districtX = floorDivInt64(
                    cx, DISTRICT_CORNER_COUNT
                );
                int64_t districtY = floorDivInt64(
                    cy, DISTRICT_CORNER_COUNT
                );
                int64_t districtZ = floorDivInt64(
                    cz, DISTRICT_CORNER_COUNT
                );

                District *district = voxelWorldFindDistrict(
                    &theWorld,
                    districtX,
                    districtY,
                    districtZ
                );

                if (!district)
                    continue;

                Corner *corner = voxelDistrictFindCorner(
                    district,
                    positiveMod32(cx),
                    positiveMod32(cy),
                    positiveMod32(cz)
                );

                if (!corner || !corner->dirty)
                    continue;

                if (!voxelRebuildCorner(corner)) {
                    SDL_Log(
                        "Failed to rebuild edited terrain corner "
                        "(%lld, %lld, %lld)",
                        (long long)cx,
                        (long long)cy,
                        (long long)cz
                    );

                    return false;
                }

                if (!rebuildTerrainCornerCollision(
                    corner, cx, cy, cz
                )) {
                    return false;
                }
            }
        }
    }
    target->hasBlocks = terrainCornerHasBlocks(target);
    return true;
}

static void removeIslandRegistryEntry(uint64_t assemblyId) {
    if (!islandAssembliesInitialized)
        return;

    IslandAssemblyMap_iter it = IslandAssemblyMap_begin(
        &islandAssemblies
    );

    while (it.ref) {
        IslandAssemblyMap_iter next = it;
        IslandAssemblyMap_next(&next);

        if (it.ref->second == assemblyId) {
            IslandAssemblyMap_erase_at(&islandAssemblies, it);
            return;
        }

        it = next;
    }
}

static bool breakTargetedBlock(const VoxelRayHit *hit) {
    if (!hit || !hit->hit)
        return false;

    if (hit->source == VOXEL_SOURCE_TERRAIN) {
        return setTerrainBlock(
            hit->x,
            hit->y,
            hit->z,
            BLOCK_AIR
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

        // An empty assembly no longer has a reason to exist.
        if (AssemblyBlockMap_size(&assembly->blocks) == 0) {
            uint64_t id = assembly->id;

            removeIslandRegistryEntry(id);
            return voxelWorldRemoveAssembly(&theWorld, id);
        }

        return voxelWorldRebuildDirtyAssemblies(&theWorld);
    }

    return false;
}

static bool placeTargetedBlock(
    const VoxelRayHit *hit,
    bool createAssembly
) {
    if (!hit || !hit->hit)
        return false;

    int64_t targetX = hit->x + hit->normalX;
    int64_t targetY = hit->y + hit->normalY;
    int64_t targetZ = hit->z + hit->normalZ;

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

            if (!source || !b3Body_IsValid(source->physicsBody))
                return false;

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

            // Transform the adjacent voxel's center into world space.
            vec3 localCenter = {
                (float)targetX + 0.5f,
                (float)targetY + 0.5f,
                (float)targetZ + 0.5f
            };

            vec3 worldCenter;
            glm_quat_rotatev(rotation, localCenter, worldCenter);

            worldCenter[0] += (float)bodyTransform.p.x;
            worldCenter[1] += (float)bodyTransform.p.y;
            worldCenter[2] += (float)bodyTransform.p.z;

            // New assemblies use an identity orientation, so position
            // their unit block by its center rather than its local origin.
            assemblyPosition[0] = worldCenter[0] - 0.5f;
            assemblyPosition[1] = worldCenter[1] - 0.5f;
            assemblyPosition[2] = worldCenter[2] - 0.5f;
        }

        VoxelAssembly *assembly = voxelWorldCreateAssembly(&theWorld);

        if (!assembly)
            return false;

        assembly->position = (b3Pos) {
            assemblyPosition[0],
            assemblyPosition[1],
            assemblyPosition[2]
        };

        if (!voxelAssemblySetBlock(
            assembly, 0, 0, 0, selectedBlockType
        )) {
            voxelWorldRemoveAssembly(&theWorld, assembly->id);
            return false;
        }

        if (!voxelWorldRebuildDirtyAssemblies(&theWorld)) {
            voxelWorldRemoveAssembly(&theWorld, assembly->id);
            return false;
        }

        return true;
    }

    if (hit->source == VOXEL_SOURCE_TERRAIN) {
        return setTerrainBlock(
            targetX,
            targetY,
            targetZ,
            selectedBlockType
        );
    }

    if (hit->source == VOXEL_SOURCE_ASSEMBLY) {
        VoxelAssembly *assembly = voxelWorldFindAssembly(
            &theWorld,
            hit->assemblyId
        );

        if (!assembly)
            return false;

        if (!voxelAssemblySetBlock(
            assembly,
            targetX,
            targetY,
            targetZ,
            selectedBlockType
        )) {
            return false;
        }

        return voxelWorldRebuildDirtyAssemblies(&theWorld);
    }

    return false;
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

    SDL_HideCursor();
    SDL_SetWindowRelativeMouseMode(gameWindow, true);
    SDL_CaptureMouse(true);

    camera.controlEnabled = true;
}

static void gameUnload(void) {
    SDL_ShowCursor();
    SDL_SetWindowRelativeMouseMode(gameWindow, false);
    SDL_CaptureMouse(false);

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

    destroyPhysicsTestScene();
    physicsDestroy();

    gameSceneList[MAIN_MENU].load();
}

static void setupLoad(void) {
    setScene(LOADING);

    SDL_Log("Loading...");

    loadingScreenDoc = loadRmlDoc(
        "./resources/gui/loading_screen.rml"
    );

    setRmlDocDisplay(loadingScreenDoc, true);

    if (!physicsInit()) {
        SDL_Log("Failed to initialize physics.");
        return;
    }

    if (!createPhysicsTestScene()) {
        SDL_Log("Physics test scene initialization failed.");
    }

    if (!voxelWorldInit(&theWorld)) {
        SDL_Log("Failed to initialize voxel world.");
        return;
    }

    theWorldInitialized = true;

    islandAssemblies = IslandAssemblyMap_init();
    islandAssembliesInitialized = true;

    ensureTerrainAroundCamera();

    camera.position[1] = 4.0f;

    lastTerrainCenterX = INT64_MIN;
    lastTerrainCenterY = INT64_MIN;
    lastTerrainCenterZ = INT64_MIN;

    gameSceneList[LOADING].unload();
    gameSceneList[INGAME].load();
}

static void setupUnload(void) {
    setRmlDocDisplay(loadingScreenDoc, false);

    unloadRmlDoc(loadingScreenDoc);
    loadingScreenDoc = NULL;
}

// --------------------------------------------------
// Rendering
// --------------------------------------------------

static void gameRender(void) {
    if (!theWorldInitialized)
        return;

    // Generate nearby terrain and islands before rendering them.
    ensureTerrainAroundCamera();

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
            0,
            transform,
            NULL
        );

        renderPhysicsTestBody(
            physicsTestBodies[0],
            &physicsTestMeshes[1],
            NULL
        );

        renderPhysicsTestBody(
            physicsTestBodies[1],
            &physicsTestMeshes[2],
            NULL
        );

        renderPhysicsTestBody(
            physicsTestBodies[2],
            &physicsTestMeshes[3],
            NULL
        );

        for (int i = 0; i < thrownCubeCount; ++i) {
            renderPhysicsTestBody(
                thrownCubes[i],
                &physicsTestMeshes[4],
                &testTexture
            );
        }
    }

    // Render moving assemblies independently of terrain corners.
    for (c_each(it, AssemblyMap, theWorld.assemblies)) {
        VoxelAssembly *assembly = it.ref->second;
        renderVoxelAssembly(assembly);
    }

    vec3 rotation = { 0.0f, 0.0f, 0.0f };
    vec3 scale = { 1.0f, 1.0f, 1.0f };

    mat4 transform;

    // Render static terrain corners.
    for (c_each(it, DistrictMap, theWorld.districts)) {
        District *district = it.ref->second;

        for (c_each(cit, CornerMap, district->corners)) {
            Corner *corner = cit.ref->second;

            if (!corner || corner->mesh.indexCount == 0)
                continue;

            vec3 position;

            getCornerWorldPosition(
                district,
                corner,
                position
            );

            if (!cornerInFrustum(position))
                continue;

            transformMesh(
                transform,
                position,
                rotation,
                scale
            );

            rendererDrawMesh(
                &corner->gpuMesh,
                basicProgram,
                0,
                transform,
                NULL
            );
        }
    }
}

// --------------------------------------------------
// Input and ticking
// --------------------------------------------------

static void tickMainMenu(void *_event) {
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

static void tickLoadingScreen(void *_event) {
    (void)_event;
}

static void tickGame(void *_event) {
    SDL_Event *event = (SDL_Event*)_event;

    vec3 camPos = { 0 };

    const bool *keys = SDL_GetKeyboardState(NULL);

    if (keys[SDL_SCANCODE_W]) glm_vec3_add(camPos, camera.direction, camPos);
    if (keys[SDL_SCANCODE_S]) glm_vec3_sub(camPos, camera.direction, camPos);
    if (keys[SDL_SCANCODE_A]) glm_vec3_sub(camPos, camera.right, camPos);
    if (keys[SDL_SCANCODE_D]) glm_vec3_add(camPos, camera.right, camPos);
    if (keys[SDL_SCANCODE_SPACE]) camPos[1] += 1.0f;
    if (keys[SDL_SCANCODE_LCTRL] || keys[SDL_SCANCODE_RCTRL]) camPos[1] -= 1.0f;

    switch (event->type) {
        case SDL_EVENT_QUIT:
            gameIsRunning = false;
            break;

        case SDL_EVENT_KEY_DOWN:
            if (event->key.key == SDLK_ESCAPE)
                gameIsRunning = false;
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            const bool *keys = SDL_GetKeyboardState(NULL);

            if (event->button.button == SDL_BUTTON_LEFT &&
                (keys[SDL_SCANCODE_LSHIFT] ||
                keys[SDL_SCANCODE_RSHIFT])) {
                throwCubeFromCamera();
                break;
            }

            VoxelRayHit hit;

            if (!raycastVoxelWorld(&hit))
                break;

            if (event->button.button == SDL_BUTTON_RIGHT) {
                bool altHeld =
                    keys[SDL_SCANCODE_LALT] ||
                    keys[SDL_SCANCODE_RALT];

                if (!placeTargetedBlock(&hit, altHeld))
                    SDL_Log("Could not place block.");
            }
            else if (event->button.button == SDL_BUTTON_LEFT) {
                if (!breakTargetedBlock(&hit))
                    SDL_Log("Could not break block.");
            }

            break;
        case SDL_EVENT_MOUSE_WHEEL:
            int direction = event->wheel.y > 0.0f ? 1 : -1;

            int blockCount = BLOCK_TYPE_COUNT - 1;

            int selected = (int)selectedBlockType - 1;
            selected = (selected + direction + blockCount) % blockCount;

            selectedBlockType = (BlockType)(selected + 1);

            SDL_Log("Selected block type: %d", selectedBlockType);

        break;
        case SDL_EVENT_MOUSE_MOTION: {
            vec2 pos = {
                event->motion.x,
                event->motion.y
            };

            mouse.delta[0] = mathshortClampFloat(
                event->motion.xrel,
                -100.0f,
                100.0f
            );

            mouse.delta[1] = mathshortClampFloat(
                event->motion.yrel,
                -100.0f,
                100.0f
            );

            glm_vec2_copy(pos, mouse.position);

            break;
        }
    }

    if (glm_vec3_norm(camPos) > 0.0f)
        glm_vec3_normalize(camPos);

    tickCamera(camPos, 0.0f);
}

void setupScenes(void) {
    gameSceneList[MAIN_MENU].load = mainMenuLoad;
    gameSceneList[MAIN_MENU].unload = mainMenuUnload;
    gameSceneList[MAIN_MENU].tick = tickMainMenu;

    gameSceneList[LOADING].load = setupLoad;
    gameSceneList[LOADING].unload = setupUnload;
    gameSceneList[LOADING].tick = tickLoadingScreen;

    gameSceneList[INGAME].load = gameLoad;
    gameSceneList[INGAME].render = gameRender;
    gameSceneList[INGAME].unload = gameUnload;
    gameSceneList[INGAME].tick = tickGame;
}
