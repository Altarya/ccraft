
#ifndef TERRAIN_H
#define TERRAIN_H

#include "commonHeaders.h"

extern bool terrainGenEnabled;
extern uint8_t TERRAIN_RENDER_DISTANCE;
extern uint8_t TERRAIN_VERTICAL_RENDER_DISTANCE;

/*
 * Initialize and shut down the terrain subsystem.
 * The voxel world must already be initialized before terrainInit().
 */
bool terrainInit(void);
void terrainShutdown(void);

/*
 * Called by the scene update.
 *
 * Handles terrain streaming, generation, mesh processing,
 * and collision processing.
 */
void terrainUpdate(void);

/*
 * Used by the loading scene to determine whether the initial
 * playable region has finished generating and processing.
 */
bool terrainInitialRegionReady(void);

/*
 * Indicates whether the terrain worker subsystem is ready.
 */
bool terrainIsInitialized(void);

#endif
