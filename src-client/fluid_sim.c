#include "fluid_sim.h"

#include "district.h"
#include "voxel_geometry.h"

#define FLUID_SIM_INTERVAL 0.1f
#define FLUID_SIM_MAX_STEPS 2
#define FLUID_SIM_MAX_ACTIVE_CELLS_PER_STEP 32972

static size_t activeRead;

/*
 * Ocean surface cells are generated with half a voxel of water.
 * Their source flag persists while they are flowing.
 */
#define FLUID_OCEAN_SOURCE_AMOUNT (FLUID_MAX_AMOUNT / 2)

typedef struct {
    int64_t x, y, z;
} FluidCoord;

typedef struct {
    FluidCoord *items;
    size_t count;
    size_t capacity;
    size_t read;
} FluidCoordList;

typedef struct {
    FluidCoord from;
    FluidCoord to;
    uint16_t amount;
    uint8_t type;
} FluidMove;

typedef struct {
    FluidMove *items;
    size_t count;
    size_t capacity;
} FluidMoveList;

typedef struct {
    uint32_t key;
    uint16_t capacity;
    bool valid;
} FluidCapacityCacheEntry;

#define FLUID_CAPACITY_CACHE_SIZE 512

static FluidCapacityCacheEntry capacityCache[
    FLUID_CAPACITY_CACHE_SIZE
];

static FluidCoordList activeCells;
static FluidCoordList nextCells;
static FluidCoordList dirtyCorners;

static FluidMoveList plannedMoves;

static float simulationAccumulator;
static uint64_t simulationTick;

/* -------------------------------------------------- */
/* Coordinates                                         */
/* -------------------------------------------------- */

static int64_t fluidFloorDiv32(int64_t value)
{
    int64_t quotient = value / CORNER_SIZE;
    int64_t remainder = value % CORNER_SIZE;

    if (remainder < 0)
        --quotient;

    return quotient;
}

static int fluidMod32(int64_t value)
{
    int64_t remainder = value % CORNER_SIZE;

    if (remainder < 0)
        remainder += CORNER_SIZE;

    return (int)remainder;
}

static bool fluidCoordEqual(FluidCoord a, FluidCoord b)
{
    return
        a.x == b.x &&
        a.y == b.y &&
        a.z == b.z;
}

static int fluidCoordCompare(const void *a, const void *b)
{
    const FluidCoord *ca = a;
    const FluidCoord *cb = b;

    if (ca->x != cb->x)
        return ca->x < cb->x ? -1 : 1;

    if (ca->y != cb->y)
        return ca->y < cb->y ? -1 : 1;

    if (ca->z != cb->z)
        return ca->z < cb->z ? -1 : 1;

    return 0;
}

static bool fluidCoordListPush(
    FluidCoordList *list,
    FluidCoord coord
) {
    if (list->count == list->capacity) {
        size_t capacity = list->capacity
            ? list->capacity * 2
            : 256;

        if (
            capacity < list->capacity ||
            capacity > SIZE_MAX / sizeof(FluidCoord)
        ) {
            return false;
        }

        FluidCoord *items = SDL_realloc(
            list->items,
            capacity * sizeof(FluidCoord)
        );

        if (!items)
            return false;

        list->items = items;
        list->capacity = capacity;
    }

    list->items[list->count++] = coord;
    return true;
}

static void fluidCoordListSortUnique(FluidCoordList *list)
{
    if (!list || list->count < 2)
        return;

    qsort(
        list->items,
        list->count,
        sizeof(FluidCoord),
        fluidCoordCompare
    );

    size_t write = 1;

    for (size_t read = 1; read < list->count; ++read) {
        if (!fluidCoordEqual(
            list->items[read],
            list->items[write - 1]
        )) {
            list->items[write++] = list->items[read];
        }
    }

    list->count = write;
}

static void fluidQueueCellAndNeighbors(
    FluidCoordList *list,
    FluidCoord coord
) {
    static const int8_t directions[6][3] = {
        {  0, -1,  0 },
        {  0,  1,  0 },
        { -1,  0,  0 },
        {  1,  0,  0 },
        {  0,  0, -1 },
        {  0,  0,  1 }
    };

    fluidCoordListPush(list, coord);

    for (int i = 0; i < 6; ++i) {
        fluidCoordListPush(
            list,
            (FluidCoord) {
                coord.x + directions[i][0],
                coord.y + directions[i][1],
                coord.z + directions[i][2]
            }
        );
    }
}

