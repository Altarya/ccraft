
#include "assembly.h"
#include "voxel_geometry.h"
#include "voxelWorld.h"
#include "window.h"

// --------------------------------------------------
// Internal structures
// --------------------------------------------------

typedef struct {
    int64_t x, y, z;
} AssemblyRegionKey;

typedef struct {
    float density;
    bool collidable;
    bool cancelsGravity;
} BlockPhysicsProperties;

typedef struct {
    PhysicsConvexHull hull;
    b3Vec3 *vertices;
} AssemblyHullStorage;

// Gameplay density values. These are relative values.
static const BlockPhysicsProperties blockPhysicsProperties[BLOCK_TYPE_COUNT] = {
    [BLOCK_AIR] = {
        .density = 0.0f,
        .collidable = false,
        .cancelsGravity = false
    },
    [BLOCK_GRASS] = {
        .density = 1.0f,
        .collidable = true,
        .cancelsGravity = false
    },
    [BLOCK_DIRT] = {
        .density = 1.2f,
        .collidable = true,
        .cancelsGravity = false
    },
    [BLOCK_STONE] = {
        .density = 2.5f,
        .collidable = true,
        .cancelsGravity = false
    },
    [BLOCK_CRYSTAL] = {
        .density = 1.3f,
        .collidable = true,
        .cancelsGravity = false
    },
    [BLOCK_GLASS] = {
        .density = 0.9f,
        .collidable = true,
        .cancelsGravity = false
    },
    [BLOCK_LANTERN] = {
        .density = 0.8f,
        .collidable = true,
        .cancelsGravity = false
    },
    [BLOCK_LEAVES] = {
        .density = 0.2f,
        .collidable = false,
        .cancelsGravity = false
    },
    [BLOCK_MARBLE] = {
        .density = 2.0f,
        .collidable = true,
        .cancelsGravity = false
    },
    [BLOCK_PLANKS] = {
        .density = 0.5f,
        .collidable = true,
        .cancelsGravity = false
    },
    [BLOCK_WOOD] = {
        .density = 0.75f,
        .collidable = true,
        .cancelsGravity = false
    },
    [BLOCK_BEDROCK] = {
        .density = 8.5f,
        .collidable = true,
        .cancelsGravity = false
    },
    [BLOCK_SAND] = {
        .density = 1.6f,
        .collidable = true,
        .cancelsGravity = false
    },
    [BLOCK_CLOUD] = {
        .density = 1.0f,
        .collidable = true,
        .cancelsGravity = true
    },
    [BLOCK_THICK_CLOUD] = {
        .density = 1.0f,
        .collidable = true,
        .cancelsGravity = true
    },
};

// --------------------------------------------------
// Coordinate helpers
// --------------------------------------------------

static int64_t floorDivCorner(int64_t value)
{
    int64_t quotient = value / CORNER_SIZE;
    int64_t remainder = value % CORNER_SIZE;

    if (remainder < 0)
        --quotient;

    return quotient;
}

static bool sameAssemblyRegion(
    const AssemblyRegionKey *a,
    const AssemblyRegionKey *b
) {
    return a->x == b->x &&
           a->y == b->y &&
           a->z == b->z;
}

static int compareAssemblyRegions(
    const void *a,
    const void *b
) {
    const AssemblyRegionKey *ra = a;
    const AssemblyRegionKey *rb = b;

    if (ra->x != rb->x)
        return (ra->x > rb->x) - (ra->x < rb->x);

    if (ra->y != rb->y)
        return (ra->y > rb->y) - (ra->y < rb->y);

    return (ra->z > rb->z) - (ra->z < rb->z);
}

// --------------------------------------------------
// Block validation
// --------------------------------------------------

static bool validBlock(Block block)
{
    if (block.type <= BLOCK_AIR ||
        block.type >= BLOCK_TYPE_COUNT)
        return false;

    if (block.shape >= BLOCK_SHAPE_COUNT ||
        block.rotation >= BLOCK_ROT_COUNT)
        return false;

    if (block.width > BLOCK_MAX_DIMENSION ||
        block.height > BLOCK_MAX_DIMENSION ||
        block.depth > BLOCK_MAX_DIMENSION)
        return false;

    return true;
}

// --------------------------------------------------
// Collision generation
// --------------------------------------------------

