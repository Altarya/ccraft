
#include "assembly.h"

#include <math.h>
#include <stdlib.h>

// --------------------------------------------------
// Internal structures
// --------------------------------------------------

typedef struct {
    AssemblyBlockKey key;
    BlockType type;
    bool consumed;
} AssemblyCollisionVoxel;

typedef struct {
    int64_t x, y, z;
} AssemblyRegionKey;

typedef struct {
    float density;
    bool collidable;
    bool cancelsGravity;
} BlockPhysicsProperties;

// Gameplay density values. These are relative values, not real-world
// measurements. Box3D uses them to calculate mass and inertia.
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
    [BLOCK_SAND] = {
        .density = 1.6f,
        .collidable = true,
        .cancelsGravity = false
    },
    [BLOCK_WATER] = {
        .density = 0.0f,
        .collidable = false,
        .cancelsGravity = false
    },
    [BLOCK_CLOUD] = {
        .density = 1.0f,
        .collidable = true,
        .cancelsGravity = true
    }
};

// --------------------------------------------------
// Coordinate helpers
// --------------------------------------------------

static bool addSmallOffset(
    int64_t value,
    int offset,
    int64_t *result
) {
    if (offset > 0 && value > INT64_MAX - offset)
        return false;

    if (offset < 0 && value < INT64_MIN - offset)
        return false;

    *result = value + offset;
    return true;
}

static bool addVoxelOffset(
    int64_t base,
    size_t offset,
    int64_t *result
) {
    if (offset > (size_t)INT64_MAX)
        return false;

    int64_t signedOffset = (int64_t)offset;

    if (base > INT64_MAX - signedOffset)
        return false;

    *result = base + signedOffset;
    return true;
}

static int64_t floorDivCorner(int64_t value) {
    int64_t quotient = value / CORNER_SIZE;
    int64_t remainder = value % CORNER_SIZE;

    if (remainder < 0)
        --quotient;

    return quotient;
}

// --------------------------------------------------
// Collision voxel sorting and lookup
// --------------------------------------------------

static int compareCollisionVoxels(
    const void *a,
    const void *b
) {
    const AssemblyCollisionVoxel *va = a;
    const AssemblyCollisionVoxel *vb = b;

    if (va->key.x != vb->key.x)
        return (va->key.x > vb->key.x) -
               (va->key.x < vb->key.x);

    if (va->key.y != vb->key.y)
        return (va->key.y > vb->key.y) -
               (va->key.y < vb->key.y);

    return (va->key.z > vb->key.z) -
           (va->key.z < vb->key.z);
}

static size_t findCollisionVoxel(
    const AssemblyCollisionVoxel *voxels,
    size_t count,
    int64_t x,
    int64_t y,
    int64_t z
) {
    size_t low = 0;
    size_t high = count;

    while (low < high) {
        size_t mid = low + (high - low) / 2;
        const AssemblyBlockKey *key = &voxels[mid].key;

        int comparison = 0;

        if (key->x != x)
            comparison = (key->x > x) - (key->x < x);
        else if (key->y != y)
            comparison = (key->y > y) - (key->y < y);
        else
            comparison = (key->z > z) - (key->z < z);

        if (comparison < 0)
            low = mid + 1;
        else
            high = mid;
    }

    if (low >= count)
        return count;

    const AssemblyBlockKey *key = &voxels[low].key;

    if (key->x != x || key->y != y || key->z != z)
        return count;

    return low;
}

static bool collisionVoxelAvailable(
    AssemblyCollisionVoxel *voxels,
    size_t count,
    int64_t x,
    int64_t y,
    int64_t z,
    BlockType type,
    size_t *indexOut
) {
    size_t index = findCollisionVoxel(voxels, count, x, y, z);

    if (index == count)
        return false;

    AssemblyCollisionVoxel *voxel = &voxels[index];

    if (voxel->consumed || voxel->type != type)
        return false;

    if (indexOut)
        *indexOut = index;

    return true;
}

// --------------------------------------------------
// Collision box generation
// --------------------------------------------------