/* -------------------------------------------------- */
/* World access                                        */
/* -------------------------------------------------- */

typedef struct {
    Corner *corner;
    int x, y, z;
    size_t index;

    Block block;
    FluidCell fluid;
} FluidCellRef;

static bool fluidFindCell(
    VoxelWorld *world,
    FluidCoord coord,
    FluidCellRef *out
) {
    if (!world || !out)
        return false;

    int64_t cornerX = fluidFloorDiv32(coord.x);
    int64_t cornerY = fluidFloorDiv32(coord.y);
    int64_t cornerZ = fluidFloorDiv32(coord.z);

    District *district = voxelWorldFindDistrict(
        world,
        fluidFloorDiv32(cornerX),
        fluidFloorDiv32(cornerY),
        fluidFloorDiv32(cornerZ)
    );

    if (!district)
        return false;

    Corner *corner = voxelDistrictFindCorner(
        district,
        (uint8_t)fluidMod32(cornerX),
        (uint8_t)fluidMod32(cornerY),
        (uint8_t)fluidMod32(cornerZ)
    );

    if (!corner)
        return false;

    int x = fluidMod32(coord.x);
    int y = fluidMod32(coord.y);
    int z = fluidMod32(coord.z);

    size_t index = CORNER_BLOCK_INDEX(x, y, z);

    *out = (FluidCellRef) {
        .corner = corner,
        .x = x,
        .y = y,
        .z = z,
        .index = index,
        .block = corner->blocks
            ? corner->blocks[index]
            : voxelBlockCreate(BLOCK_AIR),
        .fluid = corner->fluids
            ? corner->fluids[index]
            : (FluidCell){0}
    };

    return true;
}

/* -------------------------------------------------- */
/* Fluid capacity                                      */
/* -------------------------------------------------- */

static uint32_t fluidBlockKey(Block block)
{
    uint32_t key = 0;

    _Static_assert(sizeof(Block) == sizeof(key),
        "Block must be 32 bits");

    memcpy(&key, &block, sizeof(key));

    return key;
}

static uint16_t fluidGetCapacity(Block block)
{
    if (block.type == BLOCK_AIR ||
        block.shape == BLOCK_SHAPE_CROSS) {
        return FLUID_MAX_AMOUNT;
    }

    uint32_t key = fluidBlockKey(block);

    size_t index =
        (key * UINT32_C(2654435761)) %
        FLUID_CAPACITY_CACHE_SIZE;

    FluidCapacityCacheEntry *entry =
        &capacityCache[index];

    if (entry->valid && entry->key == key)
        return entry->capacity;

    uint16_t capacity = voxelBlockFluidCapacity(block);

    entry->key = key;
    entry->capacity = capacity;
    entry->valid = true;

    return capacity;
}

/* -------------------------------------------------- */
/* Move planning                                       */
/* -------------------------------------------------- */

static bool fluidMoveListPush(
    FluidMoveList *list,
    FluidMove move
) {
    if (list->count == list->capacity) {
        size_t capacity = list->capacity
            ? list->capacity * 2
            : 256;

        if (
            capacity < list->capacity ||
            capacity > SIZE_MAX / sizeof(FluidMove)
        ) {
            return false;
        }

        FluidMove *items = SDL_realloc(
            list->items,
            capacity * sizeof(FluidMove)
        );

        if (!items)
            return false;

        list->items = items;
        list->capacity = capacity;
    }

    list->items[list->count++] = move;
    return true;
}

static uint32_t fluidReservedIncoming(
    const FluidMoveList *moves,
    FluidCoord target,
    FluidType type
) {
    uint32_t reserved = 0;

    for (size_t i = 0; i < moves->count; ++i) {
        const FluidMove *move = &moves->items[i];

        if (
            move->type == type &&
            fluidCoordEqual(move->to, target)
        ) {
            reserved += move->amount;
        }
    }

    return reserved;
}