static void destroyHullStorage(
    AssemblyHullStorage *storage,
    size_t count
) {
    if (!storage)
        return;

    for (size_t i = 0; i < count; ++i)
        SDL_free(storage[i].vertices);

    SDL_free(storage);
}

/*
 * Build one convex hull per collidable block.
 *
 * The geometry builder produces block-local vertices. We translate
 * them into assembly-local coordinates before passing them to Box3D.
 *
 * Crossed planes and water do not produce collision.
 */
typedef struct {
    AssemblyBlockKey key;
    float density;
    bool consumed;
} CollisionCell;

static int compareCollisionCells(
    const void *a,
    const void *b
) {
    const CollisionCell *ca = a;
    const CollisionCell *cb = b;

    if (ca->key.x != cb->key.x)
        return (ca->key.x > cb->key.x) -
               (ca->key.x < cb->key.x);

    if (ca->key.y != cb->key.y)
        return (ca->key.y > cb->key.y) -
               (ca->key.y < cb->key.y);

    return (ca->key.z > cb->key.z) -
           (ca->key.z < cb->key.z);
}

static size_t findCollisionCell(
    const CollisionCell *cells,
    size_t count,
    int64_t x,
    int64_t y,
    int64_t z
) {
    size_t low = 0;
    size_t high = count;

    while (low < high) {
        size_t middle = low + (high - low) / 2;
        const AssemblyBlockKey *key = &cells[middle].key;

        int comparison = 0;

        if (key->x != x)
            comparison = (key->x > x) ? 1 : -1;
        else if (key->y != y)
            comparison = (key->y > y) ? 1 : -1;
        else if (key->z != z)
            comparison = (key->z > z) ? 1 : -1;

        if (comparison < 0)
            low = middle + 1;
        else if (comparison > 0)
            high = middle;
        else
            return middle;
    }

    return SIZE_MAX;
}

static bool collisionCoordinate(
    int64_t base,
    size_t offset,
    int64_t *result
) {
    if (offset > (size_t)INT64_MAX)
        return false;

    int64_t value = (int64_t)offset;

    if (base > INT64_MAX - value)
        return false;

    *result = base + value;
    return true;
}

static bool collisionCellAvailable(
    const CollisionCell *cells,
    size_t count,
    int64_t x,
    int64_t y,
    int64_t z,
    float density
) {
    size_t index = findCollisionCell(
        cells, count, x, y, z
    );

    return index != SIZE_MAX &&
           !cells[index].consumed &&
           cells[index].density == density;
}

/*
 * Greedily merge adjacent full cubes into rectangular boxes.
 *
 * Expansion order:
 *   1. X
 *   2. Y
 *   3. Z
 *
 * Every source cube is consumed exactly once.
 */
