#ifndef CORNER_H
#define CORNER_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "prims.h"
#include "renderer.h"

/*
 * A corner contains 32x32x32 blocks.
 *
 * Padding adds a one-block border on every side, allowing
 * the mesher to inspect neighbouring blocks when generating
 * geometry at the corner boundaries.
 */
#define CORNER_SIZE 32
#define CORNER_PAD  1

#define CORNER_STRIDE (CORNER_SIZE + CORNER_PAD * 2)

#define CORNER_VOLUME \
    (CORNER_SIZE * CORNER_SIZE * CORNER_SIZE)

#define CORNER_PADDED_VOLUME \
    (CORNER_STRIDE * CORNER_STRIDE * CORNER_STRIDE)

/*
 * Index into the padded block array.
 *
 * Coordinates are in engine space: X right, Y up, Z forward.
 */
#define CORNER_INDEX(x, y, z) \
    ((x) + (y) * CORNER_STRIDE + (z) * CORNER_STRIDE * CORNER_STRIDE)

/*
 * Index into the actual 32x32x32 block area,
 * accounting for the padding border.
 */
#define CORNER_BLOCK_INDEX(x, y, z) \
    CORNER_INDEX( \
        (x) + CORNER_PAD, \
        (y) + CORNER_PAD, \
        (z) + CORNER_PAD \
    )

typedef enum {
    BLOCK_AIR = 0,
    BLOCK_GRASS,
    BLOCK_DIRT,
    BLOCK_STONE,
    BLOCK_SAND,
    BLOCK_WATER
} BlockType;

typedef struct {
    /*
     * Local coordinates within the containing district.
     * Each axis ranges from 0 to 31.
     */
    uint8_t x;
    uint8_t y;
    uint8_t z;

    /*
     * Padded block storage.
     */
    uint8_t blocks[CORNER_PADDED_VOLUME];

    /*
     * CPU-side and GPU-side mesh resources.
     */
    Mesh mesh;
    GPUMesh gpuMesh;

    bool dirty;
} Corner;

/* Lifecycle */
Corner *voxelCornerInit(void);
void voxelCornerDestroy(Corner *corner);

/* Meshing */
bool voxelRebuildCorner(Corner *corner);

#endif