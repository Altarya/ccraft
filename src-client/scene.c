#include "scene.h"

#include "gui.h"
#include "renderer.h"
#include "voxelWorld.h"
#include "district.h"
#include "corner.h"
#include "physics.h"
#include "window.h"

gameStateList gameState = 0;
gameScene gameSceneList[3] = {0};

static VoxelWorld testWorld;
static bool testWorldInitialized = false;

static void *loadingScreenDoc = NULL;

static int64_t lastTerrainCenterX = INT64_MIN;
static int64_t lastTerrainCenterY = INT64_MIN;
static int64_t lastTerrainCenterZ = INT64_MIN;

// Physics test scene
static b3BodyId physicsTestPlatformBody = {0};
static b3BodyId physicsTestBodies[3] = {0};
static GPUMesh physicsTestMeshes[5];

static bool physicsTestMeshReady[5] = { false };
static bool physicsTestSceneInitialized = false;

static vec3 physicsTestPlatformPosition = { 0.0f, 0.0f, 0.0f };

#define MAX_THROWN_CUBES 64

static b3BodyId thrownCubes[MAX_THROWN_CUBES] = {0};
static int thrownCubeCount = 0;

static void destroyPhysicsTestScene() {
    if (b3Body_IsValid(physicsTestBodies[0]))
        physicsDestroyBody(physicsTestBodies[0]);

    if (b3Body_IsValid(physicsTestBodies[1]))
        physicsDestroyBody(physicsTestBodies[1]);

    if (b3Body_IsValid(physicsTestBodies[2]))
        physicsDestroyBody(physicsTestBodies[2]);

    if (b3Body_IsValid(physicsTestPlatformBody))
        physicsDestroyBody(physicsTestPlatformBody);

    for (int i = 0; i < 5; ++i) {
        if (physicsTestMeshReady[i]) {
            rendererDestroyMesh(&physicsTestMeshes[i]);
            physicsTestMeshReady[i] = false;
        }
    }

    for (int i = 0; i < 3; ++i)
        physicsTestBodies[i] = b3_nullBodyId;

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

static bool createPhysicsTestScene() {
    if (physicsTestSceneInitialized)
        return true;

    physicsTestPlatformBody = b3_nullBodyId;

    for (int i = 0; i < 3; ++i)
        physicsTestBodies[i] = b3_nullBodyId;

    /*
     * Calculate a horizontal forward direction.
     * The platform should remain horizontal regardless
     * of where the camera is looking vertically.
     */
    vec3 forward = {
        camera.direction[0],
        0.0f,
        camera.direction[2]
    };

    if (glm_vec3_norm(forward) < 0.001f) {
        glm_vec3_copy((vec3){ 0.0f, 0.0f, -1.0f}, forward);
    }

    glm_vec3_normalize(forward);

    vec3 right = {
        -forward[2],
        0.0f,
        forward[0]
    };

    /*
     * Platform position.
     */
    glm_vec3_scale(forward, 7.0f, physicsTestPlatformPosition);
    glm_vec3_add(
        physicsTestPlatformPosition,
        camera.position,
        physicsTestPlatformPosition
    );

    // Place the platform below the camera's spawn height.
    physicsTestPlatformPosition[1] = camera.position[1] + 2.5f;

    const float platformWidth = 10.0f;
    const float platformDepth = 8.0f;

    /*
     * Create the visible pink platform.
     */
    Mesh platform = primitivePlane(
        platformWidth,
        platformDepth,
        (vec4){ 1.0f, 0.15f, 0.65f, 1.0f }
    );

    if (!uploadPhysicsTestMesh(0, &platform))
        goto fail;

    /*
     * Create the static physics platform.
     *
     * physicsCreateStaticPlane expects the position of
     * the upper surface, matching the graphical plane.
     */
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

    /*
     * Calculate the three object positions.
     */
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

    if (!b3Body_IsValid(physicsTestBodies[0])) goto fail;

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

    if (!b3Body_IsValid(physicsTestBodies[1])) goto fail;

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

    if (!b3Body_IsValid(physicsTestBodies[2])) goto fail;

    /*
     * Upload the graphical objects.
     */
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

static void throwCubeFromCamera() {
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

static bool rebuildTerrainCornerCollision(Corner *corner, int64_t globalCornerX, int64_t globalCornerY, int64_t globalCornerZ) {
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

/*
 * Returns true if an axis-aligned corner intersects the camera frustum.
 *
 * Assumes frustum planes point inward, with points inside the
 * frustum having a non-negative signed distance.
 */
static bool cornerInFrustum(const vec3 position) {
    const float halfSize = CORNER_SIZE * 0.5f;

    // Corner bounding-box center.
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

/*
 * Number of corners to generate in each horizontal direction
 * around the camera.
 */
#define TERRAIN_RENDER_DISTANCE 16

/*
 * The terrain surface is at block Y = -1.
 * Y = -1       grass
 * Y = -2..-4   dirt
 * Y <= -5      stone
 */
#define TERRAIN_SURFACE_Y (-1)
#define TERRAIN_DIRT_DEPTH 3

static void setScene(gameStateList _scene) {
    gameState = _scene;
}

/*
 * Signed floor division.
 *
 * C integer division truncates toward zero, which is incorrect
 * for negative world coordinates.
 */
static int64_t floorDiv32(int64_t value) {
    int64_t quotient = value / 32;
    int64_t remainder = value % 32;

    if (remainder < 0)
        --quotient;

    return quotient;
}

/*
 * Returns a coordinate in the range [0, 31].
 */
static uint8_t positiveMod32(int64_t value) {
    int64_t remainder = value % 32;

    if (remainder < 0)
        remainder += 32;

    return (uint8_t)remainder;
}

/*
 * Generate the terrain contents of a corner.
 *
 * We populate the padding too. Since this test terrain is flat
 * and horizontally uniform, its neighbouring blocks can be
 * calculated without looking up other corners.
 */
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

static Corner *ensureCorner(int64_t globalCornerX, int64_t globalCornerY, int64_t globalCornerZ, bool *created) {
    if (created) *created = false;

    int64_t districtX = floorDiv32(globalCornerX);
    int64_t districtY = floorDiv32(globalCornerY);
    int64_t districtZ = floorDiv32(globalCornerZ);

    uint8_t localX = positiveMod32(globalCornerX);
    uint8_t localY = positiveMod32(globalCornerY);
    uint8_t localZ = positiveMod32(globalCornerZ);

    District *district = voxelWorldFindDistrict(
        &testWorld, districtX, districtY, districtZ
    );

    if (!district) {
        if (!voxelWorldAddDistrict(
            &testWorld, districtX, districtY, districtZ
        )) {
            district = voxelWorldFindDistrict(
                &testWorld, districtX, districtY, districtZ
            );

            if (!district)
                return NULL;
        }
        else {
            district = voxelWorldFindDistrict(
                &testWorld, districtX, districtY, districtZ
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

static void unloadDistantTerrainCorners(int64_t centerX, int64_t centerY, int64_t centerZ) {
    const int64_t minX = centerX - TERRAIN_RENDER_DISTANCE;
    const int64_t maxX = centerX + TERRAIN_RENDER_DISTANCE;
    const int64_t minY = centerY - TERRAIN_RENDER_DISTANCE;
    const int64_t maxY = centerY + TERRAIN_RENDER_DISTANCE;
    const int64_t minZ = centerZ - TERRAIN_RENDER_DISTANCE;
    const int64_t maxZ = centerZ + TERRAIN_RENDER_DISTANCE;

    DistrictMap_iter dit = DistrictMap_begin(&testWorld.districts);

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
                &testWorld,
                district->x,
                district->y,
                district->z
            );
        }

        dit = next;
    }
}

/*
 * Ensure a terrain corner exists at the supplied global corner
 * coordinates.
 */
static Corner *ensureTerrainCorner(int64_t globalCornerX, int64_t globalCornerY, int64_t globalCornerZ) {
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
        rebuildTerrainCornerCollision(corner, globalCornerX, globalCornerY, globalCornerZ);
    }

    return corner;
}

static uint64_t mixHash(uint64_t value) {
    value ^= value >> 30;
    value *= UINT64_C(0xbf58476d1ce4e5b9);
    value ^= value >> 27;
    value *= UINT64_C(0x94d049bb133111eb);
    value ^= value >> 31;

    return value;
}

static uint64_t islandHash(int64_t x, int64_t z) {
    uint64_t hx = mixHash((uint64_t)x + UINT64_C(0x9e3779b97f4a7c15));
    uint64_t hz = mixHash((uint64_t)z + UINT64_C(0x6a09e667f3bcc909));

    return mixHash(hx ^ hz);
}

static void generateFloatingIsland(Corner *corner) {
    const float centerX = 16.0f;
    const float centerY = 16.0f;
    const float centerZ = 16.0f;

    const float radiusX = 10.0f;
    const float radiusY = 5.0f;
    const float radiusZ = 10.0f;

    SDL_memset(corner->blocks, BLOCK_AIR, sizeof(corner->blocks));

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
                uint8_t blockType;

                if (y == top)
                    blockType = BLOCK_GRASS;
                else if (y >= top - TERRAIN_DIRT_DEPTH)
                    blockType = BLOCK_DIRT;
                else
                    blockType = BLOCK_STONE;

                corner->blocks[CORNER_BLOCK_INDEX(x, y, z)] = blockType;
            }

            // Cloud layer beneath the island.
            int cloudY = bottom - 1;

            if (cloudY >= 0 && cloudY < CORNER_SIZE) {
                corner->blocks[CORNER_BLOCK_INDEX(x, cloudY, z)] = BLOCK_CLOUD;
            }
        }
    }

    corner->hasBlocks = true;
    corner->dirty = true;
    corner->collisionDirty = true;
}

/*
 * Generate a square of terrain corners around the camera.
 *
 * Only the horizontal coordinates change. The terrain occupies
 * the corner layer immediately below the surface.
 */
static void ensureTerrainAroundCamera(void) {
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

            // Generate the surface terrain if it is within range.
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

            bool created = false;

            Corner *corner = ensureCorner(
                x, islandY, z, &created
            );

            if (!corner)
                continue;

            if (created)
                generateFloatingIsland(corner);

            if (corner->dirty) {
                if (!voxelRebuildCorner(corner)) {
                    SDL_Log(
                        "Failed to rebuild island corner (%lld, %lld, %lld)",
                        (long long)x,
                        (long long)islandY,
                        (long long)z
                    );

                    continue;
                }

                corner->collisionDirty = true;
            }

            rebuildTerrainCornerCollision(
                corner,
                x,
                islandY,
                z
            );
        }
    }

    unloadDistantTerrainCorners(centerX, centerY, centerZ);
}

