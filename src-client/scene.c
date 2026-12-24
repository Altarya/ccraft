#include "scene.h"

#include "debug.h"
#include "gui.h"
#include "luaengine.h"
#include "portal_interaction.h"
#include "renderer.h"
#include "sound.h"
#include "voxelWorld.h"
#include "player.h"
#include "window.h"
#include "selection.h"
#include "voxel_interaction.h"
#include "voxel_atlas.h"
#include "fluid_sim.h"
#include "cloudCover.h"
#include "camera.h"
#include "terrain.h"
#include "worldWorldRenderer.h"
#include "portal_renderer.h"
#include "player_controller.h"

gameStateList gameState = 0;
gameScene gameSceneList[3] = {0};
bool loadingFailed = false;

static VoxelSelection voxelSelection;
static VoxelRayHit hit = {0};

static void *loadingScreenDoc = NULL;
static void *HUDDoc = NULL;

void sceneRenderWorldPass(
    bgfx_view_id_t view,
    const struct Camera *renderCamera
);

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

static void setScene(gameStateList _scene) {
    gameState = _scene;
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

    createTestPortalPair();

    if (!portalRendererInit())
        SDL_Log("Portal rendering initialization failed.");

    playerControllerInit();
}

static void gameUnload(void) {
    playerControllerReset();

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

    physicsTestSceneDestroy();
    portalRendererShutdown();
    portalInteractionReset();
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

    if (!physicsTestSceneCreate())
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

void sceneRenderWorldPass(
    bgfx_view_id_t view,
    const struct Camera *renderCamera
) {
    if (!theWorldInitialized || !renderCamera)
        return;

    physicsTestSceneRender(view);
    worldRendererRender(view, renderCamera);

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
    if (voxelInteractionRaycast(&hit)) {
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

    portalRendererRenderSplitObjects();

    cloudCoverRender();

    portalRendererRender();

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

static void inputGame(void *_event)
{
    if (!_event)
        return;

    SDL_Event *event = (SDL_Event *)_event;

    playerControllerHandleInput(event);

    switch (event->type) {
        case SDL_EVENT_QUIT:
            terrainGenEnabled = false;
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

                if (voxelInteractionRaycast(&portalHit)) {
                    bool portalA =
                        event->button.button == SDL_BUTTON_LEFT;

                    if (!portalInteractionPlaceTestPortal(&portalHit, portalA)) {
                        SDL_Log("Could not place portal.");
                    }
                }

                break;
            }

            if (
                event->button.button == SDL_BUTTON_LEFT && shiftHeld
            ) {
                physicsTestSceneThrowCube();
                break;
            }

            VoxelRayHit blockHit;

            if (!voxelInteractionRaycast(&blockHit))
                break;

            if (event->button.button == SDL_BUTTON_RIGHT) {

                if (!voxelInteractionPlace(&blockHit, shiftHeld))
                    SDL_Log("Could not place block.");
            }
            else if (event->button.button == SDL_BUTTON_LEFT) {
                if (!voxelInteractionBreak(&blockHit))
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
    float dt = (float)frameDelta / 1000000000.0f;
    playerControllerUpdate(dt);

    fluidSimulationUpdate(&theWorld, dt);
    terrainProcessFluidMeshUpdates();

    cloudCoverUpdate(dt);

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