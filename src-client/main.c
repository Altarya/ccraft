#include "window.h"
#include "debug.h"
#include "gui.h"
#include "camera.h"
#include "renderer.h"
#include "luaengine.h"

void *RmlRender;

int main(int32_t _argc, char** _argv) {
    if (!SDLInit(&gamewindow, &sdl_init, "ccraft", 1280, 720, 0)) {
        testPrint("Main SDL window Initialised");
    }

    if (sdl_init) {
        setup_bgfx(gamewindow, 1280, 720);
        
        debugSetup();

        startLuaEngine();

        RmlRender = NULL;

        void* RmlContext = initRmlUi(&RmlRender, gamewindow);

        mat4 rml_view;
        mat4 rml_projection;
        setupOrthographicView(rml_view, rml_projection);

        mat4 perspectiveView;
        mat4 perspectiveProjection;

        setupPerspectiveView(perspectiveView, perspectiveProjection, 1280, 720);

        SDL_Event event;
        bool running = TRUE;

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

        bgfx_set_view_transform(
            1,
            (const float*)rml_view,
            (const float*)rml_projection
        );

        bgfx_set_view_transform(
            0,
            (const float*)perspectiveView,
            (const float*)perspectiveProjection
        );

        renderer_init();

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

        GpuMesh cubeGPU = {0};
        GpuMesh sphereGPU = {0};
        GpuMesh planeGPU = {0};
        renderer_upload_mesh(&cubeGPU, &cubeCPU);
        renderer_upload_mesh(&sphereGPU, &sphereCPU);
        renderer_upload_mesh(&planeGPU, &planeCPU);
        primitiveDestroy(&cubeCPU);

        vec3 cube_position = { 0.0f, 0.0f, 0.0f };
        vec3 plane_position = { 0.0f, -1.0f, 0.0f };
        vec3 sphere_position = { 0.0f, 2.0f, 0.0f };
        vec3 cube_rotation = { 0.0f, 0.0f, 0.0f };
        vec3 cube_scale    = { 1.0f, 1.0f, 1.0f };
        mat4 cube_transform;
        mat4 sphere_transform;
        mat4 plane_transform;

        GpuTexture cube_texture = {0};
        renderer_load_texture(&cube_texture, "./resources/textures/test.png");

        while (running) {
            while (SDL_PollEvent(&event)) {
                switch (event.type) {
                    case SDL_EVENT_QUIT: // triggered on window close
                        running = FALSE;
                        break;
                    case SDL_EVENT_KEY_DOWN: // triggered when user presses ESC key
                        if (event.key.key == SDLK_ESCAPE) {
                            running = FALSE;
                        }
                    case SDL_EVENT_MOUSE_MOTION:
                        mouseRect.x = event.motion.x - (mouseRect.w / 2.0f);
                        mouseRect.y = event.motion.y - (mouseRect.h / 2.0f);
                        break;
                }
                updateRmlUiInput(RmlContext, event);
            }

            bgfx_set_view_clear(0, BGFX_CLEAR_COLOR|BGFX_CLEAR_DEPTH, 0x00000000, 1.0f, 0);
            bgfx_set_view_clear(1, BGFX_CLEAR_DEPTH, 0x00000000, 1.0f, 0);

            transform_mesh(cube_transform, cube_position, cube_rotation, cube_scale);
            transform_mesh(sphere_transform, sphere_position, cube_rotation, cube_scale);
            transform_mesh(plane_transform, plane_position, cube_rotation, cube_scale);

            bgfx_set_view_rect(0, 0, 0, (uint16_t)1280, (uint16_t)720, 0.0f, 1.0f);
            bgfx_set_view_rect(1, 0, 0, (uint16_t)1280, (uint16_t)720, 0.0f, 1.0f);

            bgfx_set_view_transform(0, perspectiveView, perspectiveProjection);

            renderer_draw_mesh(&cubeGPU, basic_program, 0, cube_transform, &cube_texture);
            renderer_draw_mesh(&sphereGPU, basic_program, 0, sphere_transform, NULL);
            renderer_draw_mesh(&planeGPU, basic_program, 0, plane_transform, NULL);

            bgfx_touch(1);

            debugLoop();

            updateRmlUi(RmlContext);

            bgfx_frame(false);
        }
        
        lua_close(LuaVM.Lua);

        shutdownRml();

        renderer_destroy_mesh(&cubeGPU);
        renderer_destroy_mesh(&sphereGPU);
        renderer_destroy_mesh(&planeGPU);
        renderer_destroy_texture(&cube_texture);

        renderer_shutdown();
        bgfx_shutdown();
        SDL_DestroyWindow(gamewindow);
        SDL_Quit();
        return 0;
    }
}