#include "corner.h"
#include "voxel_geometry.h"
#include "window.h"

enum {
    CORNER_FACE_NEG_X = 0,
    CORNER_FACE_POS_X,
    CORNER_FACE_NEG_Y,
    CORNER_FACE_POS_Y,
    CORNER_FACE_NEG_Z,
    CORNER_FACE_POS_Z,
    CORNER_FACE_COUNT
};

#define CORNER_FACE_BIT(face) ((uint8_t)(1u << (face)))
#define CORNER_FACE_ALL ((uint8_t)((1u << CORNER_FACE_COUNT) - 1u))

static const int cornerVisibilityOppositeFace[6] = {
    CORNER_FACE_POS_X,
    CORNER_FACE_NEG_X,
    CORNER_FACE_POS_Y,
    CORNER_FACE_NEG_Y,
    CORNER_FACE_POS_Z,
    CORNER_FACE_NEG_Z
};

static bool cornerBlockPassable(Block block)
{
    if (block.type == BLOCK_AIR)
        return true;

    /*
     * Partial blocks are conservatively considered passable.
     * Only a full opaque cube can seal a visibility path.
     */
    if (block.shape != BLOCK_SHAPE_CUBE)
        return true;

    if (
        block.width != BLOCK_UNITS_PER_VOXEL ||
        block.height != BLOCK_UNITS_PER_VOXEL ||
        block.depth != BLOCK_UNITS_PER_VOXEL
    ) {
        return true;
    }

    const VoxelMaterial *material = voxelGetMaterial(block.type);

    return !material || !material->occludesOpaque;
}

static uint8_t cornerVisibilityBoundaryFaces(
    int x,
    int y,
    int z
) {
    uint8_t faces = 0;

    if (x == 0)
        faces |= CORNER_FACE_BIT(CORNER_FACE_NEG_X);

    if (x == CORNER_SIZE - 1)
        faces |= CORNER_FACE_BIT(CORNER_FACE_POS_X);

    if (y == 0)
        faces |= CORNER_FACE_BIT(CORNER_FACE_NEG_Y);

    if (y == CORNER_SIZE - 1)
        faces |= CORNER_FACE_BIT(CORNER_FACE_POS_Y);

    if (z == 0)
        faces |= CORNER_FACE_BIT(CORNER_FACE_NEG_Z);

    if (z == CORNER_SIZE - 1)
        faces |= CORNER_FACE_BIT(CORNER_FACE_POS_Z);

    return faces;
}

