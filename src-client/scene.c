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
#include "voxel_interaction.h"
#include "voxel_atlas.h"
#include "fluid_sim.h"
#include "cloudCover.h"
#include "portal.h"
#include "camera.h"
#include "terrain.h"
#include "worldWorldRenderer.h"
#include "portal_renderer.h"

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

static PortalId testPortalA = PORTAL_NULL_ID;
static PortalId testPortalB = PORTAL_NULL_ID;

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

    if (!portalRendererInit())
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

    physicsTestSceneDestroy();
    portalRendererShutdown();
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

                if (voxelInteractionRaycast(&portalHit)) {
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
    terrainProcessFluidMeshUpdates();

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