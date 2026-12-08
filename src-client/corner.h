
#ifndef CORNERHED
#define CORNERHED

#include "prims.h"
#include "renderer.h"
#include "physics.h"

/*
 * A corner contains 32x32x32 blocks.
 *
 * Padding adds a one-block border on every side, allowing
 * the mesher to inspect neighbouring blocks when generating
 * geometry at corner boundaries.
 */
#define CORNER_SIZE 32
#define CORNER_PAD  1

#define CORNER_STRIDE (CORNER_SIZE + CORNER_PAD * 2)

#define CORNER_VOLUME \
    (CORNER_SIZE * CORNER_SIZE * CORNER_SIZE)

#define CORNER_PADDED_VOLUME \
    (CORNER_STRIDE * CORNER_STRIDE * CORNER_STRIDE)

/*
 * One voxel is 10 geometry units.
 * Dimensions are stored as integer tenths to avoid
 * floating-point precision errors.
 */
#define BLOCK_UNITS_PER_VOXEL 10
#define BLOCK_MIN_DIMENSION   0
#define BLOCK_MAX_DIMENSION   10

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
    BLOCK_WATER,
    BLOCK_CLOUD,
    BLOCK_TYPE_COUNT
} BlockType;

typedef enum {
    BLOCK_SHAPE_CUBE = 0,
    BLOCK_SHAPE_SLAB,
    BLOCK_SHAPE_RAMP,
    BLOCK_SHAPE_CROSS,
    BLOCK_SHAPE_CORNER_SLOPE,
    BLOCK_SHAPE_PYRAMID_SLOPE,
    BLOCK_SHAPE_COUNT
} BlockShape;

typedef enum {
    BLOCK_ROT_0 = 0,
    BLOCK_ROT_90,
    BLOCK_ROT_180,
    BLOCK_ROT_270,
    BLOCK_ROT_COUNT
} BlockRotation;

/*
 * A block instance.
 *
 * width, height and depth are measured in tenths of a voxel.
 *
 * For example:
 *   10, 10, 10 = full voxel
 *   10,  5, 10 = half-height slab
 *    5,  5, 10 = half-width, half-height slab
 *
 * rise controls the vertical rise of ramp and slope shapes.
 *
 * All dimensions are bounded to 0..10.
 */
typedef struct {
    uint8_t type;
    uint8_t shape;

    uint8_t width;
    uint8_t height;
    uint8_t depth;

    uint8_t rise;

    uint8_t rotation;
    uint8_t inverted;
} Block;

static inline Block voxelBlockCreate(BlockType type) {
    return (Block) {
        .type = (uint8_t)type,
        .shape = BLOCK_SHAPE_CUBE,
        .width = BLOCK_UNITS_PER_VOXEL,
        .height = BLOCK_UNITS_PER_VOXEL,
        .depth = BLOCK_UNITS_PER_VOXEL,
        .rise = BLOCK_UNITS_PER_VOXEL,
        .rotation = BLOCK_ROT_0,
        .inverted = 0
    };
}

/*
 * A corner contains its padded block storage and generated meshes.
 */
typedef struct {
    uint8_t x, y, z;

    Block blocks[CORNER_PADDED_VOLUME]; // MUST BE ELIMINATED

    VoxelMesh mesh;

    GPUMesh opaqueGpuMesh;
    GPUMesh translucentGpuMesh;

    b3BodyId physicsBody;
    b3MeshData *physicsMesh;

    uint64_t blockRevision;
    uint64_t meshRevision;

    bool dirty;
    bool meshQueued;
    bool meshInFlight;
    bool meshPriority;

    bool collisionDirty;
    bool collisionQueued;

    bool hasBlocks;
} Corner;

Corner *voxelCornerInit(void);
void voxelCornerDestroy(Corner *corner);

bool voxelRebuildCorner(Corner *corner);
bool voxelRebuildCornerCollision(Corner *corner, b3Pos worldPosition);

#endif