void voxelCornerUpdateVisibilityCache(Corner *corner)
{
    if (!corner)
        return;

    memset(corner->visibilityConnections, 0,
        sizeof(corner->visibilityConnections));

    const size_t volume =
        (size_t)CORNER_SIZE *
        CORNER_SIZE *
        CORNER_SIZE;

    uint8_t *visited = SDL_calloc(volume, sizeof(uint8_t));
    uint32_t *queue = SDL_malloc(volume * sizeof(uint32_t));
    Block *blocks = SDL_malloc(
        CORNER_PADDED_VOLUME * sizeof(Block)
    );

    if (!visited || !queue || !blocks) {
        SDL_free(visited);
        SDL_free(queue);
        SDL_free(blocks);

        /*
         * Fail open. Never hide geometry because the cache
         * could not be constructed.
         */
        for (int face = 0; face < CORNER_FACE_COUNT; ++face) {
            corner->visibilityConnections[face] =
                CORNER_FACE_ALL & ~CORNER_FACE_BIT(face);
        }

        corner->visibilityCacheValid = true;
        return;
    }

    blockStoreDecode(corner->blocks, blocks);

    /*
     * Flood-fill every connected passable region.
     *
     * We use 26-neighbour connectivity instead of only
     * face-adjacent cells. This deliberately overestimates
     * visibility around diagonal openings.
     */
    for (int z = 0; z < CORNER_SIZE; ++z) {
        for (int y = 0; y < CORNER_SIZE; ++y) {
            for (int x = 0; x < CORNER_SIZE; ++x) {
                const size_t blockIndex =
                    CORNER_BLOCK_INDEX(x, y, z);

                const uint32_t seed =
                    (uint32_t)(
                        ((size_t)z * CORNER_SIZE + y) *
                        CORNER_SIZE + x
                    );

                if (visited[seed])
                    continue;

                if (!cornerBlockPassable(blocks[blockIndex])) {
                    visited[seed] = 1;
                    continue;
                }

                size_t queueRead = 0;
                size_t queueWrite = 0;

                uint8_t componentFaces = 0;

                visited[seed] = 1;
                queue[queueWrite++] = seed;

                while (queueRead < queueWrite) {
                    const uint32_t current = queue[queueRead++];

                    const int cx = current % CORNER_SIZE;
                    const int cy =
                        (current / CORNER_SIZE) % CORNER_SIZE;
                    const int cz =
                        current / (CORNER_SIZE * CORNER_SIZE);

                    componentFaces |=
                        cornerVisibilityBoundaryFaces(cx, cy, cz);

                    for (int dz = -1; dz <= 1; ++dz) {
                        for (int dy = -1; dy <= 1; ++dy) {
                            for (int dx = -1; dx <= 1; ++dx) {
                                if (dx == 0 && dy == 0 && dz == 0)
                                    continue;

                                const int nx = cx + dx;
                                const int ny = cy + dy;
                                const int nz = cz + dz;

                                if (
                                    nx < 0 || nx >= CORNER_SIZE ||
                                    ny < 0 || ny >= CORNER_SIZE ||
                                    nz < 0 || nz >= CORNER_SIZE
                                ) {
                                    continue;
                                }

                                const uint32_t next =
                                    (uint32_t)(
                                        ((size_t)nz * CORNER_SIZE + ny) *
                                        CORNER_SIZE + nx
                                    );

                                if (visited[next])
                                    continue;

                                visited[next] = 1;

                                if (!cornerBlockPassable(
                                    blocks[CORNER_BLOCK_INDEX(nx, ny, nz)]
                                )) {
                                    continue;
                                }

                                queue[queueWrite++] = next;
                            }
                        }
                    }
                }

                /*
                 * Every pair of boundary faces touched by
                 * this component is mutually reachable.
                 */
                for (int entry = 0; entry < CORNER_FACE_COUNT; ++entry) {
                    const uint8_t entryBit =
                        CORNER_FACE_BIT(entry);

                    if (!(componentFaces & entryBit))
                        continue;

                    corner->visibilityConnections[entry] |=
                        componentFaces & ~entryBit;
                }
            }
        }
    }

    SDL_free(visited);
    SDL_free(queue);
    SDL_free(blocks);

    corner->visibilityCacheValid = true;
}

Corner *voxelCornerInit(void)
{
    Corner *corner = SDL_calloc(1, sizeof(*corner));

    if (!corner)
        return NULL;

    corner->opaqueGpuMesh.vertexBuffer.idx = UINT16_MAX;
    corner->opaqueGpuMesh.indexBuffer.idx = UINT16_MAX;

    corner->translucentGpuMesh.vertexBuffer.idx = UINT16_MAX;
    corner->translucentGpuMesh.indexBuffer.idx = UINT16_MAX;

    corner->physicsBody = b3_nullBodyId;
    corner->physicsMesh = NULL;

    corner->dirty = true;
    corner->collisionDirty = true;
    corner->hasBlocks = false;

    corner->blockRevision = 1;
    corner->meshRevision = 0;
    corner->meshInFlight = false;

    corner->fluids = NULL;
    corner->hasFluids = false;
    corner->fluidDirty = false;
    corner->fluidRevision = 1;

    corner->fluidGpuMesh.vertexBuffer.idx = UINT16_MAX;
    corner->fluidGpuMesh.indexBuffer.idx = UINT16_MAX;

    corner->occlusionQuery.idx = UINT16_MAX;
    corner->occlusionQuerySubmitted = false;
    corner->occlusionQueryVisible = true;

    CUC++;

    return corner;
}

