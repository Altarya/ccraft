
#include "fluid.h"

static const FluidDefinition fluidDefinitions[FLUID_TYPE_COUNT] = {
    [FLUID_NONE] = {
        .flowY = 0,
        .viscosity = 0,
        .gaseous = false,
        .evaporationTime = 0.0f
    },

    [FLUID_WATER] = {
        .flowY = -1,
        .viscosity = 32,
        .gaseous = false,
        .evaporationTime = 30.0f
    },

    [FLUID_STEAM] = {
        .flowY = 1,
        .viscosity = 8,
        .gaseous = true,
        .evaporationTime = 5.0f
    }
};

const FluidDefinition *voxelFluidGetDefinition(FluidType type)
{
    if (type <= FLUID_NONE || type >= FLUID_TYPE_COUNT)
        return NULL;

    return &fluidDefinitions[type];
}