static bool buildCollisionBoxes(const VoxelAssembly *assembly, PhysicsBox **boxesOut, size_t *boxCountOut, bool *hasCloudOut) {
    if (!assembly || !boxesOut || !boxCountOut || !hasCloudOut)
        return false;

    *boxesOut = NULL;
    *boxCountOut = 0;
    *hasCloudOut = false;

    size_t voxelCount = 0;

    // Count collidable blocks and determine gravity behavior.
    for (c_each(it, AssemblyBlockMap, assembly->blocks)) {
        BlockType type = (BlockType)it.ref->second;

        if (type <= BLOCK_AIR || type >= BLOCK_TYPE_COUNT)
            continue;

        const BlockPhysicsProperties *properties =
            &blockPhysicsProperties[type];

        if (properties->cancelsGravity)
            *hasCloudOut = true;

        if (properties->collidable)
            voxelCount++;
    }

    if (voxelCount == 0)
        return true;

    if (voxelCount > SIZE_MAX / sizeof(AssemblyCollisionVoxel) ||
        voxelCount > SIZE_MAX / sizeof(PhysicsBox)) {
        return false;
    }

    AssemblyCollisionVoxel *voxels =
        SDL_malloc(voxelCount * sizeof(*voxels));

    PhysicsBox *boxes =
        SDL_malloc(voxelCount * sizeof(*boxes));

    if (!voxels || !boxes) {
        SDL_free(voxels);
        SDL_free(boxes);
        return false;
    }

    // Copy collidable blocks into a sortable array.
    size_t index = 0;

    for (c_each(it, AssemblyBlockMap, assembly->blocks)) {
        BlockType type = (BlockType)it.ref->second;

        if (type <= BLOCK_AIR || type >= BLOCK_TYPE_COUNT)
            continue;

        if (!blockPhysicsProperties[type].collidable)
            continue;

        voxels[index++] = (AssemblyCollisionVoxel) {
            .key = it.ref->first,
            .type = type,
            .consumed = false
        };
    }

    // The map cannot change during this function, so the count
    // should match. Treat a mismatch as an invalid input state.
    if (index != voxelCount)
        goto fail;

    qsort(
        voxels,
        voxelCount,
        sizeof(*voxels),
        compareCollisionVoxels
    );

    size_t boxCount = 0;

    // Greedily merge adjacent blocks into same-material cuboids.
    for (size_t i = 0; i < voxelCount; i++) {
        AssemblyCollisionVoxel *voxel = &voxels[i];

        if (voxel->consumed)
            continue;

        const int64_t x = voxel->key.x;
        const int64_t y = voxel->key.y;
        const int64_t z = voxel->key.z;

        const BlockType type = voxel->type;
        const float density = blockPhysicsProperties[type].density;

        if (!(density > 0.0f) || !isfinite(density))
            goto fail;

        size_t width = 1;
        size_t height = 1;
        size_t depth = 1;

        int64_t checkX;
        int64_t checkY;
        int64_t checkZ;

        // Extend along X.
        while (
            addVoxelOffset(x, width, &checkX) &&
            collisionVoxelAvailable(
                voxels, voxelCount,
                checkX, y, z,
                type, NULL
            )
        ) {
            width++;
        }

        // Extend along Y, requiring a complete X row.
        while (addVoxelOffset(y, height, &checkY)) {
            bool complete = true;

            for (size_t dx = 0; dx < width; dx++) {
                if (!addVoxelOffset(x, dx, &checkX) ||
                    !collisionVoxelAvailable(
                        voxels, voxelCount,
                        checkX, checkY, z,
                        type, NULL
                    )) {
                    complete = false;
                    break;
                }
            }

            if (!complete)
                break;

            height++;
        }

        // Extend along Z, requiring a complete XY layer.
        while (addVoxelOffset(z, depth, &checkZ)) {
            bool complete = true;

            for (size_t dy = 0; dy < height && complete; dy++) {
                if (!addVoxelOffset(y, dy, &checkY)) {
                    complete = false;
                    break;
                }

                for (size_t dx = 0; dx < width; dx++) {
                    if (!addVoxelOffset(x, dx, &checkX) ||
                        !collisionVoxelAvailable(
                            voxels, voxelCount,
                            checkX, checkY, checkZ,
                            type, NULL
                        )) {
                        complete = false;
                        break;
                    }
                }
            }

            if (!complete)
                break;

            depth++;
        }

        // Calculate cuboid dimensions in double precision first.
        const double centerX = (double)x + (double)width * 0.5;
        const double centerY = (double)y + (double)height* 0.5;
        const double centerZ = (double)z + (double)depth * 0.5;

        const double halfX = (double)width * 0.5;
        const double halfY = (double)height * 0.5;
        const double halfZ = (double)depth * 0.5;

        // Box3D uses floats. Reject coordinates that cannot be
        // represented as finite floats.
        if (!isfinite(centerX) || !isfinite(centerY) ||
            !isfinite(centerZ) ||
            !isfinite(halfX) || !isfinite(halfY) ||
            !isfinite(halfZ) ||
            fabs(centerX) > FLT_MAX ||
            fabs(centerY) > FLT_MAX ||
            fabs(centerZ) > FLT_MAX ||
            halfX > FLT_MAX ||
            halfY > FLT_MAX ||
            halfZ > FLT_MAX) {
            goto fail;
        }

        // Mark every voxel in this cuboid as consumed.
        for (size_t dz = 0; dz < depth; dz++) {
            if (!addVoxelOffset(z, dz, &checkZ))
                goto fail;

            for (size_t dy = 0; dy < height; dy++) {
                if (!addVoxelOffset(y, dy, &checkY))
                    goto fail;

                for (size_t dx = 0; dx < width; dx++) {
                    if (!addVoxelOffset(x, dx, &checkX))
                        goto fail;

                    size_t consumedIndex = findCollisionVoxel(
                        voxels,
                        voxelCount,
                        checkX,
                        checkY,
                        checkZ
                    );

                    if (consumedIndex == voxelCount ||
                        voxels[consumedIndex].consumed ||
                        voxels[consumedIndex].type != type) {
                        goto fail;
                    }

                    voxels[consumedIndex].consumed = true;
                }
            }
        }

        // Store the resulting local-space physics box.
        boxes[boxCount++] = (PhysicsBox) {
            .center = {
                (float)centerX,
                (float)centerY,
                (float)centerZ
            },
            .halfExtents = {
                (float)halfX,
                (float)halfY,
                (float)halfZ
            },
            .density = density
        };
    }

    SDL_free(voxels);

    *boxesOut = boxes;
    *boxCountOut = boxCount;

    return true;

    fail:
        SDL_free(voxels);
        SDL_free(boxes);
        *hasCloudOut = false;
        return false;
}