void voxelCornerDestroy(Corner *corner)
{
    if (!corner)
        return;

    physicsDestroyStaticMesh(
        corner->physicsBody,
        corner->physicsMesh
    );

    rendererDestroyMesh(&corner->opaqueGpuMesh);
    rendererDestroyMesh(&corner->translucentGpuMesh);
    rendererDestroyMesh(&corner->fluidGpuMesh);
    voxelMeshDestroy(&corner->mesh);
    blockStoreDestroy(corner->blocks);
    SDL_free(corner->fluids);

    corner->blocks = NULL;
    corner->fluids = NULL;

    if (corner->occlusionQuery.idx != UINT16_MAX) {
        bgfx_destroy_occlusion_query(corner->occlusionQuery);
        corner->occlusionQuery.idx = UINT16_MAX;
    }

    SDL_free(corner);
}

bool voxelRebuildCorner(Corner *corner)
{
    if (!corner)
        return false;

    VoxelMesh generated = {0};

    Block *blocks = SDL_malloc(CORNER_PADDED_VOLUME * sizeof(Block));

    if (!blocks)
        return false;

    blockStoreDecode(corner->blocks, blocks);

    const bool built = voxelBuildMeshFromBlocksAndFluids(
        blocks,
        corner->fluids,
        &generated,
        true
    );

    SDL_free(blocks);

    if (!built)
        return false;

    GPUMesh generatedOpaqueGPU = {0};
    GPUMesh generatedTranslucentGPU = {0};

    generatedOpaqueGPU.vertexBuffer.idx = UINT16_MAX;
    generatedOpaqueGPU.indexBuffer.idx = UINT16_MAX;

    generatedTranslucentGPU.vertexBuffer.idx = UINT16_MAX;
    generatedTranslucentGPU.indexBuffer.idx = UINT16_MAX;

    /*
     * Upload both replacement batches before discarding the
     * currently visible meshes.
     */
    bool uploaded = true;

    if (generated.opaque.indexCount > 0) {
        uploaded = rendererUploadTerrainMesh(
            &generatedOpaqueGPU,
            &generated.opaque
        );
    }

    if (uploaded && generated.translucent.indexCount > 0) {
        uploaded = rendererUploadTerrainMesh(
            &generatedTranslucentGPU,
            &generated.translucent
        );
    }

    if (!uploaded) {
        rendererDestroyMesh(&generatedOpaqueGPU);
        rendererDestroyMesh(&generatedTranslucentGPU);
        voxelMeshDestroy(&generated);

        corner->dirty = true;
        return false;
    }

    rendererDestroyMesh(&corner->opaqueGpuMesh);
    rendererDestroyMesh(&corner->translucentGpuMesh);

    voxelMeshDestroy(&corner->mesh);

    corner->opaqueGpuMesh = generatedOpaqueGPU;
    corner->translucentGpuMesh = generatedTranslucentGPU;
    corner->mesh = generated;

    if (corner->occlusionQuery.idx != UINT16_MAX) {
        bgfx_destroy_occlusion_query(corner->occlusionQuery);
        corner->occlusionQuery.idx = UINT16_MAX;
    }

    corner->occlusionQuerySubmitted = false;
    corner->occlusionQueryVisible = true;

    corner->dirty = false;
    corner->collisionDirty = true;

    voxelCornerUpdateVisibilityCache(corner);

    CUC++;

    return true;
}

bool voxelRebuildCornerCollision(Corner *corner, b3Pos worldPosition)
{
    if (!corner)
        return false;

    Mesh *mesh = &corner->mesh.collision;

    if (mesh->vertexCount == 0 || mesh->indexCount == 0) {
        physicsDestroyStaticMesh(
            corner->physicsBody,
            corner->physicsMesh
        );

        corner->physicsBody = b3_nullBodyId;
        corner->physicsMesh = NULL;

        corner->collisionDirty = false;
        return true;
    }

    if (
        !mesh->vertices ||
        !mesh->indices ||
        !mesh->physicsIndices ||
        mesh->indexCount % 3 != 0 ||
        mesh->vertexCount > INT_MAX ||
        mesh->indexCount > INT_MAX
    ) {
        return false;
    }

    b3MeshData *generatedPhysicsMesh = NULL;

    b3BodyId generatedPhysicsBody = physicsCreateStaticMesh(
        worldPosition,
        mesh->vertices,
        sizeof(Vertex3D),
        mesh->physicsIndices,
        (int)mesh->vertexCount,
        (int)(mesh->indexCount / 3),
        &generatedPhysicsMesh
    );

    if (!b3Body_IsValid(generatedPhysicsBody)) {
        corner->collisionDirty = true;
        return false;
    }

    physicsDestroyStaticMesh(
        corner->physicsBody,
        corner->physicsMesh
    );

    corner->physicsBody = generatedPhysicsBody;
    corner->physicsMesh = generatedPhysicsMesh;

    corner->collisionDirty = false;

    return true;
}