static bool fluidCanReceive(
    FluidCellRef *target,
    FluidType type,
    uint16_t *capacity
) {
    if (!target || !capacity)
        return false;

    if (
        !voxelFluidIsEmpty(target->fluid) &&
        (
            target->fluid.type != type ||
            (target->fluid.flags & FLUID_FLAG_STATIC)
        )
    ) {
        return false;
    }

    *capacity = fluidGetCapacity(target->block);

    if (*capacity == 0)
        return false;

    if (
        !voxelFluidIsEmpty(target->fluid) &&
        target->fluid.type != type
    ) {
        return false;
    }

    return true;
}

static uint16_t fluidMinimum(
    uint32_t a,
    uint32_t b
) {
    return (uint16_t)(a < b ? a : b);
}

/*
 * Prefer vertical flow. Only if that cannot happen do we
 * consider horizontal equalization.
 */
static bool fluidPlanMove(
    VoxelWorld *world,
    FluidCoord sourceCoord,
    FluidCellRef *source
) {
    if (!source || voxelFluidIsEmpty(source->fluid))
        return false;

    FluidType type = (FluidType)source->fluid.type;

    if (
        !source ||
        voxelFluidIsEmpty(source->fluid) ||
        (source->fluid.flags & FLUID_FLAG_STATIC)
    ) {
        return false;
    }

    const FluidDefinition *definition =
        voxelFluidGetDefinition(type);

    if (!definition)
        return false;

    uint16_t sourceCapacity = fluidGetCapacity(source->block);

    if (sourceCapacity == 0)
        return false;

    /*
    * Never simulate a cell containing more fluid than its
    * block geometry can accommodate.
    */
    if (source->fluid.amount > sourceCapacity)
        return false;

    uint32_t available = source->fluid.amount;

    /*
     * Keep one unit in a source cell so its source flag
     * cannot be lost when the cell temporarily drains.
     */
    if (voxelFluidIsSource(source->fluid)) {
        if (available <= 1)
            return false;

        --available;
    }

    if (available == 0)
        return false;

    FluidCoord verticalCoord = {
        sourceCoord.x,
        sourceCoord.y + definition->flowY,
        sourceCoord.z
    };

    FluidCellRef vertical;

    if (fluidFindCell(world, verticalCoord, &vertical)) {
        uint16_t capacity;

        if (fluidCanReceive(&vertical, type, &capacity)) {
            uint32_t reserved = fluidReservedIncoming(
                &plannedMoves,
                verticalCoord,
                type
            );

            uint32_t occupied =
                vertical.fluid.amount + reserved;

            if (occupied < capacity) {
                uint16_t amount = fluidMinimum(
                    available,
                    capacity - occupied
                );

                if (amount > 0) {
                    return fluidMoveListPush(
                        &plannedMoves,
                        (FluidMove) {
                            .from = sourceCoord,
                            .to = verticalCoord,
                            .amount = amount,
                            .type = (uint8_t)type
                        }
                    );
                }
            }
        }
    }

    /*
     * Horizontal equalization.
     *
     * Pick the neighbour with the lowest fill ratio. This
     * naturally allows water to spread into partial blocks
     * without treating them as full cubes.
     */
    static const int8_t horizontal[4][3] = {
        { -1, 0,  0 },
        {  1, 0,  0 },
        {  0, 0, -1 },
        {  0, 0,  1 }
    };

    FluidCoord bestCoord = {0};
    uint32_t bestCapacity = 0;
    uint32_t bestAmount = 0;

    bool found = false;

    for (int i = 0; i < 4; ++i) {
        FluidCoord targetCoord = {
            sourceCoord.x + horizontal[i][0],
            sourceCoord.y,
            sourceCoord.z + horizontal[i][2]
        };

        FluidCellRef target;

        if (!fluidFindCell(world, targetCoord, &target))
            continue;

        uint16_t capacity;

        if (!fluidCanReceive(&target, type, &capacity))
            continue;

        uint32_t reserved = fluidReservedIncoming(
            &plannedMoves,
            targetCoord,
            type
        );

        uint32_t amount = target.fluid.amount + reserved;

        if (amount >= capacity)
            continue;

        /*
         * Compare fill ratios without floating point.
         */
        if (
            !found ||
            (uint64_t)amount * bestCapacity <
            (uint64_t)bestAmount * capacity
        ) {
            bestCoord = targetCoord;
            bestCapacity = capacity;
            bestAmount = amount;
            found = true;
        }
    }

    if (!found)
        return false;

    uint64_t sourceScaled =
        (uint64_t)available * bestCapacity;

    uint64_t targetScaled =
        (uint64_t)bestAmount * sourceCapacity;

    if (sourceScaled <= targetScaled)
        return false;

    uint64_t difference = sourceScaled - targetScaled;

    uint32_t scale =
        sourceCapacity < bestCapacity
            ? sourceCapacity
            : bestCapacity;

    uint32_t amount = (uint32_t)(
        difference * scale /
        ((uint64_t)sourceCapacity * bestCapacity * 2)
    );

    if (amount == 0)
        return false;

    uint32_t targetFree = bestCapacity - bestAmount;

    if (amount > available)
        amount = available;

    if (amount > targetFree)
        amount = targetFree;

    if (amount == 0)
        return false;

    return fluidMoveListPush(
        &plannedMoves,
        (FluidMove) {
            .from = sourceCoord,
            .to = bestCoord,
            .amount = (uint16_t)amount,
            .type = (uint8_t)type
        }
    );
}