/*
 * Calculate a corner's world-space origin.
 *
 * Corner coordinates are local to a district, so the district
 * coordinates must be included.
 */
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

static void renderPhysicsTestBody(b3BodyId bodyId, const GPUMesh *mesh, GPUTexture *tex) {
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

static void mainMenuLoad() {
    setScene(MAIN_MENU);
    showMainMenu();
}

static void mainMenuUnload() {
    closeMainMenu();
}

static void gameLoad() {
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

    if (testWorldInitialized) {
        voxelWorldDestroy(&testWorld);
        testWorldInitialized = false;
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

    if (!voxelWorldInit(&testWorld)) {
        SDL_Log("Failed to initialize voxel world.");
        return;
    }

    testWorldInitialized = true;

    /*
     * Generate the initial terrain around the camera.
     */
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

static void gameRender(void) {
    if (!testWorldInitialized)
        return;

    if (physicsTestSceneInitialized) {
        // Draw the platform.
        vec3 rotation = { 0.0f, 0.0f, 0.0f };
        vec3 scale = { 1.0f, 1.0f, 1.0f };

        mat4 transform;

        transformMesh(
            transform,
            physicsTestPlatformPosition,
            rotation,
            scale
        );

        rendererDrawMesh(&physicsTestMeshes[0], basicProgram, 0, transform, NULL);

        // Draw the dynamic bodies.
        renderPhysicsTestBody(physicsTestBodies[0], &physicsTestMeshes[1], NULL);
        renderPhysicsTestBody(physicsTestBodies[1], &physicsTestMeshes[2], NULL);
        renderPhysicsTestBody(physicsTestBodies[2], &physicsTestMeshes[3], NULL);

        for (int i = 0; i < thrownCubeCount; ++i) {
            renderPhysicsTestBody(thrownCubes[i], &physicsTestMeshes[4], &testTexture);
        }
    }

    /*
     * Generate more terrain as the camera explores.
     */
    ensureTerrainAroundCamera();

    vec3 rotation = { 0.0f, 0.0f, 0.0f };
    vec3 scale = { 1.0f, 1.0f, 1.0f };

    mat4 transform;

    /*
     * Iterate every district and its corners.
     */
    for (c_each(it, DistrictMap, testWorld.districts)) {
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
            if (event->button.button == SDL_BUTTON_LEFT) {
                const bool *keys = SDL_GetKeyboardState(NULL);
                if (keys[SDL_SCANCODE_LSHIFT])
                    throwCubeFromCamera();
            }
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

    if (glm_vec3_norm(camPos) > 0.0f) {
        glm_vec3_normalize(camPos);
        glm_vec3_scale(camPos, 5.0f, camPos);
    }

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