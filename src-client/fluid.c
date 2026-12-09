
#include "fluid.h"

static const FluidDefinition fluidDefinitions[FLUID_TYPE_COUNT] = {
    [FLUID_NONE] = {
        .flowY = 0,
        .viscosity = 0,
        .gaseous = false,
        .evaporationTime = 0.0f,
        .minimumEvaporationAmount = 0,
        .evaporationResult = FLUID_EVAPORATION_DISAPPEAR
    },

    [FLUID_WATER] = {
        .flowY = -1,
        .viscosity = 3,
        .gaseous = false,

        .evaporationTime = 30.0f,
        .minimumEvaporationAmount = 1,

        .evaporationResult = FLUID_EVAPORATION_DISAPPEAR
    },

    [FLUID_STEAM] = {
        .flowY = 1,
        .viscosity = 1,
        .gaseous = true,

        .evaporationTime = 5.0f,
        .minimumEvaporationAmount = 1,

        .evaporationResult = FLUID_EVAPORATION_FLUID,
        .evaporationFluid = FLUID_WATER,
        .evaporationAmount = 0
    },

    [FLUID_LAVA] = {
        .flowY = -1,
        .viscosity = 9,
        .gaseous = false,

        .evaporationTime = 55.0f,
        .minimumEvaporationAmount = 3,

        .evaporationResult = FLUID_EVAPORATION_BLOCK,
        .evaporationFluid = 0,
        .evaporationAmount = BLOCK_STONE
    },
};

const FluidDefinition *voxelFluidGetDefinition(FluidType type)
{
    if (type <= FLUID_NONE || type >= FLUID_TYPE_COUNT)
        return NULL;

    return &fluidDefinitions[type];
}