/* -------------------------------------------------- */
/* Applying moves                                      */
/* -------------------------------------------------- */

static bool fluidApplyMove(
    VoxelWorld *world,
    const FluidMove *move
) {
    FluidCellRef source;
    FluidCellRef target;

    if (
        !fluidFindCell(world, move->from, &source) ||
        !fluidFindCell(world, move->to, &target)
    ) {
        return false;
    }

    FluidType type = (FluidType)move->type;

    if (
        voxelFluidIsEmpty(source.fluid) ||
        source.fluid.type != type ||
        source.fluid.amount < move->amount
    ) {
        return false;
    }

    if (
        !voxelFluidIsEmpty(target.fluid) &&
        (
            target.fluid.type != type ||
            (target.fluid.flags & FLUID_FLAG_STATIC)
        )
    ) {
        return false;
    }

    uint16_t capacity = fluidGetCapacity(target.block);

    if (
        capacity == 0 ||
        target.fluid.amount > capacity ||
        move->amount > capacity - target.fluid.amount
    ) {
        return false;
    }

    if (
        voxelFluidIsEmpty(source.fluid) ||
        source.fluid.type != type ||
        source.fluid.amount < move->amount ||
        (source.fluid.flags & FLUID_FLAG_STATIC)
    ) {
        return false;
    }

    /*
     * Allocate the destination first. If allocation fails,
     * the source remains untouched and no volume is lost.
     */
    if (!target.corner->fluids &&
        !voxelCornerEnsureFluidStorage(target.corner)) {
        return false;
    }

    FluidCell destinationFluid = target.fluid;

    if (voxelFluidIsEmpty(destinationFluid)) {
        destinationFluid = (FluidCell) {
            .type = (uint8_t)type
        };
    }

    destinationFluid.amount += move->amount;
    destinationFluid.evaporationTicks = 0;
    destinationFluid.flowTicks = 0;

    FluidCell sourceFluid = source.fluid;
    sourceFluid.amount -= move->amount;
    sourceFluid.evaporationTicks = 0;
    sourceFluid.flowTicks = 0;

    if (sourceFluid.amount == 0)
        sourceFluid = (FluidCell){0};

    sourceFluid.evaporationTicks = 0;
    sourceFluid.flowTicks = 0;

    if (sourceFluid.amount == 0)
        sourceFluid = (FluidCell){0};

    /*
     * Destination first, source second. The source update
     * does not allocate, so this preserves volume.
     */
    if (!voxelCornerSetFluid(
        target.corner,
        target.x,
        target.y,
        target.z,
        destinationFluid
    )) {
        return false;
    }

    if (!voxelCornerSetFluid(
        source.corner,
        source.x,
        source.y,
        source.z,
        sourceFluid
    )) {
        /*
         * This should not happen after the source has been
         * validated. Restore the destination if it does.
         */
        FluidCell rollback = destinationFluid;
        rollback.amount -= move->amount;

        if (rollback.amount == 0)
            rollback = (FluidCell){0};

        voxelCornerSetFluid(
            target.corner,
            target.x,
            target.y,
            target.z,
            rollback
        );

        return false;
    }

    fluidCoordListPush(
        &dirtyCorners,
        (FluidCoord) {
            fluidFloorDiv32(move->from.x),
            fluidFloorDiv32(move->from.y),
            fluidFloorDiv32(move->from.z)
        }
    );

    fluidCoordListPush(
        &dirtyCorners,
        (FluidCoord) {
            fluidFloorDiv32(move->to.x),
            fluidFloorDiv32(move->to.y),
            fluidFloorDiv32(move->to.z)
        }
    );

    /*
     * Wake both sides and their neighbours. This lets fluid
     * continue flowing without scanning the whole world.
     */
    fluidQueueCellAndNeighbors(&nextCells, move->from);
    fluidQueueCellAndNeighbors(&nextCells, move->to);

    return true;
}

