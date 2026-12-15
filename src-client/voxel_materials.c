#include "voxel_geometry.h"

#define VOXEL_WHITE_TEXTURE \
    { .u = 0.0f, .v = 0.0f, .width = 1.0f / 32.0f, .height = 1.0f / 32.0f }

#define VOXEL_RANDOM_ALL_FACES \
    ((1u << VOXEL_FACE_COUNT) - 1u)

#define VOXEL_DEFAULT_TEXTURES \
    { \
        [VOXEL_FACE_NEG_X] = VOXEL_WHITE_TEXTURE, \
        [VOXEL_FACE_POS_X] = VOXEL_WHITE_TEXTURE, \
        [VOXEL_FACE_NEG_Y] = VOXEL_WHITE_TEXTURE, \
        [VOXEL_FACE_POS_Y] = VOXEL_WHITE_TEXTURE, \
        [VOXEL_FACE_NEG_Z] = VOXEL_WHITE_TEXTURE, \
        [VOXEL_FACE_POS_Z] = VOXEL_WHITE_TEXTURE \
    }

static VoxelMaterial materials[BLOCK_TYPE_COUNT] = {
    [BLOCK_AIR] = {
        .opacity = 0.0f,
        .translucent = true,
        .occludesOpaque = false,
        .collidable = false,
        .textureScale = 1.0f,
        .textures = {VOXEL_WHITE_TEXTURE},
    },

    [BLOCK_GRASS] = {
        .opacity = 1.0f,
        .translucent = false,
        .occludesOpaque = true,
        .collidable = true,
        .textureScale = 1.0f,
        .slabSideTextureFullHeight = true,
        .texturePath = "resources/textures/blocks/grass.png",
        .faceTextureSlot = {
            [VOXEL_FACE_NEG_X] = 0,
            [VOXEL_FACE_POS_X] = 0,
            [VOXEL_FACE_NEG_Y] = 2,
            [VOXEL_FACE_POS_Y] = 1,
            [VOXEL_FACE_NEG_Z] = 0,
            [VOXEL_FACE_POS_Z] = 0
        },
        .randomTextureRotationMask =
            (1u << VOXEL_FACE_NEG_Y) |
            (1u << VOXEL_FACE_POS_Y)
    },

    [BLOCK_DIRT] = {
        .opacity = 1.0f,
        .translucent = false,
        .occludesOpaque = true,
        .collidable = true,
        .textureScale = 1.0f,
        .texturePath = "resources/textures/blocks/dirt.png",
        .randomTextureRotationMask = VOXEL_RANDOM_ALL_FACES,
    },

    [BLOCK_STONE] = {
        .opacity = 1.0f,
        .translucent = false,
        .occludesOpaque = true,
        .collidable = true,
        .textureScale = 1.0f,
        .texturePath = "resources/textures/blocks/stone.png",
        .randomTextureRotationMask = VOXEL_RANDOM_ALL_FACES,
    },

    [BLOCK_SAND] = {
        .opacity = 1.0f,
        .translucent = false,
        .occludesOpaque = true,
        .collidable = true,
        .textureScale = 1.0f,
        .texturePath = "resources/textures/blocks/sand.png",
        .randomTextureRotationMask = VOXEL_RANDOM_ALL_FACES,
    },

    [BLOCK_CLOUD] = {
        .opacity = 0.65f,
        .translucent = true,
        .occludesOpaque = false,
        .collidable = true,
        .textureScale = 1.0f,
        .texturePath = "resources/textures/blocks/cloud.png",
    },

    [BLOCK_CRYSTAL] = {
        .opacity = 0.85f,
        .translucent = true,
        .occludesOpaque = false,
        .collidable = true,
        .textureScale = 1.0f,
        .texturePath = "resources/textures/blocks/crystal.png",
    },

    [BLOCK_GLASS] = {
        .opacity = 1.0f,
        .translucent = true,
        .occludesOpaque = false,
        .collidable = true,
        .textureScale = 1.0f,
        .texturePath = "resources/textures/blocks/glass.png",
    },

    [BLOCK_LANTERN] = {
        .opacity = 1.0f,
        .translucent = false,
        .occludesOpaque = true,
        .collidable = true,
        .textureScale = 1.0f,
        .texturePath = "resources/textures/blocks/lantern.png",
    },

    [BLOCK_LEAVES] = {
        .opacity = 1.0f,
        .translucent = true,
        .occludesOpaque = false,
        .collidable = false,
        .textureScale = 1.0f,
        .texturePath = "resources/textures/blocks/leaves.png",
    },

    [BLOCK_MARBLE] = {
        .opacity = 1.0f,
        .translucent = false,
        .occludesOpaque = true,
        .collidable = true,
        .textureScale = 1.0f,
        .texturePath = "resources/textures/blocks/marble.png",
        .randomTextureRotationMask = VOXEL_RANDOM_ALL_FACES,
    },

    [BLOCK_PLANKS] = {
        .opacity = 1.0f,
        .translucent = false,
        .occludesOpaque = true,
        .collidable = true,
        .textureScale = 1.0f,
        .texturePath = "resources/textures/blocks/planks.png",
    },

    [BLOCK_WOOD] = {
        .opacity = 1.0f,
        .translucent = false,
        .occludesOpaque = true,
        .collidable = true,
        .textureScale = 1.0f,
        .texturePath = "resources/textures/blocks/wood.png",
        .faceTextureSlot = {
            [VOXEL_FACE_NEG_X] = 0,
            [VOXEL_FACE_POS_X] = 0,
            [VOXEL_FACE_NEG_Y] = 1,
            [VOXEL_FACE_POS_Y] = 1,
            [VOXEL_FACE_NEG_Z] = 0,
            [VOXEL_FACE_POS_Z] = 0
        },
    },

    [BLOCK_BEDROCK] = {
        .opacity = 1.0f,
        .translucent = false,
        .occludesOpaque = true,
        .collidable = true,
        .textureScale = 1.0f,
        .texturePath = "resources/textures/blocks/bedrock.png",
        .randomTextureRotationMask = VOXEL_RANDOM_ALL_FACES,
    },

    [BLOCK_THICK_CLOUD] = {
        .opacity = 1.0f,
        .translucent = false,
        .occludesOpaque = true,
        .collidable = true,
        .textureScale = 1.0f,
        .texturePath = "resources/textures/blocks/thick_cloud.png",
    },
};

