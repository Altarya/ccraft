#include "scene.h"

#include "gui.h"
#include "corner.h"

gameStateList gameState = 0;
gameScene gameSceneList[3] = {0};

Corner *testCorner;

static void *loadingScreenDoc = NULL;

static void setScene(gameStateList _scene) {
    gameState = _scene;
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
    SDL_Log("Stub");
}

static void gameUnload() {
    SDL_Log("Stub");
}

static void setupLoad() {
    setScene(LOADING);
    SDL_Log("Loading...");

    loadingScreenDoc = loadRmlDoc("./resources/gui/loading_screen.rml");
    setRmlDocDisplay(loadingScreenDoc, true);

    testCorner = voxelCornerInit();

    testCorner->x = 0;
    testCorner->y = 0;
    testCorner->z = 0;

    Corner *corn = testCorner;

    for (int z = 0; z < 8; ++z) {
        for (int x = 0; x < 8; ++x) {

            for (int y = 0; y < 3; ++y) {
                int index = CORNER_BLOCK_INDEX(
                    x,
                    y,
                    z
                );

                testCorner->blocks[index] =
                    (y == 2) ? BLOCK_GRASS : BLOCK_DIRT;
            }
        }
    }

    testCorner->blocks[0] = BLOCK_STONE;

    voxelRebuildCorner(testCorner);

    gameSceneList[LOADING].unload();
    gameSceneList[INGAME].load();
}

static void setupUnload() {
    setRmlDocDisplay(loadingScreenDoc, false);

    unloadRmlDoc(loadingScreenDoc);
}

static void gameRender() {
    vec3 position = {
        testCorner->x * CORNER_SIZE,
        testCorner->y * CORNER_SIZE,
        testCorner->z * CORNER_SIZE
    };

    vec3 rotation = { 0.0f, 0.0f, 0.0f };
    vec3 scale = { 1.0f, 1.0f, 1.0f };

    mat4 transform;

    transformMesh(transform, position, rotation, scale);

    if (testCorner->mesh.indexCount > 0) {
        rendererDrawMesh(
            &testCorner->gpuMesh,
            basicProgram,
            0,
            transform,
            NULL
        );
    }
}

void setupScenes() {
    gameSceneList[MAIN_MENU].load = mainMenuLoad;
    gameSceneList[MAIN_MENU].unload = mainMenuUnload;
    gameSceneList[LOADING].load = setupLoad;
    gameSceneList[LOADING].unload = setupUnload;
    gameSceneList[INGAME].load = gameLoad;
    gameSceneList[INGAME].render = gameRender;
    gameSceneList[INGAME].unload = gameUnload;
}