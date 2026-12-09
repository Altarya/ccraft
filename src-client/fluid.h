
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
    /*
     * Amount of fluid, in thousandths of a voxel.
     * This is conserved when fluid is transferred.
     */
    uint16_t amount;

    uint8_t type;
    uint8_t flags;
} FluidCell;

_Static_assert(sizeof(FluidCell) == 4,
    "FluidCell must occupy exactly 4 bytes");

typedef struct {
    /*
     * Preferred vertical flow direction:
     * -1 = downward
     * +1 = upward
     *  0 = no vertical preference
     */
    int8_t flowY;

    /*
     * Reserved for later simulation properties.
     * Higher viscosity will mean slower horizontal spreading.
     */
    uint8_t viscosity;

    bool gaseous;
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
