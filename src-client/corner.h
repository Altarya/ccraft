#ifndef CORNERHED
#define CORNERHED

#include "prims.h"
#include "renderer.h"

#define CORNER_SIZE 32
#define CORNER_PAD  1
#define CORNER_STRIDE (CORNER_SIZE + CORNER_PAD * 2)
#define CORNER_VOLUME (CORNER_SIZE * CORNER_SIZE * CORNER_SIZE)
#define CORNER_PADDED_VOLUME (CORNER_STRIDE * CORNER_STRIDE * CORNER_STRIDE)
#define CORNER_INDEX(x, y, z) ((x) + (y) * CORNER_STRIDE + (z) * CORNER_STRIDE * CORNER_STRIDE)
#define CORNER_BLOCK_INDEX(x, y, z) CORNER_INDEX((x) + CORNER_PAD, (y) + CORNER_PAD, (z) + CORNER_PAD)

typedef enum {
    BLOCK_AIR = 0,
    BLOCK_GRASS,
    BLOCK_DIRT,
    BLOCK_STONE,
    BLOCK_SAND,
    BLOCK_WATER
} BlockType;

typedef struct {
    int32_t x, y, z;

    // Include border voxels for neighboring CORNER information.
    uint8_t blocks[CORNER_PADDED_VOLUME];

    Mesh mesh;
    GPUMesh gpuMesh;

    bool dirty;
} Corner;

Corner * voxelCornerInit();
void voxelCornerDestroy(Corner *corner);
bool voxelRebuildCorner(Corner *corner);
bool voxelRebuildCorners(Corner *corners, size_t count);

#endif