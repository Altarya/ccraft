#define BLOCK_UNITS_PER_VOXEL 10
#define BLOCK_MIN_DIMENSION   0
#define BLOCK_MAX_DIMENSION   10

typedef enum {
    BLOCK_AIR = 0,
    BLOCK_GRASS,
    BLOCK_DIRT,
    BLOCK_STONE,
    BLOCK_SAND,
    BLOCK_CLOUD,
    BLOCK_CRYSTAL,
    BLOCK_GLASS,
    BLOCK_LANTERN,
    BLOCK_LEAVES,
    BLOCK_MARBLE,
    BLOCK_PLANKS,
    BLOCK_WOOD,
    BLOCK_BEDROCK,
    BLOCK_THICK_CLOUD,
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