static bool buildMergedCollisionBoxes(
    CollisionCell *cells,
    size_t cellCount,
    PhysicsBox *boxes,
    size_t *boxCountOut
) {
    if (!boxCountOut)
        return false;

    *boxCountOut = 0;

    if (cellCount == 0)
        return true;

    qsort(
        cells,
        cellCount,
        sizeof(*cells),
        compareCollisionCells
    );

    size_t boxCount = 0;

    for (size_t i = 0; i < cellCount; ++i) {
        CollisionCell *seed = &cells[i];

        if (seed->consumed)
            continue;

        const int64_t x = seed->key.x;
        const int64_t y = seed->key.y;
        const int64_t z = seed->key.z;
        const float density = seed->density;

        size_t width = 1;
        size_t height = 1;
        size_t depth = 1;

        int64_t targetX;
        int64_t targetY;
        int64_t targetZ;

        // Expand along X.
        while (width < cellCount &&
               collisionCoordinate(x, width, &targetX) &&
               collisionCellAvailable(
                   cells, cellCount,
                   targetX, y, z,
                   density
               )) {
            ++width;
        }

        // Expand along Y if the entire next row is available.
        while (height < cellCount) {
            if (!collisionCoordinate(y, height, &targetY))
                break;

            bool canExpand = true;

            for (size_t dx = 0; dx < width; ++dx) {
                if (!collisionCoordinate(x, dx, &targetX) ||
                    !collisionCellAvailable(
                        cells, cellCount,
                        targetX, targetY, z,
                        density
                    )) {
                    canExpand = false;
                    break;
                }
            }

            if (!canExpand)
                break;

            ++height;
        }

        // Expand along Z if the entire next plane is available.
        while (depth < cellCount) {
            if (!collisionCoordinate(z, depth, &targetZ))
                break;

            bool canExpand = true;

            for (size_t dy = 0; dy < height && canExpand; ++dy) {
                if (!collisionCoordinate(y, dy, &targetY)) {
                    canExpand = false;
                    break;
                }

                for (size_t dx = 0; dx < width; ++dx) {
                    if (!collisionCoordinate(x, dx, &targetX) ||
                        !collisionCellAvailable(
                            cells, cellCount,
                            targetX, targetY, targetZ,
                            density
                        )) {
                        canExpand = false;
                        break;
                    }
                }
            }

            if (!canExpand)
                break;

            ++depth;
        }

        // Mark every voxel in the resulting box as consumed.
        for (size_t dz = 0; dz < depth; ++dz) {
            if (!collisionCoordinate(z, dz, &targetZ))
                return false;

            for (size_t dy = 0; dy < height; ++dy) {
                if (!collisionCoordinate(y, dy, &targetY))
                    return false;

                for (size_t dx = 0; dx < width; ++dx) {
                    if (!collisionCoordinate(x, dx, &targetX))
                        return false;

                    size_t index = findCollisionCell(
                        cells,
                        cellCount,
                        targetX,
                        targetY,
                        targetZ
                    );

                    if (index == SIZE_MAX ||
                        cells[index].consumed ||
                        cells[index].density != density)
                        return false;

                    cells[index].consumed = true;
                }
            }
        }

        // Calculate the box center in assembly-local coordinates.
        double centerX = (double)x + (double)width * 0.5;
        double centerY = (double)y + (double)height * 0.5;
        double centerZ = (double)z + (double)depth * 0.5;

        if (!isfinite(centerX) ||
            !isfinite(centerY) ||
            !isfinite(centerZ) ||
            fabs(centerX) > FLT_MAX ||
            fabs(centerY) > FLT_MAX ||
            fabs(centerZ) > FLT_MAX)
            return false;

        boxes[boxCount++] = (PhysicsBox) {
            .center = {
                (float)centerX,
                (float)centerY,
                (float)centerZ
            },
            .halfExtents = {
                (float)width * 0.5f,
                (float)height * 0.5f,
                (float)depth * 0.5f
            },
            .density = density
        };
    }

    *boxCountOut = boxCount;
    return true;
}

static bool isFullCollisionCube(Block block)
{
    return block.shape == BLOCK_SHAPE_CUBE &&
           block.width == BLOCK_MAX_DIMENSION &&
           block.height == BLOCK_MAX_DIMENSION &&
           block.depth == BLOCK_MAX_DIMENSION;
}

/*
 * Produces:
 *   - greedily merged PhysicsBox shapes for full cubes;
 *   - convex hulls for special shapes.
 */
