#include "voxel_geometry.h"

static const VoxelMaterial materials[BLOCK_TYPE_COUNT] = {
    [BLOCK_AIR] = {
        .opacity = 0.0f,
        .translucent = true,
        .occludesOpaque = false,
        .collidable = false,
        .textureScale = 1.0f
    },

    [BLOCK_GRASS] = {
        .opacity = 1.0f,
        .translucent = false,
        .occludesOpaque = true,
        .collidable = true,
        .textureScale = 1.0f
    },

    [BLOCK_DIRT] = {
        .opacity = 1.0f,
        .translucent = false,
        .occludesOpaque = true,
        .collidable = true,
        .textureScale = 1.0f
    },

    [BLOCK_STONE] = {
        .opacity = 1.0f,
        .translucent = false,
        .occludesOpaque = true,
        .collidable = true,
        .textureScale = 1.0f
    },

    [BLOCK_SAND] = {
        .opacity = 1.0f,
        .translucent = false,
        .occludesOpaque = true,
        .collidable = true,
        .textureScale = 1.0f
    },

    [BLOCK_WATER] = {
        .opacity = 0.45f,
        .translucent = true,
        .occludesOpaque = false,
        .collidable = false,
        .textureScale = 1.0f
    },

    [BLOCK_CLOUD] = {
        .opacity = 0.65f,
        .translucent = true,
        .occludesOpaque = false,
        .collidable = true,
        .textureScale = 1.0f
    }
};

const VoxelMaterial *voxelGetMaterial(BlockType type)
{
    if (type < BLOCK_AIR || type >= BLOCK_TYPE_COUNT)
        return &materials[BLOCK_AIR];

    return &materials[type];
}