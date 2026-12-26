#pragma once

#include "commonHeaders.h"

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
    BLOCK_SHAPE_STAIR,
    BLOCK_SHAPE_GLTF,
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

typedef struct {
    uint8_t type;
    unsigned int shape    : 3;

    unsigned int width    : 4;
    unsigned int height   : 4;
    unsigned int depth    : 4;

    unsigned int rotation : 3;

    unsigned int reserved : 6;
} Block;

/* Decoded form. Corners store 2-byte ids, see block_storage.h. */
_Static_assert(sizeof(Block) == 4,
    "Block must occupy exactly 4 bytes");

_Static_assert((1u << 12) > UINT8_MAX,
    "Block type field cannot represent registry IDs");

static inline Block voxelBlockCreate(uint8_t type)
{
    return (Block) {
        .type = type,
        .shape = BLOCK_SHAPE_CUBE,

        .width = BLOCK_UNITS_PER_VOXEL,
        .height = BLOCK_UNITS_PER_VOXEL,
        .depth = BLOCK_UNITS_PER_VOXEL,

        .rotation = BLOCK_ROT_0
    };
}

static inline BlockRotation blockYawRotation(Block block)
{
    return (BlockRotation)(block.rotation & BLOCK_ROT_YAW_MASK);
}

static inline bool blockIsFlipped(Block block)
{
    return (block.rotation & BLOCK_ROT_FLIP_Y_MASK) != 0;
}