/* -------------------------------------------------- */
/* Source replenishment                                */
/* -------------------------------------------------- */

static void fluidReplenishSource(
    FluidCellRef *cell,
    FluidCoord coord
) {
    if (!cell || !voxelFluidIsSource(cell->fluid))
        return;

    if (cell->fluid.type != FLUID_WATER)
        return;

    uint16_t capacity = fluidGetCapacity(cell->block);

    uint16_t target = capacity / 2;

    if (target > capacity)
        target = capacity;

    if (cell->fluid.amount >= target)
        return;

    FluidCell replenished = cell->fluid;
    replenished.amount = target;

    if (voxelCornerSetFluid(
        cell->corner,
        cell->x,
        cell->y,
        cell->z,
        replenished
    )) {
        fluidCoordListPush(
            &dirtyCorners,
            (FluidCoord) {
                fluidFloorDiv32(coord.x),
                fluidFloorDiv32(coord.y),
                fluidFloorDiv32(coord.z)
            }
        );
    }
}

static bool fluidSetBlock(
    Corner *corner,
    size_t index,
    Block block
) {
    if (!corner || index >= CORNER_PADDED_VOLUME)
        return false;

    if (block.type != BLOCK_AIR &&
        !voxelCornerEnsureBlockStorage(corner)) {
        return false;
    }

    if (!corner->blocks && block.type == BLOCK_AIR)
        return true;

    Block previous = corner->blocks
        ? corner->blocks[index]
        : voxelBlockCreate(BLOCK_AIR);

    if (SDL_memcmp(&previous, &block, sizeof(Block)) == 0)
        return true;

    corner->blocks[index] = block;

    corner->dirty = true;
    corner->collisionDirty = true;
    corner->hasBlocks = true;

    ++corner->blockRevision;

    voxelCornerReleaseIfEmpty(corner);

    return true;
}

static void fluidCompactDirtyCorners(void)
{
    if (dirtyCorners.read == 0)
        return;

    size_t remaining =
        dirtyCorners.count - dirtyCorners.read;

    if (remaining > 0) {
        SDL_memmove(
            dirtyCorners.items,
            dirtyCorners.items + dirtyCorners.read,
            remaining * sizeof(FluidCoord)
        );
    }

    dirtyCorners.count = remaining;
    dirtyCorners.read = 0;
}