static bool buildCollisionGeometry(
    const VoxelAssembly *assembly,
    PhysicsBox **boxesOut,
    size_t *boxCountOut,
    AssemblyHullStorage **hullsOut,
    size_t *hullCountOut,
    bool *hasCloudOut
) {
    if (!assembly ||
        !boxesOut ||
        !boxCountOut ||
        !hullsOut ||
        !hullCountOut ||
        !hasCloudOut)
        return false;

    *boxesOut = NULL;
    *boxCountOut = 0;
    *hullsOut = NULL;
    *hullCountOut = 0;
    *hasCloudOut = false;

    size_t collidableCount = 0;

    for (c_each(it, AssemblyBlockMap, assembly->blocks)) {
        Block block = it.ref->second;

        if (!validBlock(block))
            return false;

        const BlockPhysicsProperties *properties =
            &blockPhysicsProperties[block.type];

        if (properties->cancelsGravity)
            *hasCloudOut = true;

        if (properties->collidable &&
            voxelBlockHasCollision(block))
            ++collidableCount;
    }

    if (collidableCount == 0)
        return true;

    if (collidableCount > SIZE_MAX / sizeof(CollisionCell) ||
        collidableCount > SIZE_MAX / sizeof(PhysicsBox) ||
        collidableCount > SIZE_MAX / sizeof(AssemblyHullStorage))
        return false;

    CollisionCell *cells = SDL_malloc(
        collidableCount * sizeof(*cells)
    );

    PhysicsBox *boxes = SDL_malloc(
        collidableCount * sizeof(*boxes)
    );

    AssemblyHullStorage *hulls = SDL_calloc(
        collidableCount,
        sizeof(*hulls)
    );

    if (!cells || !boxes || !hulls) {
        SDL_free(cells);
        SDL_free(boxes);
        SDL_free(hulls);
        return false;
    }

    size_t cellCount = 0;
    size_t hullCount = 0;

    for (c_each(it, AssemblyBlockMap, assembly->blocks)) {
        Block block = it.ref->second;

        const BlockPhysicsProperties *properties =
            &blockPhysicsProperties[block.type];

        if (!properties->collidable ||
            !voxelBlockHasCollision(block))
            continue;

        if (!(properties->density > 0.0f) ||
            !isfinite(properties->density))
            goto fail;

        if (isFullCollisionCube(block)) {
            cells[cellCount++] = (CollisionCell) {
                .key = it.ref->first,
                .density = properties->density,
                .consumed = false
            };

            continue;
        }

        // Special shapes retain their individual convex hulls.
        VoxelGeometry geometry = {0};

        if (!voxelBuildBlockGeometry(block, &geometry))
            goto fail;

        if (geometry.vertexCount == 0) {
            voxelGeometryDestroy(&geometry);
            continue;
        }

        if (geometry.vertexCount < 4 ||
            geometry.vertexCount > INT_MAX ||
            sizeof(geometry.vertexCount) > SIZE_MAX / sizeof(b3Vec3)) {
            voxelGeometryDestroy(&geometry);
            goto fail;
        }

        b3Vec3 *vertices = SDL_malloc(
            (size_t)geometry.vertexCount * sizeof(*vertices)
        );

        if (!vertices) {
            voxelGeometryDestroy(&geometry);
            goto fail;
        }

        for (uint32_t i = 0; i < geometry.vertexCount; ++i) {
            const Vertex3D *source = &geometry.vertices[i];

            double x = (double)source->x +
                       (double)it.ref->first.x;

            double y = (double)source->y +
                       (double)it.ref->first.y;

            double z = (double)source->z +
                       (double)it.ref->first.z;

            if (!isfinite(x) ||
                !isfinite(y) ||
                !isfinite(z) ||
                fabs(x) > FLT_MAX ||
                fabs(y) > FLT_MAX ||
                fabs(z) > FLT_MAX) {
                SDL_free(vertices);
                voxelGeometryDestroy(&geometry);
                goto fail;
            }

            vertices[i] = (b3Vec3) {
                (float)x,
                (float)y,
                (float)z
            };
        }

        hulls[hullCount].vertices = vertices;

        hulls[hullCount].hull = (PhysicsConvexHull) {
            .vertices = vertices,
            .vertexCount = (int)geometry.vertexCount,
            .density = properties->density
        };

        ++hullCount;

        voxelGeometryDestroy(&geometry);
    }

    size_t boxCount = 0;

    if (!buildMergedCollisionBoxes(
        cells,
        cellCount,
        boxes,
        &boxCount
    ))
        goto fail;

    SDL_free(cells);

    *boxesOut = boxes;
    *boxCountOut = boxCount;
    *hullsOut = hulls;
    *hullCountOut = hullCount;

    return true;

fail:
    SDL_free(cells);
    SDL_free(boxes);
    destroyHullStorage(hulls, collidableCount);

    *hasCloudOut = false;

    return false;
}

// --------------------------------------------------
// Assembly mesh regions
// --------------------------------------------------

static bool buildAssemblyRegionMesh(
    const AssemblyBlockMap *blockMap,
    const AssemblyRegionKey *region,
    VoxelMesh *out
) {
    if (!blockMap || !region || !out)
        return false;

    memset(out, 0, sizeof(*out));

    /*
     * This mesher currently generates independent block faces and
     * does not perform neighbor-face culling. Consequently, padding
     * is not needed here. We populate only the region interior.
     *
     * Using floorDivCorner() instead of subtracting arbitrary
     * int64_t coordinates also avoids signed subtraction overflow.
     */
    Block blocks[CORNER_PADDED_VOLUME] = {0};

    int64_t baseX = region->x * CORNER_SIZE;
    int64_t baseY = region->y * CORNER_SIZE;
    int64_t baseZ = region->z * CORNER_SIZE;

    for (c_each(it, AssemblyBlockMap, *blockMap)) {
        const AssemblyBlockKey *key = &it.ref->first;

        int64_t x = key->x - baseX;
        int64_t y = key->y - baseY;
        int64_t z = key->z - baseZ;

        /*
        * Include the one-block border around this region.
        * These blocks are used for visibility tests only.
        */
        if (
            x < -1 || x > CORNER_SIZE ||
            y < -1 || y > CORNER_SIZE ||
            z < -1 || z > CORNER_SIZE
        )
            continue;

        Block block = it.ref->second;

        if (!validBlock(block))
            return false;

        blocks[CORNER_INDEX(
            (int)x + CORNER_PAD,
            (int)y + CORNER_PAD,
            (int)z + CORNER_PAD
        )] = block;
    }

    return voxelBuildMeshFromBlocks(blocks, out, false);
}

