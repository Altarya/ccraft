
#ifndef FLUID_H
#define FLUID_H

#include "commonHeaders.h"
#include "block.h"
#include "definition_loader.h"

#define FLUID_VOLUME_SCALE 1000
#define FLUID_MAX_AMOUNT FLUID_VOLUME_SCALE

/*
 * Legacy names retained temporarily for code that has not yet
 * migrated to resource-name lookups. These are NOT registry IDs.
 */
typedef enum {
    FLUID_NONE = 0,
    FLUID_WATER,
    FLUID_STEAM,
    FLUID_LAVA,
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
    uint8_t flowTicks;
} FluidCell;

_Static_assert(sizeof(FluidCell) == 8,
    "FluidCell must occupy exactly 8 bytes");

typedef enum {
    FLUID_EVAPORATION_DISAPPEAR,
    FLUID_EVAPORATION_FLUID,
    FLUID_EVAPORATION_BLOCK
} FluidEvaporationResult;

typedef struct {
    /* Simulation */
    int8_t flowY;
    uint8_t viscosity;
    bool gaseous;
    float sourceReplenishFraction;

    float evaporationTime;
    uint16_t minimumEvaporationAmount;

    FluidEvaporationResult evaporationResult;
    uint8_t evaporationFluid;
    uint8_t evaporationBlock;
    uint16_t evaporationAmount;

    /* Storage */
    bool canBeStored;
    uint8_t storageLevel;

    /* Physical properties */
    float gravityModifier;
    float slipperyModifier;
    float dragModifier;

    /* Entity interaction */
    uint16_t damageAmountOnSwim;

    /* Material properties */
    float opacity;
    uint8_t tint[3];
    uint16_t flammability;

    /* Lighting */
    bool emissive;
    uint8_t lightColor[3];
    float lightRadius;
    float lightFalloff;
} FluidDefinition;

/* Initialize from the already-loaded definition registry. */
bool voxelFluidDefinitionsInit(const DefinitionRegistry *registry);
void voxelFluidDefinitionsShutdown(void);

/* Fluid ID 0 and invalid IDs return NULL. */
const FluidDefinition *voxelFluidGetDefinition(uint8_t type);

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
