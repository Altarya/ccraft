#include "corner.h"
#include "voxel_geometry.h"
#include "window.h"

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
    SDL_free(corner->blocks);
    SDL_free(corner->fluids);

    corner->blocks = NULL;
    corner->fluids = NULL;

    SDL_free(corner);
}

bool voxelRebuildCorner(Corner *corner)
{
    if (!corner)
        return false;

    VoxelMesh generated = {0};

    if (!voxelBuildMeshFromBlocksAndFluids(
        corner->blocks,
        corner->fluids,
        &generated,
        true
    )) {
        return false;
    }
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
        uploaded = rendererUploadMesh(
            &generatedOpaqueGPU,
            &generated.opaque
        );
    }

    if (uploaded && generated.translucent.indexCount > 0) {
        uploaded = rendererUploadMesh(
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

    corner->dirty = false;
    corner->collisionDirty = true;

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

bool voxelCornerEnsureBlockStorage(Corner *corner)
{
    if (!corner)
        return false;

    if (corner->blocks)
        return true;

    corner->blocks = SDL_calloc(
        CORNER_PADDED_VOLUME,
        sizeof(Block)
    );

    return corner->blocks != NULL;
}

void voxelCornerReleaseIfEmpty(Corner *corner)
{
    if (!corner || !corner->blocks)
        return;

    for (size_t i = 0; i < CORNER_PADDED_VOLUME; ++i) {
        if (corner->blocks[i].type != BLOCK_AIR)
            return;
    }

    SDL_free(corner->blocks);
    corner->blocks = NULL;
    corner->hasBlocks = false;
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
    else if (
        fluid.type >= FLUID_TYPE_COUNT ||
        !voxelFluidGetDefinition((FluidType)fluid.type)
    ) {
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