static bool fluidUpdateEvaporation(
    FluidCellRef *cell,
    FluidCoord coord
) {
    if (!cell || voxelFluidIsEmpty(cell->fluid))
        return false;

    FluidCell fluid = cell->fluid;

    if (fluid.flags & (FLUID_FLAG_STATIC | FLUID_FLAG_SOURCE)) {
        if (fluid.evaporationTicks != 0) {
            voxelCornerSetFluidSimulationState(
                cell->corner,
                cell->index,
                0,
                fluid.flowTicks
            );
        }

        return false;
    }

    const FluidDefinition *definition =
        voxelFluidGetDefinition((FluidType)fluid.type);

    if (
        !definition ||
        definition->evaporationTime <= 0.0f ||
        fluid.amount > definition->minimumEvaporationAmount
    ) {
        if (fluid.evaporationTicks != 0) {
            voxelCornerSetFluidSimulationState(
                cell->corner,
                cell->index,
                0,
                fluid.flowTicks
            );
        }

        return false;
    }

    uint32_t lifetime = (uint32_t)ceilf(
        definition->evaporationTime / FLUID_SIM_INTERVAL
    );

    if (lifetime == 0)
        return false;

    if (fluid.evaporationTicks < UINT16_MAX)
        ++fluid.evaporationTicks;

    if (fluid.evaporationTicks < lifetime) {
        voxelCornerSetFluidSimulationState(
            cell->corner,
            cell->index,
            fluid.evaporationTicks,
            fluid.flowTicks
        );

        return true;
    }

    switch (definition->evaporationResult) {
        case FLUID_EVAPORATION_FLUID: {
            FluidCell replacement = {
                .amount = definition->evaporationAmount
                    ? definition->evaporationAmount
                    : fluid.amount,
                .type = (uint8_t)definition->evaporationFluid,
                .flags = 0
            };

            return voxelCornerSetFluid(
                cell->corner,
                cell->x,
                cell->y,
                cell->z,
                replacement
            );
        }

        case FLUID_EVAPORATION_BLOCK: {
            /*
             * Remove the fluid first, then replace the block.
             * The block helper must mark block mesh and
             * collision data dirty.
             */
            if (!voxelCornerSetFluid(
                cell->corner,
                cell->x,
                cell->y,
                cell->z,
                (FluidCell){0}
            )) {
                return false;
            }

            return fluidSetBlock(
                cell->corner,
                cell->index,
                voxelBlockCreate(definition->evaporationBlock)
            );
        }

        case FLUID_EVAPORATION_DISAPPEAR:
        default:
            voxelCornerSetFluid(
                cell->corner,
                cell->x,
                cell->y,
                cell->z,
                (FluidCell){0}
            );

            return false;
    }
}

static bool fluidAdvanceFlowTimer(FluidCellRef *cell)
{
    if (!cell || voxelFluidIsEmpty(cell->fluid))
        return false;

    const FluidDefinition *definition =
        voxelFluidGetDefinition((FluidType)cell->fluid.type);

    if (!definition || definition->viscosity <= 1)
        return true;

    uint8_t ticks = cell->fluid.flowTicks;

    if (ticks + 1 < definition->viscosity) {
        voxelCornerSetFluidSimulationState(
            cell->corner,
            cell->index,
            cell->fluid.evaporationTicks,
            ticks + 1
        );

        return false;
    }

    voxelCornerSetFluidSimulationState(
        cell->corner,
        cell->index,
        cell->fluid.evaporationTicks,
        0
    );

    return true;
}

/* -------------------------------------------------- */
/* Public API                                          */
/* -------------------------------------------------- */

void fluidSimulationActivateCorner(
    Corner *corner,
    int64_t cornerX,
    int64_t cornerY,
    int64_t cornerZ
) {
    if (!corner || !corner->fluids)
        return;

    for (int z = 0; z < CORNER_SIZE; ++z) {
        for (int y = 0; y < CORNER_SIZE; ++y) {
            for (int x = 0; x < CORNER_SIZE; ++x) {
                FluidCell fluid = voxelCornerGetFluid(
                    corner,
                    x,
                    y,
                    z
                );

                if (
                    voxelFluidIsEmpty(fluid) ||
                    (fluid.flags & FLUID_FLAG_STATIC)
                ) {
                    continue;
                }

                FluidCoord coord = {
                    cornerX * CORNER_SIZE + x,
                    cornerY * CORNER_SIZE + y,
                    cornerZ * CORNER_SIZE + z
                };

                fluidCoordListPush(&activeCells, coord);
            }
        }
    }
}

void fluidSimulationWakeCorner(
    Corner *corner,
    int64_t cornerX,
    int64_t cornerY,
    int64_t cornerZ
) {
    fluidSimulationActivateCorner(
        corner,
        cornerX,
        cornerY,
        cornerZ
    );
}

