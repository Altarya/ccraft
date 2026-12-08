#ifndef VOXEL_GEOMETRY_H
#define VOXEL_GEOMETRY_H

#include "corner.h"
#include "prims.h"

typedef Mesh VoxelGeometry;

bool voxelBuildBlockGeometry(Block block, VoxelGeometry *out);
void voxelGeometryDestroy(VoxelGeometry *geometry);
bool voxelBuildMeshFromBlocks(const Block blocks[CORNER_PADDED_VOLUME], VoxelMesh *out, bool buildCollisionMesh);
void voxelMeshDestroy(VoxelMesh *mesh);
bool voxelBlockHasCollision(Block block);
bool voxelBuildCollisionFromBlocks(const Block blocks[CORNER_PADDED_VOLUME], VoxelMesh *out);

/* Material configuration. */
typedef struct {
    float opacity;
    bool translucent;
    bool occludesOpaque;
    bool collidable;
    float textureScale;
} VoxelMaterial;

const VoxelMaterial *voxelGetMaterial(BlockType type);
bool voxelSetMaterialOpacity(BlockType type, float opacity);

#endif