bool voxelCornerEnsureFluidStorage(Corner *corner)
{
    if (!corner)
        return false;

    if (corner->fluids)
        return true;

    corner->fluids = SDL_calloc(
        CORNER_PADDED_VOLUME,
        sizeof(FluidCell)
    );

    return corner->fluids != NULL;
}

FluidCell voxelCornerGetFluid(
    const Corner *corner,
    int x,
    int y,
    int z
) {
    if (
        !corner ||
        !corner->fluids ||
        x < 0 || x >= CORNER_SIZE ||
        y < 0 || y >= CORNER_SIZE ||
        z < 0 || z >= CORNER_SIZE
    ) {
        return (FluidCell){0};
    }

    return corner->fluids[
        CORNER_BLOCK_INDEX(x, y, z)
    ];
}

bool voxelCornerSetFluid(
    Corner *corner,
    int x,
    int y,
    int z,
    FluidCell fluid
) {
    if (
        !corner ||
        x < 0 || x >= CORNER_SIZE ||
        y < 0 || y >= CORNER_SIZE ||
        z < 0 || z >= CORNER_SIZE
    ) {
        return false;
    }

    if (fluid.amount > FLUID_MAX_AMOUNT)
        return false;

    if (fluid.amount == 0 || fluid.type == FLUID_NONE) {
        fluid = (FluidCell){0};
    }
    else if (!voxelFluidGetDefinition(fluid.type)) {
        return false;
    }

    if (!corner->fluids) {
        if (voxelFluidIsEmpty(fluid))
            return true;

        if (!voxelCornerEnsureFluidStorage(corner))
            return false;
    }

    size_t index = CORNER_BLOCK_INDEX(x, y, z);

    FluidCell previous = corner->fluids[index];

    if (previous.amount == fluid.amount &&
        previous.type == fluid.type &&
        previous.flags == fluid.flags &&
        previous.evaporationTicks == fluid.evaporationTicks &&
        previous.flowTicks == fluid.flowTicks) {
        return true;
    }

    corner->fluids[index] = fluid;

    if (!voxelFluidIsEmpty(fluid)) corner->hasFluids = true;
    corner->fluidDirty = true;
    ++corner->fluidRevision;

    if (voxelFluidIsEmpty(fluid))
        voxelCornerReleaseFluidsIfEmpty(corner);

    return true;
}

void voxelCornerReleaseFluidsIfEmpty(Corner *corner)
{
    if (!corner || !corner->fluids)
        return;

    for (size_t i = 0; i < CORNER_PADDED_VOLUME; ++i) {
        if (!voxelFluidIsEmpty(corner->fluids[i]))
            return;
    }

    SDL_free(corner->fluids);
    corner->fluids = NULL;

    corner->hasFluids = false;
    corner->fluidDirty = true;
    ++corner->fluidRevision;
}

bool voxelCornerSetFluidSimulationState(
    Corner *corner,
    size_t index,
    uint16_t evaporationTicks,
    uint8_t flowTicks
) {
    if (
        !corner ||
        !corner->fluids ||
        index >= CORNER_PADDED_VOLUME
    ) {
        return false;
    }

    FluidCell *fluid = &corner->fluids[index];

    if (voxelFluidIsEmpty(*fluid))
        return false;

    fluid->evaporationTicks = evaporationTicks;
    fluid->flowTicks = flowTicks;

    return true;
}