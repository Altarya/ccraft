#include "debug.h"

static uint64_t frames = 0;
static uint64_t ticks = 0;
static uint64_t lastFrame = 0;
static uint64_t frameDelta = 0;
static uint64_t lastSecond = 0;
static uint64_t FPS = 0;
static uint64_t TPS = 0;
static uint64_t CUC = 0;
static uint64_t PHY = 0;

void debugSetup() {
    #ifdef NDEBUG /* For what doesn't run during a debug session */
            
    #else /* For what runs during a debug session */
        uint32_t debug  = BGFX_DEBUG_TEXT | BGFX_DEBUG_PROFILER;
        bgfx_set_debug(debug, (bgfx_frame_buffer_handle_t)BGFX_INVALID_HANDLE, 0);
    #endif
}

void debugLoop() {
    const bgfx_stats_t *frameStats = bgfx_get_stats();

    bgfx_dbg_text_clear(0, false);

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

    double GframeTime = 1000.0/(double)(frameStats->gpuTimeEnd-frameStats->gpuTimeBegin);
    uint GFPScount = (uint)(1000.0/GframeTime);

    char framePrint[64];
    SDL_snprintf(framePrint, 64, "FPS: %lu, FT: %f", FPS, ((double)frameDelta)/1000000000);
    bgfx_dbg_text_printf(0, 0, 0x0f, framePrint);
    char GframePrint[64];
    SDL_snprintf(GframePrint, 64, "GFPS: %d, GFT: %f", GFPScount, GframeTime);
    bgfx_dbg_text_printf(0, 1, 0x0f, GframePrint);
}