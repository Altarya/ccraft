#include "debug.h"
#include "fluid.h"
#include "physics.h"
#include "scene.h"
#include "window.h"
#include "corner.h"
#include "player.h"

#include <malloc.h>

static uint32_t debug;

void debugSetup() {
    #ifdef NDEBUG /* For what doesn't run during a debug session */
            
    #else /* For what runs during a debug session */
        debug  = BGFX_DEBUG_TEXT | BGFX_DEBUG_PROFILER;
        bgfx_set_debug(debug, (bgfx_frame_buffer_handle_t)BGFX_INVALID_HANDLE, 0);
    #endif
}

void debugLoop() {
    const struct mallinfo2 info = mallinfo2();
    double uordblks = (double)info.uordblks / (1024.0 * 1024.0); //memory currently allocated through glibc.
    double fordblks = (double)info.fordblks / (1024.0 * 1024.0); //free memory retained by glibc.

    const bgfx_stats_t *frameStats = bgfx_get_stats();

    bgfx_dbg_text_clear(0, false);

    double GframeTime = 1000000.0/(double)(frameStats->gpuTimeEnd-frameStats->gpuTimeBegin);
    uint GFPScount = (uint)(1000.0/GframeTime);
    int dbgLine = 0;
    char dbgPrint[64];

    SDL_snprintf(dbgPrint, 64, "UORDBLKS: %f, FORDBLKS: %f", uordblks, fordblks);
    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, dbgPrint);

    SDL_snprintf(dbgPrint, 64, "FPS: %lu, FT: %f", FPS, ((double)frameDelta)/1000000.0);
    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, dbgPrint);

    SDL_snprintf(dbgPrint, 64, "GFPS: %d, GFT: %f", GFPScount, GframeTime);
    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, dbgPrint);

    SDL_snprintf(dbgPrint, 64, "TPS: %lu, TT: %f", TPS, ((double)tickTime)/1000000.0);
    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, dbgPrint);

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
        case BLOCK_CLOUD:
            SDL_snprintf(block, 32, "CLOUD");
            break;
        case BLOCK_CRYSTAL:
            SDL_snprintf(block, 32, "CRYSTAL");
            break;
        case BLOCK_GLASS:
            SDL_snprintf(block, 32, "GLASS");
            break;
        case BLOCK_LANTERN:
            SDL_snprintf(block, 32, "LANTERN");
            break;
        case BLOCK_LEAVES:
            SDL_snprintf(block, 32, "LEAVES");
            break;
        case BLOCK_MARBLE:
            SDL_snprintf(block, 32, "MARBLE");
            break;
        case BLOCK_PLANKS:
            SDL_snprintf(block, 32, "PLANKS");
            break;
        case BLOCK_WOOD:
            SDL_snprintf(block, 32, "WOOD");
            break;
        case BLOCK_BEDROCK:
            SDL_snprintf(block, 32, "BEDROCK");
            break;
        case BLOCK_THICK_CLOUD:
            SDL_snprintf(block, 32, "THICK CLOUD");
            break;
        case BLOCK_TYPE_COUNT + FLUID_WATER - 1:
            SDL_snprintf(block, 32, "WATER");
            break;
        case BLOCK_TYPE_COUNT + FLUID_STEAM - 1:
            SDL_snprintf(block, 32, "STEAM");
            break;
        case BLOCK_TYPE_COUNT + FLUID_LAVA - 1:
            SDL_snprintf(block, 32, "LAVA");
            break;
        default:
            SDL_snprintf(block, 32, "INVALID");
            break;
    }

    SDL_snprintf(dbgPrint, 64, "BLOCK SELECTED: %s", block);
    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, dbgPrint);

    switch (selectedBlockShape) {
        case BLOCK_SHAPE_CUBE:
            SDL_snprintf(block, 32, "CUBE");
            break;

        case BLOCK_SHAPE_SLAB:
            SDL_snprintf(block, 32, "SLAB");
            break;

        case BLOCK_SHAPE_RAMP:
            SDL_snprintf(block, 32, "RAMP");
            break;

        case BLOCK_SHAPE_CROSS:
            SDL_snprintf(block, 32, "CROSS");
            break;

        case BLOCK_SHAPE_CORNER_SLOPE:
            SDL_snprintf(block, 32, "CORNER SLOPE");
            break;

        case BLOCK_SHAPE_PYRAMID_SLOPE:
            SDL_snprintf(block, 32, "PYRAMID");
            break;

        default:
            SDL_snprintf(block, 32, "INVALID");
            break;
    }


    SDL_snprintf(dbgPrint, 64, "BLOCK SHAPE: %s", block);
    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, dbgPrint);


    SDL_snprintf(dbgPrint, 64, "BLOCK HEIGHT: %d/10, BLOCK WIDTH: %d/10, BLOCK DEPTH: %d/10, ", selectedBlockHeight, selectedBlockWidth, selectedBlockDepth);
    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, dbgPrint);


    SDL_snprintf(dbgPrint, 64, "PLAYER POS: %f %f %f", player.position.x, player.position.y, player.position.z);
    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, dbgPrint);


    SDL_snprintf(dbgPrint, 64,"PLAYER VEL: %f %f %f", player.velocity.x, player.velocity.y, player.velocity.z);
    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, dbgPrint);


    SDL_snprintf(dbgPrint, 64,"CUC: %lu, AUC: %lu, PHYSBC: %d, PHYSAC: %d, PHYSCAP: %d", CUC, AUC, physCounter.bodyCount, physCounter.awakeContactCount, physCounter.arenaCapacity);
    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, dbgPrint);

    SDL_snprintf(dbgPrint, 64,"PHYSTEP: %f, PHYSSOLVE: %f, PHYSTRANS: %f", physProf.step, physProf.solve, physProf.transforms);
    bgfx_dbg_text_printf(0, dbgLine++, 0x0f, dbgPrint);
}

static bool wireframe = false;
void debugWireframe() {
    wireframe = !wireframe;
    uint32_t wireframeDebug = debug;
    if (wireframe) {
        wireframeDebug  = wireframeDebug | BGFX_DEBUG_WIREFRAME;
        bgfx_set_debug(wireframeDebug, (bgfx_frame_buffer_handle_t)BGFX_INVALID_HANDLE, 0);
    } else {
        bgfx_set_debug(wireframeDebug, (bgfx_frame_buffer_handle_t)BGFX_INVALID_HANDLE, 0);
    }
}

static bool debugText = false;
void debugTextToggle() {
    debugText = !debugText;
    if (debugText) {
        debug = BGFX_DEBUG_TEXT | BGFX_DEBUG_PROFILER;
        bgfx_set_debug(debug, (bgfx_frame_buffer_handle_t)BGFX_INVALID_HANDLE, 0);
    } else {
        debug = BGFX_DEBUG_PROFILER;
        bgfx_set_debug(debug, (bgfx_frame_buffer_handle_t)BGFX_INVALID_HANDLE, 0);
    }
}