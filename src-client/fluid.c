
#include "fluid.h"

static const FluidDefinition fluidDefinitions[FLUID_TYPE_COUNT] = {
    [FLUID_NONE] = {
        .flowY = 0,
        .viscosity = 0,
        .gaseous = false
    },

    [FLUID_WATER] = {
        .flowY = -1,
        .viscosity = 32,
        .gaseous = false
    },

    [FLUID_STEAM] = {
        .flowY = 1,
        .viscosity = 8,
        .gaseous = true
    }
};

const FluidDefinition *voxelFluidGetDefinition(FluidType type)
{
    if (type <= FLUID_NONE || type >= FLUID_TYPE_COUNT)
        return NULL;

    return &fluidDefinitions[type];
}
