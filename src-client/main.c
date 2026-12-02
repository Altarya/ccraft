#include "scene.h"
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

    UUID4_STATE_T uuidState = uuid4_seed_string("0");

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

        mat4 rml_view;
        mat4 rml_projection;
        setupOrthographicView(rml_view, rml_projection);

        mat4 perspectiveView;
        mat4 perspectiveProjection;

        setupPerspectiveView(perspectiveView, perspectiveProjection, 1280, 720);

        SDL_Event event;
        bool running = true;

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

        bgfx_set_view_transform(1, (const float*)rml_view, (const float*)rml_projection);

        bgfx_set_view_transform(0, (const float*)perspectiveView, (const float*)perspectiveProjection);

        rendererInit();

        /* Test Meshes */
        vec4 grey = {0.5f, 0.5f, 0.5f, 1.0f};
        vec4 white = {1.0f, 1.0f, 1.0f, 1.0f};
        vec4 red   = {1.0f, 0.0f, 0.0f, 1.0f};
        vec4 green = {0.0f, 1.0f, 0.0f, 1.0f};

        Mesh cubeCPU = primitiveCube(2.0f, grey);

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

        vec3 cube_position = { 0.0f, 0.0f, 0.0f };
        vec3 plane_position = { 0.0f, -1.0f, 0.0f };
        vec3 sphere_position = { 0.0f, 2.0f, 0.0f };
        vec3 cube_rotation = { 0.0f, 0.0f, 0.0f };
        vec3 cube_scale    = { 1.0f, 1.0f, 1.0f };
        mat4 cube_transform;
        mat4 sphere_transform;
        mat4 plane_transform;

        GPUTexture cube_texture = {0};
        rendererLoadTexture(&cube_texture, "./resources/textures/test.png");

        while (running) {
            while (SDL_PollEvent(&event)) {
                switch (event.type) {
                    case SDL_EVENT_QUIT: // triggered on window close
                        running = false;
                        break;
                    case SDL_EVENT_KEY_DOWN: // triggered when user presses ESC key
                        if (event.key.key == SDLK_ESCAPE) {
                            running = false;
                        }
                    case SDL_EVENT_MOUSE_MOTION:
                        mouseRect.x = event.motion.x - (mouseRect.w / 2.0f);
                        mouseRect.y = event.motion.y - (mouseRect.h / 2.0f);
                        break;
                }
                updateRmlUiInput(RmlContext, event);
            }

            switch(gameState) {
                case MAIN_MENU:
                    bgfx_set_view_clear(0, BGFX_CLEAR_COLOR|BGFX_CLEAR_DEPTH, 0x00000000, 1.0f, 0);
                    bgfx_set_view_clear(1, BGFX_CLEAR_DEPTH, 0x00000000, 1.0f, 0);

                    bgfx_set_view_rect(0, 0, 0, (uint16_t)1280, (uint16_t)720, 0.0f, 1.0f);
                    bgfx_set_view_rect(1, 0, 0, (uint16_t)1280, (uint16_t)720, 0.0f, 1.0f);

                    transformMesh(cube_transform, cube_position, cube_rotation, cube_scale);
                    transformMesh(sphere_transform, sphere_position, cube_rotation, cube_scale);
                    transformMesh(plane_transform, plane_position, cube_rotation, cube_scale);

                    rendererDrawMesh(&cubeGPU, basicProgram, 0, cube_transform, &cube_texture);
                    rendererDrawMesh(&sphereGPU, basicProgram, 0, sphere_transform, NULL);
                    rendererDrawMesh(&planeGPU, basicProgram, 0, plane_transform, NULL);

                    bgfx_touch(0);
                    bgfx_touch(1);
                break;

                case LOADING:
                    bgfx_set_view_clear(0, BGFX_CLEAR_COLOR|BGFX_CLEAR_DEPTH, 0x00000000, 1.0f, 0);
                    bgfx_set_view_clear(1, BGFX_CLEAR_DEPTH, 0x00000000, 1.0f, 0);

                    bgfx_set_view_rect(0, 0, 0, (uint16_t)1280, (uint16_t)720, 0.0f, 1.0f);
                    bgfx_set_view_rect(1, 0, 0, (uint16_t)1280, (uint16_t)720, 0.0f, 1.0f);

                    glm_vec3_add(cube_rotation, (float[3]){0.0f, -0.005f, 0.0f}, cube_rotation);

                    transformMesh(cube_transform, cube_position, cube_rotation, cube_scale);

                    rendererDrawMesh(&cubeGPU, basicProgram, 0, cube_transform, &cube_texture);

                    bgfx_touch(0);
                    bgfx_touch(1);
                break;

                case INGAME:
                    bgfx_set_view_clear(0, BGFX_CLEAR_COLOR|BGFX_CLEAR_DEPTH, 0x00000000, 1.0f, 0);
                    bgfx_set_view_clear(1, BGFX_CLEAR_DEPTH, 0x00000000, 1.0f, 0);

                    bgfx_set_view_rect(0, 0, 0, (uint16_t)1280, (uint16_t)720, 0.0f, 1.0f);
                    bgfx_set_view_rect(1, 0, 0, (uint16_t)1280, (uint16_t)720, 0.0f, 1.0f);

                    gameSceneList[INGAME].render();

                    bgfx_touch(0);
                    bgfx_touch(1);
                break;
            }

            debugLoop();

            updateRmlUi(RmlContext);

            bgfx_frame(false);
        }

        shutdownRml();

        rendererDestroyMesh(&cubeGPU);
        rendererDestroyMesh(&sphereGPU);
        rendererDestroyMesh(&planeGPU);
        rendererDestroyTexture(&cube_texture);

        rendererShutdown();
        bgfx_shutdown();
        soundFreeAll();
        audioSystemShutdown();
        SDL_DestroyWindow(gameWindow);
        SDL_Quit();
        return 0;
    }
}