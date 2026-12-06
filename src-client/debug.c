#include "debug.h"
#include "scene.h"
#include "window.h"
#include "corner.h"
#include "player.h"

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

    char shape[32];
    switch (selectedBlockShape) {
        case BLOCK_SHAPE_CUBE:
            SDL_snprintf(shape, sizeof(shape), "CUBE");
            break;

        case BLOCK_SHAPE_SLAB:
            SDL_snprintf(shape, sizeof(shape), "SLAB");
            break;

        case BLOCK_SHAPE_RAMP:
            SDL_snprintf(shape, sizeof(shape), "RAMP");
            break;

        case BLOCK_SHAPE_CROSS:
            SDL_snprintf(shape, sizeof(shape), "CROSS");
            break;

        case BLOCK_SHAPE_CORNER_SLOPE:
            SDL_snprintf(shape, sizeof(shape), "CORNER SLOPE");
            break;

        case BLOCK_SHAPE_PYRAMID_SLOPE:
            SDL_snprintf(shape, sizeof(shape), "PYRAMID");
            break;

        default:
            SDL_snprintf(shape, sizeof(shape), "INVALID");
            break;
    }

    char shapeSel[64];
    SDL_snprintf(
        shapeSel,
        sizeof(shapeSel),
        "BLOCK SHAPE: %s",
        shape
    );

    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, shapeSel);

    char heightSel[64];
    SDL_snprintf(
        heightSel,
        sizeof(heightSel),
        "BLOCK HEIGHT: %d/10",
        selectedBlockHeight
    );

    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, heightSel);

    char playerPos[64];
    SDL_snprintf(
        playerPos,
        sizeof(playerPos),
        "PLAYER POS: %f %f %f",
        player.position.x, player.position.y, player.position.z
    );

    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, playerPos);

    char playerVel[64];
    SDL_snprintf(
        playerVel,
        sizeof(playerVel),
        "PLAYER VEL: %f %f %f",
        player.velocity.x, player.velocity.y, player.velocity.z
    );

    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, playerVel);
}