void fluidSimulationUpdate(VoxelWorld *world, float dt)
{
    if (!world || dt <= 0.0f)
        return;

    simulationAccumulator += dt;

    int steps = 0;

    while (
        simulationAccumulator >= FLUID_SIM_INTERVAL &&
        steps < FLUID_SIM_MAX_STEPS
    ) {
        simulationAccumulator -= FLUID_SIM_INTERVAL;
        ++simulationTick;
        ++steps;

        fluidCoordListSortUnique(&activeCells);

        plannedMoves.count = 0;
        nextCells.count = 0;

        /*
         * Phase one: plan transfers using the current state.
         * No fluid amounts are changed during this pass.
         */
        size_t activeCount = activeCells.count;
        size_t processCount = activeCount;

        if (processCount > FLUID_SIM_MAX_ACTIVE_CELLS_PER_STEP)
            processCount = FLUID_SIM_MAX_ACTIVE_CELLS_PER_STEP;

        if (activeCount > 0)
            activeRead %= activeCount;
        else
            activeRead = 0;

        for (size_t i = 0; i < processCount; ++i) {
            size_t index = (activeRead + i) % activeCount;
            FluidCoord coord = activeCells.items[index];

            FluidCellRef cell;

            if (!fluidFindCell(world, coord, &cell))
                continue;

            if (voxelFluidIsEmpty(cell.fluid))
                continue;

            fluidReplenishSource(&cell, coord);

            if (!fluidFindCell(world, coord, &cell))
                continue;

            if (voxelFluidIsEmpty(cell.fluid))
                continue;

            bool evaporating = fluidUpdateEvaporation(
                &cell,
                coord
            );

            if (evaporating) {
                fluidCoordListPush(&nextCells, coord);
                continue;
            }

            /*
            * The cell may have been removed by evaporation.
            */
            if (!fluidFindCell(world, coord, &cell))
                continue;

            if (voxelFluidIsEmpty(cell.fluid))
                continue;

            if (!fluidAdvanceFlowTimer(&cell)) {
                fluidCoordListPush(&nextCells, coord);
                continue;
            }

            bool planned = fluidPlanMove(world, coord, &cell);

            if (!planned && voxelFluidIsSource(cell.fluid))
                fluidCoordListPush(&nextCells, coord);
        }

        size_t appliedMoves = 0;

        /*
         * Phase two: apply the planned transfers.
         */
        for (size_t i = 0; i < plannedMoves.count; ++i) {
            if (fluidApplyMove(world, &plannedMoves.items[i]))
                ++appliedMoves;
        }

    if (simulationTick % 10 == 0) {
        SDL_Log(
            "[Fluid] tick=%llu active=%zu planned=%zu applied=%zu next=%zu",
            (unsigned long long)simulationTick,
            activeCells.count,
            plannedMoves.count,
            appliedMoves,
            nextCells.count
        );

        if (plannedMoves.count > 0) {
            const FluidMove *move = &plannedMoves.items[0];

            SDL_Log(
                "[Fluid] first move: (%lld,%lld,%lld) -> (%lld,%lld,%lld), amount=%u",
                (long long)move->from.x,
                (long long)move->from.y,
                (long long)move->from.z,
                (long long)move->to.x,
                (long long)move->to.y,
                (long long)move->to.z,
                move->amount
            );
        }
    }

        /*
        * Preserve cells that weren't processed this step.
        * Otherwise the active queue loses everything beyond
        * FLUID_SIM_MAX_ACTIVE_CELLS_PER_STEP.
        */
        for (size_t i = processCount; i < activeCount; ++i) {
            size_t index = (activeRead + i) % activeCount;

            fluidCoordListPush(
                &nextCells,
                activeCells.items[index]
            );
        }

        fluidCoordListSortUnique(&nextCells);
        fluidCompactDirtyCorners();
        fluidCoordListSortUnique(&dirtyCorners);

        activeRead += processCount;

        if (nextCells.count > 0)
            activeRead %= nextCells.count;
        else
            activeRead = 0;

        /*
         * Keep the dirty-corner list available for the
         * renderer to consume.
         */
        FluidCoordList temp = activeCells;
        activeCells = nextCells;
        nextCells = temp;

        nextCells.count = 0;
    }
}

bool fluidSimulationPopDirtyCorner(
    int64_t *cornerX,
    int64_t *cornerY,
    int64_t *cornerZ
) {
    if (
        dirtyCorners.read >= dirtyCorners.count ||
        !cornerX || !cornerY || !cornerZ
    ) {
        if (dirtyCorners.read >= dirtyCorners.count) {
            dirtyCorners.read = 0;
            dirtyCorners.count = 0;
        }

        return false;
    }

    FluidCoord coord = dirtyCorners.items[dirtyCorners.read++];

    *cornerX = coord.x;
    *cornerY = coord.y;
    *cornerZ = coord.z;

    return true;
}

