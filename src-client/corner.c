
#include "corner.h"
#include "voxel_geometry.h"
#include "window.h"


Corner *voxelCornerInit(void) {
    Corner *corner = SDL_calloc(1, sizeof(*corner));

    if (!corner)
        return NULL;

    corner->gpuMesh.vertexBuffer.idx = UINT16_MAX;
    corner->gpuMesh.indexBuffer.idx = UINT16_MAX;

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

void voxelCornerDestroy(Corner *corner) {
    if (!corner)
        return;

    physicsDestroyStaticMesh(
        corner->physicsBody,
        corner->physicsMesh
    );

    rendererDestroyMesh(&corner->gpuMesh);
    primitiveDestroy(&corner->mesh);

    SDL_free(corner);
}

/*
 * Rebuilds the visual geometry of this corner.
 *
 * The padded block array must already have been updated by
 * the district/world layer before this function is called.
 */
bool voxelRebuildCorner(Corner *corner) {
    if (!corner)
        return false;

    Mesh generated = {0};

    if (!voxelBuildMeshFromBlocks(corner->blocks, &generated)) {
        return false;
    }

    GPUMesh generatedGPU = {0};

    generatedGPU.vertexBuffer.idx = UINT16_MAX;
    generatedGPU.indexBuffer.idx = UINT16_MAX;

    /*
     * Upload the replacement before destroying the previous
     * mesh, so an upload failure doesn't discard valid geometry.
     */
    if (generated.indexCount > 0) {
        if (!rendererUploadMesh(&generatedGPU, &generated)) {
            primitiveDestroy(&generated);
            rendererDestroyMesh(&generatedGPU);

            corner->dirty = true;
            return false;
        }
    }

    // Replace the old GPU and CPU meshes.
    rendererDestroyMesh(&corner->gpuMesh);
    primitiveDestroy(&corner->mesh);

    corner->gpuMesh = generatedGPU;
    corner->mesh = generated;

    corner->dirty = false;

    // Collision must be rebuilt from the new geometry.
    corner->collisionDirty = true;

    CUC++;

    return true;
}

/*
 * Rebuilds the static Box3D collision mesh from the current
 * visual mesh.
 *
 * The existing collision body is preserved if construction
 * of the replacement fails.
 */
bool voxelRebuildCornerCollision(Corner *corner, b3Pos worldPosition)
{
    if (!corner)
        return false;

    /*
     * Never build collision from an outdated visual mesh.
     */
    if (corner->dirty)
        return false;

    // Empty corners don't need collision.
    if (
        corner->mesh.vertexCount == 0 ||
        corner->mesh.indexCount == 0
    ) {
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
        !corner->mesh.vertices ||
        !corner->mesh.indices ||
        !corner->mesh.physicsIndices ||
        corner->mesh.indexCount % 3 != 0 ||
        corner->mesh.vertexCount > INT_MAX ||
        corner->mesh.indexCount > INT_MAX
    ) {
        return false;
    }

    b3MeshData *generatedPhysicsMesh = NULL;

    b3BodyId generatedPhysicsBody = physicsCreateStaticMesh(
        worldPosition,

        /*
         * Directly reference the visual vertex buffer.
         * Box3D reads only the first three floats of each vertex.
         */
        corner->mesh.vertices,
        sizeof(Vertex3D),

        /*
         * Already converted and winding-corrected by the
         * asynchronous CPU mesh builder.
         */
        corner->mesh.physicsIndices,

        (int)corner->mesh.vertexCount,
        (int)(corner->mesh.indexCount / 3),

        &generatedPhysicsMesh
    );

    if (!b3Body_IsValid(generatedPhysicsBody)) {
        corner->collisionDirty = true;
        return false;
    }

    /*
     * Preserve the previous collision until the replacement
     * has been successfully created.
     */
    physicsDestroyStaticMesh(
        corner->physicsBody,
        corner->physicsMesh
    );

    corner->physicsBody = generatedPhysicsBody;
    corner->physicsMesh = generatedPhysicsMesh;

    corner->collisionDirty = false;

    return true;
}
