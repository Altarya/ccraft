#include "debug.h"
#include "scene.h"
#include "window.h"
#include "corner.h"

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

    double GframeTime = 1000000.0/(double)(frameStats->gpuTimeEnd-frameStats->gpuTimeBegin);
    uint GFPScount = (uint)(1000.0/GframeTime);
    int dbgLine = 0;

    char framePrint[64];
    SDL_snprintf(framePrint, 64, "FPS: %lu, FT: %f", FPS, ((double)frameDelta)/1000000.0);
    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, framePrint);
    char GframePrint[64];
    SDL_snprintf(GframePrint, 64, "GFPS: %d, GFT: %f", GFPScount, GframeTime);
    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, GframePrint);
    char tickPrint[64];
    SDL_snprintf(tickPrint, 64, "TPS: %lu, TT: %f", TPS, ((double)tickTime)/1000000.0);
    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, tickPrint);

    char block[32];
    switch (selectedBlockType) {
        case BLOCK_AIR:
            SDL_snprintf(block, 32, "");
            break;
        case BLOCK_GRASS:
            SDL_snprintf(block, 32, "GRASS");
            break;
        case BLOCK_DIRT:
            SDL_snprintf(block, 32, "DIRT");
            break;
        case BLOCK_STONE:
            SDL_snprintf(block, 32, "STONE");
            break;
        case BLOCK_SAND:
            SDL_snprintf(block, 32, "SAND");
            break;
        case BLOCK_WATER:
            SDL_snprintf(block, 32, "WATER");
            break;
        case BLOCK_CLOUD:
            SDL_snprintf(block, 32, "CLOUD");
            break;
        default:
            SDL_snprintf(block, 32, "INVALID");
            break;
    }
    char blockSel[64];
    SDL_snprintf(blockSel, 64, "BLOCK SELECTED: %s", block);
    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, blockSel);
}