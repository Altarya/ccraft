#include "scene.h"
#include "voxelWorld.h"
#include "window.h"
#include "debug.h"
#include "gui.h"
#include "camera.h"
#include "renderer.h"
#include "luaengine.h"
#include "sound.h"
#include "xxhashtable.h"

void *RmlRender;

int main(int32_t _argc, char** _argv) {

    hmap_xxhash map = hmap_xxhash_init();

    UUID4_STATE_T uuidState = uuid4_seed_string("gay");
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
        soundPlay(beep, 1.0f, false);
        soundPlay(boop, 1.0f, false);

        setup_bgfx(gameWindow, 1280, 720);
        
        debugSetup();

        startLuaEngine();

        RmlRender = NULL;

        void* RmlContext = initRmlUi(&RmlRender, gameWindow, LuaVM.Lua);

        setupScenes();

        camera = createCamera(75.0f, frameDelta, 0.5f);

        SDL_Event event;

        SDL_FRect mouseRect;
        mouseRect.x = mouseRect.y = -1000; // ensure it's offscreen at startup
        mouseRect.w = mouseRect.h = 50;

        bgfx_set_view_clear(0, BGFX_CLEAR_COLOR|BGFX_CLEAR_DEPTH, 0x00000000, 1.0f, 0);
        bgfx_set_view_clear(1, BGFX_CLEAR_COLOR|BGFX_CLEAR_DEPTH, 0x00000000, 1.0f, 0);

        bgfx_set_view_rect(0, 0, 0, (uint16_t)1280, (uint16_t)720, 0.0f, 1.0f);
        bgfx_set_view_rect(1, 0, 0, (uint16_t)1280, (uint16_t)720, 0.0f, 1.0f);
        bgfx_set_state(BGFX_STATE_WRITE_RGB|BGFX_STATE_WRITE_A|BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_INV_SRC_ALPHA), 0x000000ff);
        bgfx_set_view_mode(1, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_frame_buffer(1, (bgfx_frame_buffer_handle_t)BGFX_INVALID_HANDLE);
        bgfx_set_view_scissor(1, 0, 0, 0, 0);

        rendererInit();

        /* Test Meshes */
        vec4 grey = {0.5f, 0.5f, 0.5f, 1.0f};
        vec4 white = {1.0f, 1.0f, 1.0f, 1.0f};
        vec4 red   = {1.0f, 0.0f, 0.0f, 1.0f};
        vec4 green = {0.0f, 1.0f, 0.0f, 1.0f};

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
            lastFrame = now;
            uint64_t resetTiming = now - lastSecond;
            if (resetTiming > 1000000000)
            {
                TPS = ticks;
                FPS = frames;
                ticks = 0;
                frames = 0;
                lastSecond = now;
                //PHY = level.physicsWorld->physicsObjects.length;
                CUC = 0;
            }
            //tickTime = frameDelta + tickRemainder;
            frames++;

            while (SDL_PollEvent(&event)) {
                updateRmlUiInput(RmlContext, event);
                gameSceneList[gameState].tick(&event);
            }

            switch(gameState) {
                case MAIN_MENU:
                    bgfx_set_view_clear(0, BGFX_CLEAR_COLOR|BGFX_CLEAR_DEPTH, 0x5994FFFF, 1.0f, 0);
                    bgfx_set_view_clear(1, BGFX_CLEAR_DEPTH, 0x00000000, 1.0f, 0);

                    bgfx_set_view_rect(0, 0, 0, (uint16_t)width, (uint16_t)height, 0.0f, 1.0f);
                    bgfx_set_view_rect(1, 0, 0, (uint16_t)width, (uint16_t)height, 0.0f, 1.0f);

                    transformMesh(cube_transform, cube_position, cube_rotation, cube_scale);
                    transformMesh(sphere_transform, sphere_position, cube_rotation, cube_scale);
                    transformMesh(plane_transform, plane_position, cube_rotation, cube_scale);

                    rendererDrawMesh(&cubeGPU, basicProgram, 0, cube_transform, &testTexture);
                    rendererDrawMesh(&sphereGPU, basicProgram, 0, sphere_transform, NULL);
                    rendererDrawMesh(&planeGPU, basicProgram, 0, plane_transform, NULL);

                    bgfx_touch(0);
                    bgfx_touch(1);
                break;

                case LOADING:
                    bgfx_set_view_clear(0, BGFX_CLEAR_COLOR|BGFX_CLEAR_DEPTH, 0x5994FFFF, 1.0f, 0);
                    bgfx_set_view_clear(1, BGFX_CLEAR_DEPTH, 0x00000000, 1.0f, 0);

                    bgfx_set_view_rect(0, 0, 0, (uint16_t)width, (uint16_t)height, 0.0f, 1.0f);
                    bgfx_set_view_rect(1, 0, 0, (uint16_t)width, (uint16_t)height, 0.0f, 1.0f);

                    glm_vec3_add(cube_rotation, (float[3]){0.0f, -0.005f, 0.0f}, cube_rotation);

                    cube_position[1] = 4.0f;

                    transformMesh(cube_transform, cube_position, cube_rotation, cube_scale);

                    rendererDrawMesh(&cubeGPU, basicProgram, 0, cube_transform, &testTexture);

                    //gameSceneList[LOADING].render();

                    bgfx_touch(0);
                    bgfx_touch(1);
                break;

                case INGAME:
                    voxelWorldRebuildDirtyAssemblies(&theWorld);
                    physicsUpdate((float)frameDelta/1000000000.0f);

                    bgfx_set_view_clear(0, BGFX_CLEAR_COLOR|BGFX_CLEAR_DEPTH, 0x5994FFFF, 1.0f, 0);
                    bgfx_set_view_clear(1, BGFX_CLEAR_DEPTH, 0x00000000, 1.0f, 0);

                    bgfx_set_view_rect(0, 0, 0, (uint16_t)width, (uint16_t)height, 0.0f, 1.0f);
                    bgfx_set_view_rect(1, 0, 0, (uint16_t)width, (uint16_t)height, 0.0f, 1.0f);

                    gameSceneList[INGAME].render();

                    bgfx_touch(0);
                    bgfx_touch(1);
                break;
            }

            bgfx_set_view_transform(0, &camera.view[0][0], &camera.proj[0][0]);
            bgfx_set_view_transform(1, &camera.hud[0][0], &camera.hudproj[0][0]);

            debugLoop();

            updateCamera(&camera, frameDelta, width, height);

            updateRmlUi(RmlContext);

            bgfx_frame(false);

            mouse.delta[0] = 0.0f;
            mouse.delta[1] = 0.0f;
        }

        shutdownRml();

        rendererDestroyMesh(&cubeGPU);
        rendererDestroyMesh(&sphereGPU);
        rendererDestroyMesh(&planeGPU);
        rendererDestroyTexture(&testTexture);

        rendererShutdown();
        bgfx_shutdown();
        soundFreeAll();
        audioSystemShutdown();
        SDL_DestroyWindow(gameWindow);
        SDL_Quit();
        return 0;
    }
}