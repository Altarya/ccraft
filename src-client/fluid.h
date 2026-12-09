
#ifndef FLUID_H
#define FLUID_H

#include "commonHeaders.h"

/*
 * One voxel has a volume of 1000 units.
 *
 * This gives us integer volume accounting while retaining
 * enough precision for partial blocks and fluid transfers.
 */
#define FLUID_VOLUME_SCALE 1000
#define FLUID_MAX_AMOUNT   FLUID_VOLUME_SCALE

typedef enum {
    FLUID_NONE = 0,
    FLUID_WATER,
    FLUID_STEAM,
    FLUID_TYPE_COUNT
} FluidType;

enum {
    FLUID_FLAG_SOURCE = 1u << 0,
    FLUID_FLAG_STATIC = 1u << 1
};

typedef struct {
    uint16_t amount;
    uint16_t evaporationTicks;

    uint8_t type;
    uint8_t flags;
} FluidCell;

_Static_assert(sizeof(FluidCell) == 6,
    "FluidCell must occupy exactly 6 bytes");

typedef struct {
    int8_t flowY;
    uint8_t viscosity;
    bool gaseous;

    float evaporationTime;
} FluidDefinition;

const FluidDefinition *voxelFluidGetDefinition(FluidType type);

static inline bool voxelFluidIsEmpty(FluidCell cell)
{
    return cell.amount == 0 || cell.type == FLUID_NONE;
}

static inline bool voxelFluidIsSource(FluidCell cell)
{
    return !voxelFluidIsEmpty(cell) &&
        (cell.flags & FLUID_FLAG_SOURCE) != 0;
}

#endif
