#include "debug.h"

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

    double frameTime = 1000.0/(double)(frameStats->gpuTimeEnd-frameStats->gpuTimeBegin);
    uint FPScount = (uint)(1000.0/frameTime);
    char framePrint[64];
    SDL_snprintf(framePrint, 64, "FPS: %d, FT: %f", FPScount, frameTime);
    bgfx_dbg_text_printf(0, 0, 0x0f, framePrint);
}