// --------------------------------------------------
// Assembly mesh region helpers
// --------------------------------------------------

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

static bool sameAssemblyRegion(
    const AssemblyRegionKey *a,
    const AssemblyRegionKey *b
) {
    return a->x == b->x &&
           a->y == b->y &&
           a->z == b->z;
}

static bool buildAssemblyRegionMesh(
    const AssemblyBlockMap *blockMap,
    const AssemblyRegionKey *region,
    Mesh *out
) {
    if (!blockMap || !region || !out)
        return false;

    uint8_t blocks[CORNER_PADDED_VOLUME] = {0};

    const int64_t baseX = region->x * CORNER_SIZE;
    const int64_t baseY = region->y * CORNER_SIZE;
    const int64_t baseZ = region->z * CORNER_SIZE;

    /*
     * Populate this region directly from the block map.
     *
     * The padded range is -1 through CORNER_SIZE inclusive,
     * allowing the mesher to inspect neighboring blocks.
     */
    for (c_each(it, AssemblyBlockMap, *blockMap)) {
        const AssemblyBlockKey *key = &it.ref->first;

        const int64_t x = key->x - baseX;
        const int64_t y = key->y - baseY;
        const int64_t z = key->z - baseZ;

        if (x < -1 || x > CORNER_SIZE ||
            y < -1 || y > CORNER_SIZE ||
            z < -1 || z > CORNER_SIZE) {
            continue;
        }

        const uint8_t type = it.ref->second;

        if (type >= BLOCK_TYPE_COUNT)
            return false;

        blocks[CORNER_BLOCK_INDEX(
            (int)(x + CORNER_PAD),
            (int)(y + CORNER_PAD),
            (int)(z + CORNER_PAD)
        )] = type;
    }

    return voxelBuildMeshFromBlocks(blocks, out, true);
}