void fluidSimulationReset(void)
{
    SDL_free(activeCells.items);
    SDL_free(nextCells.items);
    SDL_free(dirtyCorners.items);
    SDL_free(plannedMoves.items);

    memset(&activeCells, 0, sizeof(activeCells));
    memset(&nextCells, 0, sizeof(nextCells));
    memset(&dirtyCorners, 0, sizeof(dirtyCorners));
    memset(&plannedMoves, 0, sizeof(plannedMoves));

    memset(capacityCache, 0, sizeof(capacityCache));

    simulationAccumulator = 0.0f;
    simulationTick = 0;
    activeRead = 0;
}

void fluidSimulationWakeBlock(
    VoxelWorld *world,
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ
) {
    if (!world)
        return;

    static const int8_t directions[7][3] = {
        {  0,  0,  0 },
        {  0, -1,  0 },
        {  0,  1,  0 },
        { -1,  0,  0 },
        {  1,  0,  0 },
        {  0,  0, -1 },
        {  0,  0,  1 }
    };

    for (int i = 0; i < 7; ++i) {
        FluidCoord candidateCoord = {
            worldX + directions[i][0],
            worldY + directions[i][1],
            worldZ + directions[i][2]
        };

        FluidCellRef candidate;

        if (!fluidFindCell(world, candidateCoord, &candidate))
            continue;

        /* Only create active fluid in genuinely empty air. */
        if (candidate.block.type != BLOCK_AIR)
            continue;

        if (!voxelFluidIsEmpty(candidate.fluid))
            continue;

        uint16_t capacity = fluidGetCapacity(candidate.block);

        if (capacity == 0)
            continue;

        bool foundStaticWater = false;

        for (int d = 1; d < 7; ++d) {
            FluidCoord neighborCoord = {
                candidateCoord.x + directions[d][0],
                candidateCoord.y + directions[d][1],
                candidateCoord.z + directions[d][2]
            };

            FluidCellRef neighbor;

            if (!fluidFindCell(world, neighborCoord, &neighbor))
                continue;

            if (
                !voxelFluidIsEmpty(neighbor.fluid) &&
                neighbor.fluid.type == FLUID_WATER &&
                (neighbor.fluid.flags & FLUID_FLAG_STATIC)
            ) {
                foundStaticWater = true;
                break;
            }
        }

        if (!foundStaticWater)
            continue;

        /*
         * The static reservoir remains untouched.
         *
         * Create a normal, active water source in the exposed
         * air cell. It can now flow and replenish normally.
         */
        uint16_t amount = capacity / 2;

        if (amount == 0)
            continue;

        FluidCell awakened = {
            .amount = amount,
            .type = FLUID_WATER,
            .flags = FLUID_FLAG_SOURCE
        };

        if (!voxelCornerSetFluid(
            candidate.corner,
            candidate.x,
            candidate.y,
            candidate.z,
            awakened
        )) {
            continue;
        }

        fluidCoordListPush(&activeCells, candidateCoord);

        fluidCoordListPush(
            &dirtyCorners,
            (FluidCoord) {
                fluidFloorDiv32(candidateCoord.x),
                fluidFloorDiv32(candidateCoord.y),
                fluidFloorDiv32(candidateCoord.z)
            }
        );
    }
}

void fluidSimulationActivateCell(
    VoxelWorld *world,
    int64_t worldX,
    int64_t worldY,
    int64_t worldZ
) {
    if (!world)
        return;

    FluidCoord coord = {
        worldX,
        worldY,
        worldZ
    };

    FluidCellRef cell;

    if (!fluidFindCell(world, coord, &cell))
        return;

    if (voxelFluidIsEmpty(cell.fluid))
        return;

    if (cell.fluid.flags & FLUID_FLAG_STATIC)
        return;

    fluidCoordListPush(&activeCells, coord);

    fluidCoordListPush(
        &dirtyCorners,
        (FluidCoord) {
            fluidFloorDiv32(worldX),
            fluidFloorDiv32(worldY),
            fluidFloorDiv32(worldZ)
        }
    );
}