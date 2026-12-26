#include "scene.h"
#include "voxelWorld.h"
#include "voxel_geometry.h"
#include "window.h"
#include "debug.h"
#include "gui.h"
#include "camera.h"
#include "renderer.h"
#include "luaengine.h"
#include "sound.h"
#include "xxhashtable.h"
#include "voxel_atlas.h"
#include "definition_loader.h"

void *RmlRender;

int SDLCALL tickThread(void *userdata) {
    while (gameIsRunning) {
        SDL_Time sdl_now = 0;
        SDL_GetCurrentTime(&sdl_now);
        uint64_t now = (uint64_t)sdl_now;
        while (now - last >= nanosecondsPerTick) {
            ticks++;

            //gameSceneList[gameState].tick();

            tickTime -= nanosecondsPerTick;

            last = now;
        }
    }
    return 0;
}

int main(int32_t _argc, char** _argv) {

    hmap_xxhash map = hmap_xxhash_init();

    UUID4_STATE_T uuidState = uuid4_seed_string("lesbian");
    worldSeed = uuidState;
    srand(worldSeed);

    char* a = "a";
    char* b = "b";
    char* c = "c";

    hashEntry a_e = newHashEntry(a, &uuidState);
    hashEntry b_e = newHashEntry(b, &uuidState);
    hashEntry c_e = newHashEntry(c, &uuidState);

    hmap_xxhash_put(&map, a_e.key, a_e);
    hmap_xxhash_put(&map, b_e.key, b_e);
    hmap_xxhash_put(&map, c_e.key, c_e);

    char *res = (char *)hmap_xxhash_get(&map, a_e.key)->second.value;

    if (!SDLInit(&gameWindow, &sdl_init, "ccraft", 1280, 720, 0)) {
        testPrint("Main SDL window Initialised");
    }

    if (sdl_init) {
        audioSystemInit();

        beep = loadSound("./resources/sounds/beep.ogg", false);
        boop = loadSound("./resources/sounds/boop.ogg", false);
        soundPlay(beep, 0.25f, false);
        soundPlay(boop, 0.25f, false);

        setup_bgfx(gameWindow, 1280, 720);
        windowSetAntialiasing(true);
        
        debugSetup();

        startLuaEngine();

        if (!definitionRegistryLoadDefaults(&voxelContentDefinitions)) {
            SDL_Log("Failed to load voxel content definitions.");
            definitionRegistryShutdown(&voxelContentDefinitions);
            SDL_Quit();
            return -1;
        }

        if (!voxelMaterialsInit(&voxelContentDefinitions)) {
            SDL_Log("Failed to initialize voxel materials.");
            definitionRegistryShutdown(&voxelContentDefinitions);
            SDL_Quit();
            return -1;
        }

        RmlRender = NULL;

        void* RmlContext = initRmlUi(&RmlRender, gameWindow, LuaVM.Lua);

        setupScenes();

        camera = createCamera(75.0f, frameDelta, 0.5f);

        SDL_Event event;

        SDL_FRect mouseRect;
        mouseRect.x = mouseRect.y = -1000; // ensure it's offscreen at startup
        mouseRect.w = mouseRect.h = 50;

        bgfx_set_view_clear(GAME_VIEW, BGFX_CLEAR_COLOR|BGFX_CLEAR_DEPTH, 0x00000000, 1.0f, 0);
        bgfx_set_view_clear(GAME_EFFECTS_VIEW, BGFX_CLEAR_COLOR|BGFX_CLEAR_DEPTH, 0x00000000, 1.0f, 0);
        bgfx_set_view_clear(GUI_VIEW, BGFX_CLEAR_COLOR|BGFX_CLEAR_DEPTH, 0x00000000, 1.0f, 0);

        bgfx_set_view_rect(GAME_VIEW, 0, 0, (uint16_t)1280, (uint16_t)720, 0.0f, 1.0f);
        bgfx_set_view_rect(GAME_EFFECTS_VIEW, 0, 0, (uint16_t)1280, (uint16_t)720, 0.0f, 1.0f);
        bgfx_set_view_mode(GAME_EFFECTS_VIEW, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_rect(GUI_VIEW, 0, 0, (uint16_t)1280, (uint16_t)720, 0.0f, 1.0f);
        bgfx_set_state(BGFX_STATE_WRITE_RGB|BGFX_STATE_WRITE_A|BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_INV_SRC_ALPHA), 0x000000ff);
        bgfx_set_view_mode(GUI_VIEW, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_frame_buffer(GUI_VIEW, (bgfx_frame_buffer_handle_t)BGFX_INVALID_HANDLE);
        bgfx_set_view_scissor(GUI_VIEW, 0, 0, 0, 0);

        rendererInit();

        rendererSetAffineTextureMapping(true);
        rendererSetUVPixelation(true);
        rendererSetPolygonJitter(true);

        /* Test Meshes */
        vec4 grey = {0.5f, 0.5f, 0.5f, 1.0f};
        vec4 white = {1.0f, 1.0f, 1.0f, 1.0f};
        vec4 red   = {0.5f, 0.0f, 0.0f, 1.0f};
        vec4 green = {0.0f, 0.5f, 0.0f, 1.0f};

        Mesh cubeCPU = primitiveCube(2.0f, white);

        // Sphere: radius 1, 32 segments, 16 rings
        Mesh sphereCPU = primitiveSphere(1.0f, 32, 16, red);

        // Plane: 10x10 units
        Mesh planeCPU = primitivePlane(10.0f, 10.0f, green);

        GPUMesh cubeGPU = {0};
        GPUMesh sphereGPU = {0};
        GPUMesh planeGPU = {0};
        rendererUploadMesh(&cubeGPU, &cubeCPU);
        rendererUploadMesh(&sphereGPU, &sphereCPU);
        rendererUploadMesh(&planeGPU, &planeCPU);
        primitiveDestroy(&cubeCPU);
        primitiveDestroy(&sphereCPU);
        primitiveDestroy(&planeCPU);

        vec3 cube_position = { 0.0f, 0.0f, 6.0f };
        vec3 plane_position = { 0.0f, -1.0f, 6.0f };
        vec3 sphere_position = { 0.0f, 2.0f, 6.0f };
        vec3 cube_rotation = { 0.0f, 0.0f, 0.0f };
        vec3 cube_scale    = { 1.0f, 1.0f, 1.0f };
        mat4 cube_transform;
        mat4 sphere_transform;
        mat4 plane_transform;

        rendererLoadTexture(&testTexture, "./resources/textures/test.png");

        if (!physicsInit()) {
            SDL_Log("Failed to initialize box3d.");
            return -1;
        }
        SDL_CreateThread(tickThread, "Tick Thread", NULL);

        while (gameIsRunning) {
            int width, height;
            SDL_GetWindowSizeInPixels(gameWindow, &width, &height);
            SDL_Time sdl_now = 0;
            SDL_GetCurrentTime(&sdl_now);
            uint64_t now = (uint64_t)sdl_now;
            frameDelta = now - lastFrame;
            if (frameDelta == 0) {
                frameDelta = 1;
            }
            frameDeltaMili = frameDelta/1000000.0;
            frameDeltaSec = frameDelta/1000000000.0;
            lastFrame = now;
            uint64_t resetTiming = now - lastSecond;
            if (resetTiming > 1000000000)
            {
                TPS = ticks;
                FPS = frames;
                ticks = 0;
                frames = 0;
                lastSecond = now;
                AUC = 0;
                CUC = 0;
            }
            tickTime = frameDelta + tickRemainder;
            frames++;

            while (SDL_PollEvent(&event)) {
                updateRmlUiInput(RmlContext, event);
                gameSceneList[gameState].input(&event);
            }
            gameSceneList[gameState].tick();

            bgfx_set_view_clear(GAME_VIEW, BGFX_CLEAR_COLOR|BGFX_CLEAR_DEPTH, 0x555555FF, 1.0f, 0);
            bgfx_set_view_clear(GAME_EFFECTS_VIEW, BGFX_CLEAR_NONE, 0x00000000, 1.0f, 0);
            bgfx_set_view_clear(GUI_VIEW, BGFX_CLEAR_DEPTH, 0x00000000, 1.0f, 0);

            bgfx_set_view_rect(GAME_VIEW, 0, 0, (uint16_t)width, (uint16_t)height, 0.0f, 1.0f);
            bgfx_set_view_rect(GAME_EFFECTS_VIEW, 0, 0, (uint16_t)width, (uint16_t)height, 0.0f, 1.0f);
            bgfx_set_view_rect(GUI_VIEW, 0, 0, (uint16_t)width, (uint16_t)height, 0.0f, 1.0f);

            switch(gameState) {
                case MAIN_MENU:
                    transformMesh(cube_transform, cube_position, cube_rotation, cube_scale);
                    transformMesh(sphere_transform, sphere_position, cube_rotation, cube_scale);
                    transformMesh(plane_transform, plane_position, cube_rotation, cube_scale);

                    rendererDrawMesh(&cubeGPU, basicProgram, GAME_VIEW, cube_transform, &testTexture);
                    rendererDrawMesh(&sphereGPU, basicProgram, GAME_VIEW, sphere_transform, NULL);
                    rendererDrawMesh(&planeGPU, basicProgram, GAME_VIEW, plane_transform, NULL);

                    gameSceneList[MAIN_MENU].render();
                break;

                case LOADING:
                    glm_vec3_add(cube_rotation, (float[3]){0.0f, -0.005f, 0.0f}, cube_rotation);
                    transformMesh(cube_transform, cube_position, cube_rotation, cube_scale);
                    rendererDrawMesh(&cubeGPU, basicProgram, GAME_VIEW, cube_transform, &testTexture);
                    gameSceneList[LOADING].render();
                break;

                case INGAME:
                    updateCamera(&camera, frameDelta, width, height);
                    updateEffectsView();
                    voxelWorldProcessDirtyAssemblies(&theWorld, 4);
                    physicsUpdate((float)frameDelta/1000000000.0f);
                    gameSceneList[INGAME].render();
                break;
            }

            rendererGeometryPatch((uint16_t)width, (uint16_t)height);

            bgfx_touch(GAME_VIEW);
            bgfx_touch(GAME_EFFECTS_VIEW);
            bgfx_touch(GUI_VIEW);

            bgfx_set_view_transform(GAME_VIEW, &camera.view[0][0], &camera.proj[0][0]);
            bgfx_set_view_transform(GUI_VIEW, &camera.hud[0][0], &camera.hudproj[0][0]);

            debugLoop();

            updateRmlUi(RmlContext);

            bgfx_frame(0);

            mouse.delta[0] = 0.0f;
            mouse.delta[1] = 0.0f;
        }

        shutdownRml();

        rendererDestroyMesh(&cubeGPU);
        rendererDestroyMesh(&sphereGPU);
        rendererDestroyMesh(&planeGPU);
        rendererDestroyTexture(&testTexture);
        voxelAtlasShutdown();
        voxelMaterialsShutdown();
        definitionRegistryShutdown(&voxelContentDefinitions);

        rendererShutdown();
        bgfx_shutdown();
        soundFreeAll();
        audioSystemShutdown();
        SDL_DestroyWindow(gameWindow);
        SDL_Quit();
        return 0;
    }
}