static bool appendAssemblyRegionMesh(
    Mesh *destination,
    const Mesh *source,
    const AssemblyRegionKey *region
) {
    if (source->vertexCount == 0)
        return true;

    if (source->vertexCount > UINT32_MAX - destination->vertexCount ||
        source->indexCount > UINT32_MAX - destination->indexCount) {
        return false;
    }

    // Validate indices before changing the destination buffers.
    for (uint32_t i = 0; i < source->indexCount; i++) {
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
        newIndexCount > SIZE_MAX / sizeof(uint32_t)) {
        return false;
    }

    Vertex3D *vertices = SDL_realloc(
        destination->vertices,
        newVertexCount * sizeof(Vertex3D)
    );

    if (!vertices)
        return false;

    destination->vertices = vertices;

    uint32_t *indices = SDL_realloc(
        destination->indices,
        newIndexCount * sizeof(uint32_t)
    );

    if (!indices)
        return false;

    destination->indices = indices;

    const float offsetX = (float)(region->x * CORNER_SIZE);
    const float offsetY = (float)(region->y * CORNER_SIZE);
    const float offsetZ = (float)(region->z * CORNER_SIZE);

    for (uint32_t i = 0; i < source->vertexCount; i++) {
        Vertex3D vertex = source->vertices[i];

        vertex.x += offsetX;
        vertex.y += offsetY;
        vertex.z += offsetZ;

        destination->vertices[oldVertexCount + i] = vertex;
    }

    for (uint32_t i = 0; i < source->indexCount; i++) {
        destination->indices[oldIndexCount + i] =
            oldVertexCount + source->indices[i];
    }

    destination->vertexCount = (uint32_t)newVertexCount;
    destination->indexCount = (uint32_t)newIndexCount;

    return true;
}

// --------------------------------------------------
// Assembly lifecycle
// --------------------------------------------------

VoxelAssembly *voxelAssemblyInit(uint64_t id) {
    VoxelAssembly *assembly = SDL_calloc(
        1,
        sizeof(*assembly)
    );

    if (!assembly)
        return NULL;

    assembly->id = id;
    assembly->blocks = AssemblyBlockMap_init();

    assembly->gpuMesh.vertexBuffer.idx = UINT16_MAX;
    assembly->gpuMesh.indexBuffer.idx = UINT16_MAX;

    assembly->physicsBody = b3_nullBodyId;

    assembly->dirty = true;
    assembly->gpuDirty = true;
    assembly->collisionDirty = true;

    return assembly;
}

void voxelAssemblyDestroy(VoxelAssembly *assembly) {
    if (!assembly)
        return;

    physicsDestroyBody(assembly->physicsBody);

    rendererDestroyMesh(&assembly->gpuMesh);
    primitiveDestroy(&assembly->mesh);

    AssemblyBlockMap_drop(&assembly->blocks);

    SDL_free(assembly);
}

// --------------------------------------------------
// Assembly block operations
// --------------------------------------------------

bool voxelAssemblySetBlock(
    VoxelAssembly *assembly,
    int64_t x,
    int64_t y,
    int64_t z,
    BlockType type
) {
    if (!assembly || type <= BLOCK_AIR || type >= BLOCK_TYPE_COUNT)
        return false;

    AssemblyBlockKey key = {
        .x = x,
        .y = y,
        .z = z
    };

    AssemblyBlockMap_insert(
        &assembly->blocks,
        key,
        (uint8_t)type
    );

    assembly->dirty = true;
    assembly->gpuDirty = true;
    assembly->collisionDirty = true;

    return true;
}

BlockType voxelAssemblyGetBlock(
    const VoxelAssembly *assembly,
    int64_t x,
    int64_t y,
    int64_t z
) {
    if (!assembly)
        return BLOCK_AIR;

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
        return BLOCK_AIR;

    return (BlockType)it.ref->second;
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

    return true;
}

// --------------------------------------------------
// Assembly visual mesh
// --------------------------------------------------