const VoxelMaterial *voxelGetMaterial(BlockType type)
{
    if (type < BLOCK_AIR || type >= BLOCK_TYPE_COUNT)
        return &materials[BLOCK_AIR];

    return &materials[type];
}

bool voxelSetMaterialOpacity(BlockType type, float opacity)
{
    if (type <= BLOCK_AIR || type >= BLOCK_TYPE_COUNT)
        return false;

    /* Reject NaN and values outside the valid alpha range. */
    if (!(opacity >= 0.0f && opacity <= 1.0f))
        return false;

    materials[type].opacity = opacity;
    return true;
}

bool voxelSetMaterialFaceTexture(
    BlockType type,
    VoxelFace face,
    VoxelAtlasRect rect
) {
    if (type <= BLOCK_AIR || type >= BLOCK_TYPE_COUNT)
        return false;

    if (face < 0 || face >= VOXEL_FACE_COUNT)
        return false;

    if (
        !(rect.u >= 0.0f && rect.u <= 1.0f) ||
        !(rect.v >= 0.0f && rect.v <= 1.0f) ||
        !(rect.width > 0.0f && rect.width <= 1.0f) ||
        !(rect.height > 0.0f && rect.height <= 1.0f) ||
        rect.u + rect.width > 1.0f ||
        rect.v + rect.height > 1.0f
    ) {
        return false;
    }

    materials[type].textures[face] = rect;
    return true;
}

bool voxelSetMaterialFaceRotation(
    BlockType type,
    VoxelFace face,
    uint8_t quarterTurns
) {
    if (
        type <= BLOCK_AIR ||
        type >= BLOCK_TYPE_COUNT ||
        face < 0 ||
        face >= VOXEL_FACE_COUNT ||
        quarterTurns >= 4
    ) {
        return false;
    }

    materials[type].textureRotation[face] = quarterTurns;
    return true;
}

bool voxelSetMaterialFaceRandomRotation(
    BlockType type,
    VoxelFace face,
    bool enabled
) {
    if (
        type <= BLOCK_AIR ||
        type >= BLOCK_TYPE_COUNT ||
        face < 0 ||
        face >= VOXEL_FACE_COUNT
    ) {
        return false;
    }

    const uint8_t bit = (uint8_t)(1u << face);

    if (enabled)
        materials[type].randomTextureRotationMask |= bit;
    else
        materials[type].randomTextureRotationMask &= (uint8_t)~bit;

    return true;
}

static VoxelFluidMaterial fluidMaterials[FLUID_TYPE_COUNT] = {
    [FLUID_NONE] = {
        .texturePath = NULL,
        .opacity = 0.0f
    },

    [FLUID_WATER] = {
        .texturePath = "resources/textures/fluids/water.png",
        .opacity = 0.72f
    },

    [FLUID_STEAM] = {
        .texturePath = "resources/textures/fluids/steam.png",
        .opacity = 0.42f
    },

    [FLUID_LAVA] = {
        .texturePath = "resources/textures/fluids/lava.png",
        .opacity = 1.0f
    },
};

const VoxelFluidMaterial *voxelGetFluidMaterial(FluidType type)
{
    if (type <= FLUID_NONE || type >= FLUID_TYPE_COUNT)
        return &fluidMaterials[FLUID_NONE];

    return &fluidMaterials[type];
}

bool voxelSetFluidMaterialTexture(FluidType type, VoxelAtlasRect rect)
{
    if (type <= FLUID_NONE || type >= FLUID_TYPE_COUNT)
        return false;

    if (
        !(rect.u >= 0.0f && rect.u <= 1.0f) ||
        !(rect.v >= 0.0f && rect.v <= 1.0f) ||
        !(rect.width > 0.0f && rect.width <= 1.0f) ||
        !(rect.height > 0.0f && rect.height <= 1.0f) ||
        rect.u + rect.width > 1.0f ||
        rect.v + rect.height > 1.0f
    ) {
        return false;
    }

    fluidMaterials[type].texture = rect;
    return true;
}