static bool appendAssemblyRegionMesh(
    Mesh *destination,
    const Mesh *source,
    const AssemblyRegionKey *region
) {
    if (!destination || !source || !region)
        return false;

    if (source->vertexCount == 0)
        return true;

    if (!source->vertices ||
        (source->indexCount > 0 && !source->indices))
        return false;

    if (source->vertexCount > UINT32_MAX - destination->vertexCount ||
        source->indexCount > UINT32_MAX - destination->indexCount)
        return false;

    for (uint32_t i = 0; i < source->indexCount; ++i) {
        if (source->indices[i] >= source->vertexCount)
            return false;
    }

    const uint32_t oldVertexCount = destination->vertexCount;
    const uint32_t oldIndexCount = destination->indexCount;

    const size_t newVertexCount =
        (size_t)oldVertexCount + source->vertexCount;

    const size_t newIndexCount =
        (size_t)oldIndexCount + source->indexCount;

    if (newVertexCount > SIZE_MAX / sizeof(Vertex3D) ||
        newIndexCount > SIZE_MAX / sizeof(uint32_t))
        return false;

    /*
     * Calculate region offsets in double precision before converting
     * to float. This avoids overflowing the int64_t multiplication.
     */
    double dx = (double)region->x * CORNER_SIZE;
    double dy = (double)region->y * CORNER_SIZE;
    double dz = (double)region->z * CORNER_SIZE;

    if (!isfinite(dx) || !isfinite(dy) || !isfinite(dz) ||
        fabs(dx) > FLT_MAX ||
        fabs(dy) > FLT_MAX ||
        fabs(dz) > FLT_MAX)
        return false;

    float offsetX = (float)dx;
    float offsetY = (float)dy;
    float offsetZ = (float)dz;

    /*
     * Allocate both new arrays before replacing either old pointer.
     * This leaves the original destination intact on allocation
     * failure.
     */
    Vertex3D *vertices = SDL_malloc(
        newVertexCount * sizeof(Vertex3D)
    );

    uint32_t *indices = NULL;

    if (newIndexCount > 0) {
        indices = SDL_malloc(
            newIndexCount * sizeof(uint32_t)
        );
    }

    if (!vertices || (newIndexCount > 0 && !indices)) {
        SDL_free(vertices);
        SDL_free(indices);
        return false;
    }

    if (oldVertexCount > 0) {
        memcpy(
            vertices,
            destination->vertices,
            (size_t)oldVertexCount * sizeof(Vertex3D)
        );
    }

    if (oldIndexCount > 0) {
        memcpy(
            indices,
            destination->indices,
            (size_t)oldIndexCount * sizeof(uint32_t)
        );
    }

    for (uint32_t i = 0; i < source->vertexCount; ++i) {
        Vertex3D vertex = source->vertices[i];

        vertex.x += offsetX;
        vertex.y += offsetY;
        vertex.z += offsetZ;

        vertices[oldVertexCount + i] = vertex;
    }

    for (uint32_t i = 0; i < source->indexCount; ++i) {
        indices[oldIndexCount + i] =
            oldVertexCount + source->indices[i];
    }

    SDL_free(destination->vertices);
    SDL_free(destination->indices);

    destination->vertices = vertices;
    destination->indices = indices;
    destination->vertexCount = (uint32_t)newVertexCount;
    destination->indexCount = (uint32_t)newIndexCount;

    return true;
}

// --------------------------------------------------
// Assembly lifecycle
// --------------------------------------------------

