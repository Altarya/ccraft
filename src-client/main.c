#include "window.h"
#include "debug.h"
#include "gui.h"
#include "camera.h"

void *RmlRender;

int main(int32_t _argc, char** _argv) {

    if (!SDLInit(&gamewindow, &sdl_init, "ccraft", 1280, 720, 0)) {
        SDL_Log("Main SDL window Initialised");
    }

    if (sdl_init) {
        setup_bgfx(gamewindow, 1280, 720);
        
        debugSetup();

        RmlRender = NULL;

        void* RmlContext = initRmlUi(&RmlRender, gamewindow);

        mat4 rml_view;
        mat4 rml_projection;
        setupSetupOrthographicView(rml_view, rml_projection);

        SDL_Event event;
        bool running = TRUE;

        SDL_FRect mouseRect;
        mouseRect.x = mouseRect.y = -1000; // ensure it's offscreen at startup
        mouseRect.w = mouseRect.h = 50;
        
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
            }

            bgfx_set_view_clear(0
            , BGFX_CLEAR_COLOR|BGFX_CLEAR_DEPTH
            , 0x000000ff
            , 1.0f
            , 0
            );
            bgfx_set_view_clear(1
            , BGFX_CLEAR_COLOR|BGFX_CLEAR_DEPTH
            , 0x000000ff
            , 1.0f
            , 0
            );

            // Set view 0 default viewport.
            bgfx_set_view_rect(0, 0, 0, (uint16_t)1280, (uint16_t)720, 0.0f, 1.0f);
            bgfx_set_view_rect(1, 0, 0, (uint16_t)1280, (uint16_t)720, 0.0f, 1.0f);
            bgfx_set_state(BGFX_STATE_WRITE_RGB |
                BGFX_STATE_WRITE_A |
                BGFX_STATE_BLEND_FUNC(
                    BGFX_STATE_BLEND_ONE,
                    BGFX_STATE_BLEND_INV_SRC_ALPHA
                ), 0x000000ff);
            bgfx_set_view_mode(1, BGFX_VIEW_MODE_SEQUENTIAL);
            bgfx_set_view_frame_buffer(1, (bgfx_frame_buffer_handle_t)BGFX_INVALID_HANDLE);
            bgfx_set_view_scissor(1, 0, 0, 0, 0);

            bgfx_set_view_transform(
                1,
                (const float*)rml_view,
                (const float*)rml_projection
            );

            bgfx_touch(1);

            // This dummy draw call is here to make sure that view 0 is cleared
            // if no other draw calls are submitted to view 0.
            /*bgfx_encoder_t* encoder = bgfx_encoder_begin(true);
            bgfx_encoder_touch(encoder, 0);
            bgfx_encoder_end(encoder);*/

            debugLoop();

            updateRmlUi(RmlContext);

            // Advance to next frame. Rendering thread will be kicked to
            // process submitted rendering primitives.
            bgfx_frame(false);
        }
    shutdownRml();
	bgfx_shutdown();
    SDL_DestroyWindow(gamewindow);
    SDL_Quit();
    exit(0);
    }
}