bool voxelAssemblyRebuildMesh(VoxelAssembly *assembly) {
    if (!assembly)
        return false;

    size_t blockCount = 0;

    for (c_each(it, AssemblyBlockMap, assembly->blocks))
        ++blockCount;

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

    for (size_t i = 0; i < regionCount; i++) {
        if (uniqueCount == 0 ||
            !sameAssemblyRegion(
                &regions[i],
                &regions[uniqueCount - 1]
            )) {
            regions[uniqueCount++] = regions[i];
        }
    }

    Mesh generated = {0};

    for (size_t i = 0; i < uniqueCount; i++) {
        Mesh regionMesh = {0};

        if (!buildAssemblyRegionMesh(
            &assembly->blocks,
            &regions[i],
            &regionMesh
        )) {
            SDL_free(regionMesh.vertices);
            SDL_free(regionMesh.indices);
            goto fail;
        }

        bool appended = appendAssemblyRegionMesh(
            &generated,
            &regionMesh,
            &regions[i]
        );

        SDL_free(regionMesh.vertices);
        SDL_free(regionMesh.indices);

        if (!appended)
            goto fail;
    }

    SDL_free(regions);
    regions = NULL;

    // Upload the new mesh before replacing the existing one.
    GPUMesh generatedGpu = {0};

    generatedGpu.vertexBuffer.idx = UINT16_MAX;
    generatedGpu.indexBuffer.idx = UINT16_MAX;

    if (generated.indexCount > 0) {
        if (!rendererUploadMesh(&generatedGpu, &generated)) {
            rendererDestroyMesh(&generatedGpu);
            goto fail;
        }
    }

    primitiveDestroy(&assembly->mesh);
    rendererDestroyMesh(&assembly->gpuMesh);

    assembly->mesh = generated;
    assembly->gpuMesh = generatedGpu;

    assembly->dirty = false;
    assembly->gpuDirty = false;

    return true;

fail:
    SDL_free(regions);
    SDL_free(generated.vertices);
    SDL_free(generated.indices);

    return false;
}

// --------------------------------------------------
// Assembly GPU mesh
// --------------------------------------------------

bool voxelAssemblyRebuildGPU(VoxelAssembly *assembly) {
    if (!assembly)
        return false;

    if (assembly->mesh.vertexCount == 0 ||
        assembly->mesh.indexCount == 0) {
        rendererDestroyMesh(&assembly->gpuMesh);

        assembly->gpuMesh.vertexBuffer.idx = UINT16_MAX;
        assembly->gpuMesh.indexBuffer.idx = UINT16_MAX;
        assembly->gpuMesh.indexCount = 0;

        assembly->gpuDirty = false;

        return true;
    }

    GPUMesh newGpuMesh = {0};

    newGpuMesh.vertexBuffer.idx = UINT16_MAX;
    newGpuMesh.indexBuffer.idx = UINT16_MAX;

    if (!rendererUploadMesh(&newGpuMesh, &assembly->mesh)) {
        rendererDestroyMesh(&newGpuMesh);
        return false;
    }

    rendererDestroyMesh(&assembly->gpuMesh);
    assembly->gpuMesh = newGpuMesh;

    assembly->gpuDirty = false;

    return true;
}

// --------------------------------------------------
// Assembly physics collision
// --------------------------------------------------

bool voxelAssemblyRebuildCollision(VoxelAssembly *assembly) {
    if (!assembly)
        return false;

    PhysicsBox *boxes = NULL;
    size_t boxCount = 0;
    bool hasCloud = false;

    if (!buildCollisionBoxes(
        assembly,
        &boxes,
        &boxCount,
        &hasCloud
    )) {
        return false;
    }

    // No collidable blocks means no physics body.
    if (boxCount == 0) {
        physicsDestroyBody(assembly->physicsBody);

        assembly->physicsBody = b3_nullBodyId;
        assembly->collisionDirty = false;

        SDL_free(boxes);

        return true;
    }

    // Preserve the current physics state.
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

    // A cloud-containing assembly is unaffected by gravity.
    // Clouds still contribute mass, inertia, and collision.
    const float gravityScale = hasCloud ? 0.0f : 1.0f;

    b3BodyId newBody = physicsCreateDynamicCompoundBoxes(
        position,
        boxes,
        boxCount,
        gravityScale
    );

    SDL_free(boxes);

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

bool voxelAssemblyRebuild(VoxelAssembly *assembly) {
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

    return true;
}

bool voxelAssemblyGetMass(const VoxelAssembly *assembly, float *mass) {
    if (!assembly)
        return false;

    return physicsGetBodyMass(assembly->physicsBody, mass);
}