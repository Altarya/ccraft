
#ifndef VOXEL_GEOMETRY_H
#define VOXEL_GEOMETRY_H

#include "corner.h"
#include "prims.h"

typedef Mesh VoxelGeometry;

/*
 * Builds the geometry of one block in block-local coordinates.
 *
 * Coordinates are relative to the block's voxel cell.
 * The resulting geometry is suitable for rendering and, for convex
 * shapes, for generating a physics convex hull.
 */
bool voxelBuildBlockGeometry(Block block, VoxelGeometry *out);

/* Releases geometry returned by voxelBuildBlockGeometry(). */
void voxelGeometryDestroy(VoxelGeometry *geometry);

/*
 * Builds a complete corner mesh from its padded block array.
 * Only the interior CORNER_SIZE^3 cells are processed.
 */
bool voxelBuildMeshFromBlocks(
    const Block blocks[CORNER_PADDED_VOLUME],
    Mesh *out
);

/* Returns whether a block should have physical collision geometry. */
bool voxelBlockHasCollision(Block block);

#endif
