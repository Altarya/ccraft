
#ifndef CORNERHED
#define CORNERHED

#include "prims.h"
#include "renderer.h"
#include "physics.h"
#include "fluid.h"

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

    // Vertical flip combined with each horizontal rotation.
    BLOCK_ROT_FLIP_Y_0 = 4,
    BLOCK_ROT_FLIP_Y_90,
    BLOCK_ROT_FLIP_Y_180,
    BLOCK_ROT_FLIP_Y_270,

    BLOCK_ROT_COUNT
} BlockRotation;

#define BLOCK_ROT_YAW_MASK    0x03u
#define BLOCK_ROT_FLIP_Y_MASK 0x04u

/*
 * Compact block representation.
 *
 * Total: 21 bits of data, stored in a 32-bit allocation unit.
 *
 * type:     3 bits
 * shape:    3 bits
 * width:    4 bits
 * height:   4 bits
 * depth:    4 bits
 * rotation: 3 bits
 * reserved: 11 bits
 */
typedef struct {
    unsigned int type     : 3;
    unsigned int shape    : 3;

    unsigned int width    : 4;
    unsigned int height   : 4;
    unsigned int depth    : 4;

    unsigned int rotation : 3;

    unsigned int reserved : 11;
} Block;

_Static_assert(sizeof(Block) == 4,
    "Block must occupy exactly 4 bytes");

static inline BlockRotation blockYawRotation(Block block)
{
    return (BlockRotation)(block.rotation & BLOCK_ROT_YAW_MASK);
}

static inline bool blockIsFlipped(Block block)
{
    return (block.rotation & BLOCK_ROT_FLIP_Y_MASK) != 0;
}

static inline Block voxelBlockCreate(BlockType type)
{
    return (Block) {
        .type = (unsigned int)type,
        .shape = BLOCK_SHAPE_CUBE,

        .width = BLOCK_UNITS_PER_VOXEL,
        .height = BLOCK_UNITS_PER_VOXEL,
        .depth = BLOCK_UNITS_PER_VOXEL,

        .rotation = BLOCK_ROT_0
    };
}

/*
 * A corner contains its padded block storage and generated meshes.
 */
typedef struct {
    uint8_t x, y, z;

    Block *blocks;
    FluidCell *fluids;

    VoxelMesh mesh;

    GPUMesh opaqueGpuMesh;
    GPUMesh translucentGpuMesh;
    GPUMesh fluidGpuMesh;

    b3BodyId physicsBody;
    b3MeshData *physicsMesh;

    uint64_t blockRevision;
    uint64_t meshRevision;

    uint64_t fluidRevision;
    uint64_t fluidMeshRevision;

    bool dirty;
    bool meshQueued;
    bool meshInFlight;
    bool meshPriority;

    bool fluidDirty;
    bool fluidQueued;
    bool fluidInFlight;
    bool fluidResubmit;

    bool collisionDirty;
    bool collisionQueued;

    bool hasBlocks;
    bool hasFluids;
} Corner;

Corner *voxelCornerInit(void);
void voxelCornerDestroy(Corner *corner);
bool voxelRebuildCorner(Corner *corner);
bool voxelRebuildCornerCollision(Corner *corner, b3Pos worldPosition);
bool voxelCornerEnsureBlockStorage(Corner *corner);
void voxelCornerReleaseIfEmpty(Corner *corner);
bool voxelCornerEnsureFluidStorage(Corner *corner);
FluidCell voxelCornerGetFluid(const Corner *corner, int x, int y, int z);
bool voxelCornerSetFluid(Corner *corner, int x, int y, int z, FluidCell fluid);
void voxelCornerReleaseFluidsIfEmpty(Corner *corner);

#endif
