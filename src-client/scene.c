#include "scene.h"

#include "gui.h"
#include "voxelWorld.h"
#include "district.h"
#include "corner.h"

gameStateList gameState = 0;
gameScene gameSceneList[3] = {0};

static VoxelWorld testWorld;
static bool testWorldInitialized = false;

static void *loadingScreenDoc = NULL;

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
static void generateTerrainCorner(
    Corner *corner,
    int64_t globalCornerY
) {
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

    corner->dirty = true;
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

            if (outside) {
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
static Corner *ensureTerrainCorner(
    int64_t globalCornerX,
    int64_t globalCornerY,
    int64_t globalCornerZ
) {
    int64_t districtX = floorDiv32(globalCornerX);
    int64_t districtY = floorDiv32(globalCornerY);
    int64_t districtZ = floorDiv32(globalCornerZ);

    uint8_t localX = positiveMod32(globalCornerX);
    uint8_t localY = positiveMod32(globalCornerY);
    uint8_t localZ = positiveMod32(globalCornerZ);

    District *district = voxelWorldFindDistrict(
        &testWorld,
        districtX,
        districtY,
        districtZ
    );

    if (!district) {
        if (!voxelWorldAddDistrict(
            &testWorld,
            districtX,
            districtY,
            districtZ
        )) {
            /*
             * AddDistrict returns false if the district already
             * exists, so check again before treating this as an
             * allocation failure.
             */
            district = voxelWorldFindDistrict(
                &testWorld,
                districtX,
                districtY,
                districtZ
            );

            if (!district)
                return NULL;
        }
        else {
            district = voxelWorldFindDistrict(
                &testWorld,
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
        }

        if (!corner)
            return NULL;

        generateTerrainCorner(corner, globalCornerY);
    }

    if (corner->dirty) {
        if (!voxelRebuildCorner(corner)) {
            SDL_Log(
                "Failed to rebuild terrain corner (%lld, %lld, %lld)",
                (long long)globalCornerX,
                (long long)globalCornerY,
                (long long)globalCornerZ
            );
        }
    }

    return corner;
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

    static int64_t previousCenterY = INT64_MIN;

    if (centerY != previousCenterY) {
        SDL_Log(
            "Camera corner Y: %lld | Vertical range: %lld to %lld | Ground corner: -1",
            (long long)centerY,
            (long long)(centerY - TERRAIN_RENDER_DISTANCE),
            (long long)(centerY + TERRAIN_RENDER_DISTANCE)
        );

        previousCenterY = centerY;
    }

    const int64_t minX = centerX - TERRAIN_RENDER_DISTANCE;
    const int64_t maxX = centerX + TERRAIN_RENDER_DISTANCE;
    const int64_t minY = centerY - TERRAIN_RENDER_DISTANCE;
    const int64_t maxY = centerY + TERRAIN_RENDER_DISTANCE;
    const int64_t minZ = centerZ - TERRAIN_RENDER_DISTANCE;
    const int64_t maxZ = centerZ + TERRAIN_RENDER_DISTANCE;

    for (int64_t x = minX; x <= maxX; ++x) {
        for (int64_t y = minY; y <= maxY; ++y) {
            for (int64_t z = minZ; z <= maxZ; ++z) {
                ensureTerrainCorner(x, y, z);
            }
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

    if (testWorldInitialized) {
        voxelWorldDestroy(&testWorld);
        testWorldInitialized = false;
    }
}

static void setupLoad(void) {
    setScene(LOADING);

    SDL_Log("Loading...");

    loadingScreenDoc = loadRmlDoc(
        "./resources/gui/loading_screen.rml"
    );

    setRmlDocDisplay(loadingScreenDoc, true);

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

    switch (event->type) {
        case SDL_EVENT_QUIT:
            gameIsRunning = false;
            break;

        case SDL_EVENT_KEY_DOWN:
            if (event->key.key == SDLK_W) camPos[2] += 5.0f;
            if (event->key.key == SDLK_A) camPos[0] -= 5.0f;
            if (event->key.key == SDLK_S) camPos[2] -= 5.0f;
            if (event->key.key == SDLK_D) camPos[0] += 5.0f;
            if (event->key.key == SDLK_SPACE) camPos[1] += 5.0f;
            if (event->key.key == SDLK_LCTRL) camPos[1] -= 5.0f;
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