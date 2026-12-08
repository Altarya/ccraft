#ifndef FLUID_SIM_H
#define FLUID_SIM_H

#include "voxelWorld.h"

/* Called when a corner containing generated or loaded fluids enters the world. */
void fluidSimulationActivateCorner(
    Corner *corner,
    int64_t cornerX,
    int64_t cornerY,
    int64_t cornerZ
);

/* Wake fluid around a corner after its block geometry changes. */
void fluidSimulationWakeCorner(
    Corner *corner,
    int64_t cornerX,
    int64_t cornerY,
    int64_t cornerZ
);

/* Advance the simulation. Call from the main thread. */
void fluidSimulationUpdate(VoxelWorld *world, float dt);

/* Retrieve corners whose fluid meshes need rebuilding. */
bool fluidSimulationPopDirtyCorner(
    int64_t *cornerX,
    int64_t *cornerY,
    int64_t *cornerZ
);

void fluidSimulationReset(void);

#endif