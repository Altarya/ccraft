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
    voxelMeshDestroy(&corner->mesh);
    SDL_free(corner->blocks);
    corner->blocks = NULL;

    SDL_free(corner);
}

bool voxelRebuildCorner(Corner *corner)
{
    if (!corner)
        return false;

    VoxelMesh generated = {0};

    if (!voxelBuildMeshFromBlocks(corner->blocks, &generated, true))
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