VoxelAssembly *voxelAssemblyInit(uint64_t id)
{
    VoxelAssembly *assembly = SDL_calloc(
        1,
        sizeof(*assembly)
    );

    if (!assembly)
        return NULL;

    assembly->id = id;
    assembly->blocks = AssemblyBlockMap_init();

    assembly->opaqueGpuMesh.vertexBuffer.idx = UINT16_MAX;
    assembly->opaqueGpuMesh.indexBuffer.idx = UINT16_MAX;

    assembly->translucentGpuMesh.vertexBuffer.idx = UINT16_MAX;
    assembly->translucentGpuMesh.indexBuffer.idx = UINT16_MAX;

    assembly->physicsBody = b3_nullBodyId;

    assembly->dirty = true;
    assembly->gpuDirty = true;
    assembly->collisionDirty = true;

    AUC++;

    return assembly;
}

void voxelAssemblyDestroy(VoxelAssembly *assembly)
{
    if (!assembly)
        return;

    physicsDestroyBody(assembly->physicsBody);

    rendererDestroyMesh(&assembly->opaqueGpuMesh);
    rendererDestroyMesh(&assembly->translucentGpuMesh);

    voxelMeshDestroy(&assembly->mesh);

    AssemblyBlockMap_drop(&assembly->blocks);

    SDL_free(assembly);

    AUC++;
}

// --------------------------------------------------
// Assembly block operations
// --------------------------------------------------

bool voxelAssemblySetBlockShape(
    VoxelAssembly *assembly,
    int64_t x,
    int64_t y,
    int64_t z,
    Block block
) {
    if (!assembly || !validBlock(block))
        return false;

    AssemblyBlockKey key = {
        .x = x,
        .y = y,
        .z = z
    };

    AssemblyBlockMap_insert(
        &assembly->blocks,
        key,
        block
    );

    assembly->dirty = true;
    assembly->gpuDirty = true;
    assembly->collisionDirty = true;

    if (assembly->world)
        voxelWorldQueueAssembly(assembly->world, assembly);

    return true;
}

bool voxelAssemblySetBlock(
    VoxelAssembly *assembly,
    int64_t x,
    int64_t y,
    int64_t z,
    BlockType type
) {
    if (type <= BLOCK_AIR || type >= BLOCK_TYPE_COUNT)
        return false;

    return voxelAssemblySetBlockShape(
        assembly,
        x,
        y,
        z,
        voxelBlockCreate(type)
    );
}

Block voxelAssemblyGetBlock(
    const VoxelAssembly *assembly,
    int64_t x,
    int64_t y,
    int64_t z
) {
    if (!assembly)
        return voxelBlockCreate(BLOCK_AIR);

    AssemblyBlockKey key = {
        .x = x,
        .y = y,
        .z = z
    };

    AssemblyBlockMap_iter it = AssemblyBlockMap_find(
        (AssemblyBlockMap *)&assembly->blocks,
        key
    );

    if (!it.ref)
        return voxelBlockCreate(BLOCK_AIR);

    return it.ref->second;
}

bool voxelAssemblyRemoveBlock(
    VoxelAssembly *assembly,
    int64_t x,
    int64_t y,
    int64_t z
) {
    if (!assembly)
        return false;

    AssemblyBlockKey key = {
        .x = x,
        .y = y,
        .z = z
    };

    AssemblyBlockMap_iter it = AssemblyBlockMap_find(
        &assembly->blocks,
        key
    );

    if (!it.ref)
        return false;

    AssemblyBlockMap_erase_at(
        &assembly->blocks,
        it
    );

    assembly->dirty = true;
    assembly->gpuDirty = true;
    assembly->collisionDirty = true;

    if (assembly->world)
        voxelWorldQueueAssembly(assembly->world, assembly);

    return true;
}

// --------------------------------------------------
// Assembly visual mesh
// --------------------------------------------------

