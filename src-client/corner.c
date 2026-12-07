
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
bool voxelRebuildCornerCollision(Corner *corner, b3Pos worldPosition) {
    if (!corner)
        return false;

    if (corner->dirty)
        return false;

    // Empty corners don't need collision.
    if (corner->mesh.vertexCount == 0 ||
        corner->mesh.indexCount == 0) {

        physicsDestroyStaticMesh(
            corner->physicsBody,
            corner->physicsMesh
        );

        corner->physicsBody = b3_nullBodyId;
        corner->physicsMesh = NULL;

        corner->collisionDirty = false;
        return true;
    }

    if (corner->mesh.indexCount % 3 != 0 ||
        corner->mesh.vertexCount > INT_MAX ||
        corner->mesh.indexCount > INT_MAX) {
        return false;
    }

    // Box3D requires position-only vertices.
    b3Vec3 *vertices = SDL_malloc(
        (size_t)corner->mesh.vertexCount * sizeof(b3Vec3)
    );

    int32_t *indices = SDL_malloc(
        (size_t)corner->mesh.indexCount * sizeof(int32_t)
    );

    if (!vertices || !indices) {
        SDL_free(vertices);
        SDL_free(indices);
        return false;
    }

    // Extract positions from the visual mesh.
    for (uint32_t i = 0; i < corner->mesh.vertexCount; ++i) {
        const Vertex3D *source = &corner->mesh.vertices[i];

        vertices[i] = (b3Vec3) {
            source->x,
            source->y,
            source->z
        };
    }

    // Convert indices to Box3D's signed index type.
    for (uint32_t i = 0; i < corner->mesh.indexCount; ++i) {
        uint32_t index = corner->mesh.indices[i];

        if (index >= corner->mesh.vertexCount ||
            index > INT32_MAX) {
            SDL_free(vertices);
            SDL_free(indices);
            return false;
        }

        indices[i] = (int32_t)index;
    }

    /*
     * Reverse triangle winding to match the winding convention
     * expected by the existing Box3D static mesh implementation.
     */
    for (uint32_t i = 0; i < corner->mesh.indexCount; i += 3) {
        int32_t temp = indices[i + 1];
        indices[i + 1] = indices[i + 2];
        indices[i + 2] = temp;
    }

    b3MeshData *generatedPhysicsMesh = NULL;

    b3BodyId generatedPhysicsBody = physicsCreateStaticMesh(
        worldPosition,
        vertices,
        (int)corner->mesh.vertexCount,
        indices,
        (int)(corner->mesh.indexCount / 3),
        &generatedPhysicsMesh
    );

    SDL_free(vertices);
    SDL_free(indices);

    if (!b3Body_IsValid(generatedPhysicsBody)) {
        corner->collisionDirty = true;
        return false;
    }

    /*
     * Only replace the existing collision after the new one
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