bool voxelAssemblyRebuildMesh(VoxelAssembly *assembly)
{
    if (!assembly)
        return false;

    size_t blockCount = 0;

    for (c_each(it, AssemblyBlockMap, assembly->blocks)) {
        if (blockCount == SIZE_MAX)
            return false;

        ++blockCount;
    }

    if (blockCount > SIZE_MAX / sizeof(AssemblyRegionKey))
        return false;

    AssemblyRegionKey *regions = NULL;

    if (blockCount > 0) {
        regions = SDL_malloc(
            blockCount * sizeof(*regions)
        );

        if (!regions)
            return false;
    }

    size_t regionCount = 0;

    for (c_each(it, AssemblyBlockMap, assembly->blocks)) {
        const AssemblyBlockKey *key = &it.ref->first;

        regions[regionCount++] = (AssemblyRegionKey) {
            .x = floorDivCorner(key->x),
            .y = floorDivCorner(key->y),
            .z = floorDivCorner(key->z)
        };
    }

    if (regionCount > 1) {
        qsort(
            regions,
            regionCount,
            sizeof(*regions),
            compareAssemblyRegions
        );
    }

    // Remove duplicate region coordinates.
    size_t uniqueCount = 0;

    for (size_t i = 0; i < regionCount; ++i) {
        if (uniqueCount == 0 ||
            !sameAssemblyRegion(
                &regions[i],
                &regions[uniqueCount - 1]
            )) {
            regions[uniqueCount++] = regions[i];
        }
    }

    VoxelMesh generated = {0};

    for (size_t i = 0; i < uniqueCount; ++i) {
        VoxelMesh regionMesh = {0};

        if (!buildAssemblyRegionMesh(
            &assembly->blocks,
            &regions[i],
            &regionMesh
        )) {
            voxelMeshDestroy(&regionMesh);
            goto fail;
        }

        bool appended =
            appendAssemblyRegionMesh(
                &generated.opaque,
                &regionMesh.opaque,
                &regions[i]
            ) &&
            appendAssemblyRegionMesh(
                &generated.translucent,
                &regionMesh.translucent,
                &regions[i]
            );

        voxelMeshDestroy(&regionMesh);

        if (!appended)
            goto fail;
    }

    SDL_free(regions);
    regions = NULL;

    GPUMesh generatedOpaqueGPU = {0};
    GPUMesh generatedTranslucentGPU = {0};

    generatedOpaqueGPU.vertexBuffer.idx = UINT16_MAX;
    generatedOpaqueGPU.indexBuffer.idx = UINT16_MAX;

    generatedTranslucentGPU.vertexBuffer.idx = UINT16_MAX;
    generatedTranslucentGPU.indexBuffer.idx = UINT16_MAX;

    if (generated.opaque.indexCount > 0) {
        if (!rendererUploadMesh(
            &generatedOpaqueGPU,
            &generated.opaque
        )) {
            goto upload_fail;
        }
    }

    if (generated.translucent.indexCount > 0) {
        if (!rendererUploadMesh(
            &generatedTranslucentGPU,
            &generated.translucent
        )) {
            goto upload_fail;
        }
    }

    /* Both replacements are ready. Swap them atomically. */
    voxelMeshDestroy(&assembly->mesh);

    rendererDestroyMesh(&assembly->opaqueGpuMesh);
    rendererDestroyMesh(&assembly->translucentGpuMesh);

    assembly->mesh = generated;

    assembly->opaqueGpuMesh = generatedOpaqueGPU;
    assembly->translucentGpuMesh = generatedTranslucentGPU;

    assembly->dirty = false;
    assembly->gpuDirty = false;

    return true;

    upload_fail:
    rendererDestroyMesh(&generatedOpaqueGPU);
    rendererDestroyMesh(&generatedTranslucentGPU);

    fail:
    SDL_free(regions);
    voxelMeshDestroy(&generated);

    return false;
}

// --------------------------------------------------
// Assembly GPU mesh
// --------------------------------------------------

bool voxelAssemblyRebuildGPU(VoxelAssembly *assembly)
{
    if (!assembly)
        return false;

    GPUMesh newOpaqueGPU = {0};
    GPUMesh newTranslucentGPU = {0};

    newOpaqueGPU.vertexBuffer.idx = UINT16_MAX;
    newOpaqueGPU.indexBuffer.idx = UINT16_MAX;

    newTranslucentGPU.vertexBuffer.idx = UINT16_MAX;
    newTranslucentGPU.indexBuffer.idx = UINT16_MAX;

    if (assembly->mesh.opaque.indexCount > 0) {
        if (!rendererUploadMesh(
            &newOpaqueGPU,
            &assembly->mesh.opaque
        )) {
            goto fail;
        }
    }

    if (assembly->mesh.translucent.indexCount > 0) {
        if (!rendererUploadMesh(
            &newTranslucentGPU,
            &assembly->mesh.translucent
        )) {
            goto fail;
        }
    }

    rendererDestroyMesh(&assembly->opaqueGpuMesh);
    rendererDestroyMesh(&assembly->translucentGpuMesh);

    assembly->opaqueGpuMesh = newOpaqueGPU;
    assembly->translucentGpuMesh = newTranslucentGPU;

    assembly->gpuDirty = false;

    return true;

fail:
    rendererDestroyMesh(&newOpaqueGPU);
    rendererDestroyMesh(&newTranslucentGPU);
    return false;
}

// --------------------------------------------------
// Assembly physics collision
// --------------------------------------------------

bool voxelAssemblyRebuildCollision(VoxelAssembly *assembly)
{
    if (!assembly)
        return false;

    PhysicsBox *boxes = NULL;
    size_t boxCount = 0;

    AssemblyHullStorage *storage = NULL;
    size_t hullCount = 0;

    bool hasCloud = false;

    if (!buildCollisionGeometry(
        assembly,
        &boxes,
        &boxCount,
        &storage,
        &hullCount,
        &hasCloud
    )) {
        return false;
    }

    // No collision geometry means no physics body.
    if (boxCount == 0 && hullCount == 0) {
        physicsDestroyBody(assembly->physicsBody);

        assembly->physicsBody = b3_nullBodyId;
        assembly->collisionDirty = false;

        SDL_free(boxes);
        destroyHullStorage(storage, hullCount);

        return true;
    }

    if (hullCount > SIZE_MAX / sizeof(PhysicsConvexHull)) {
        SDL_free(boxes);
        destroyHullStorage(storage, hullCount);
        return false;
    }

    PhysicsConvexHull *hulls = NULL;

    if (hullCount > 0) {
        hulls = SDL_malloc(
            hullCount * sizeof(*hulls)
        );

        if (!hulls) {
            SDL_free(boxes);
            destroyHullStorage(storage, hullCount);
            return false;
        }

        for (size_t i = 0; i < hullCount; ++i)
            hulls[i] = storage[i].hull;
    }

    // Preserve the existing physics state.
    b3Pos position = assembly->position;
    b3Quat rotation = b3Quat_identity;

    b3Vec3 linearVelocity = {0};
    b3Vec3 angularVelocity = {0};

    bool wasAwake = true;

    const bool hadBody =
        b3Body_IsValid(assembly->physicsBody);

    if (hadBody) {
        b3WorldTransform transform =
            b3Body_GetTransform(assembly->physicsBody);

        position = transform.p;
        rotation = transform.q;

        linearVelocity =
            b3Body_GetLinearVelocity(assembly->physicsBody);

        angularVelocity =
            b3Body_GetAngularVelocity(assembly->physicsBody);

        wasAwake =
            b3Body_IsAwake(assembly->physicsBody);
    }

    const float gravityScale = hasCloud ? 0.0f : 1.0f;

    b3BodyId newBody = physicsCreateDynamicCompound(
        position,
        boxes,
        boxCount,
        hulls,
        hullCount,
        gravityScale
    );

    SDL_free(boxes);
    SDL_free(hulls);
    destroyHullStorage(storage, hullCount);

    // Keep the old body if creating the replacement failed.
    if (!b3Body_IsValid(newBody))
        return false;

    b3Body_SetTransform(newBody, position, rotation);
    b3Body_SetLinearVelocity(newBody, linearVelocity);
    b3Body_SetAngularVelocity(newBody, angularVelocity);
    b3Body_SetAwake(newBody, wasAwake);

    if (hadBody)
        physicsDestroyBody(assembly->physicsBody);

    assembly->physicsBody = newBody;
    assembly->position = position;
    assembly->collisionDirty = false;

    return true;
}

// --------------------------------------------------
// Combined rebuild
// --------------------------------------------------

bool voxelAssemblyRebuild(VoxelAssembly *assembly)
{
    if (!assembly)
        return false;

    if (assembly->dirty) {
        if (!voxelAssemblyRebuildMesh(assembly))
            return false;
    }

    if (assembly->gpuDirty) {
        if (!voxelAssemblyRebuildGPU(assembly))
            return false;
    }

    AUC++;

    return true;
}

bool voxelAssemblyGetMass(
    const VoxelAssembly *assembly,
    float *mass
) {
    if (!assembly || !mass)
        return false;

    return physicsGetBodyMass(
        assembly->physicsBody,
        mass
    );
}
