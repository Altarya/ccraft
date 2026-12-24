#include "voxel_atlas.h"

#include "voxel_geometry.h"

#define VOXEL_TILE_SIZE       32
#define VOXEL_TILE_GUTTER      1
#define VOXEL_TILE_CELL_SIZE  (VOXEL_TILE_SIZE + VOXEL_TILE_GUTTER * 2)

#define VOXEL_ATLAS_MAX_SIZE 4096

typedef struct {
    const char *path;

    uint8_t *pixels;

    int width;
    int height;

    uint32_t firstTile;
    uint32_t tileCount;

    bool valid;
} AtlasSource;

static GPUTexture atlasTexture = {
    .handle = { UINT16_MAX },
    .width = 0,
    .height = 0
};

static bool atlasInitialized = false;

static uint32_t nextPowerOfTwo(uint32_t value)
{
    if (value <= 1)
        return 1;

    --value;

    value |= value >> 1;
    value |= value >> 2;
    value |= value >> 4;
    value |= value >> 8;
    value |= value >> 16;

    return value + 1;
}

static bool loadSource(AtlasSource *source)
{
    if (!source || !source->path)
        return false;

    SDL_Surface *loaded = IMG_Load(source->path);

    if (!loaded) {
        SDL_Log(
            "Could not load voxel texture '%s': %s",
            source->path,
            SDL_GetError()
        );

        return false;
    }

    SDL_Surface *rgba = SDL_ConvertSurface(
        loaded,
        SDL_PIXELFORMAT_RGBA32
    );

    SDL_DestroySurface(loaded);

    if (!rgba) {
        SDL_Log(
            "Could not convert voxel texture '%s': %s",
            source->path,
            SDL_GetError()
        );

        return false;
    }

    if (
        rgba->w <= 0 ||
        rgba->h != VOXEL_TILE_SIZE ||
        rgba->w % VOXEL_TILE_SIZE != 0
    ) {
        SDL_Log(
            "Invalid voxel texture dimensions for '%s': %dx%d. "
            "Expected 32*N x 32.",
            source->path,
            rgba->w,
            rgba->h
        );

        SDL_DestroySurface(rgba);
        return false;
    }

    const size_t rowSize = (size_t)rgba->w * 4;
    const size_t imageSize = rowSize * (size_t)rgba->h;

    uint8_t *pixels = SDL_malloc(imageSize);

    if (!pixels) {
        SDL_DestroySurface(rgba);
        return false;
    }

    if (SDL_MUSTLOCK(rgba) && !SDL_LockSurface(rgba)) {
        SDL_free(pixels);
        SDL_DestroySurface(rgba);
        return false;
    }

    for (int y = 0; y < rgba->h; ++y) {
        SDL_memcpy(
            pixels + (size_t)y * rowSize,
            (const uint8_t *)rgba->pixels +
                (size_t)y * (size_t)rgba->pitch,
            rowSize
        );
    }

    if (SDL_MUSTLOCK(rgba))
        SDL_UnlockSurface(rgba);

    source->pixels = pixels;
    source->width = rgba->w;
    source->height = rgba->h;
    source->tileCount = (uint32_t)(
        rgba->w / VOXEL_TILE_SIZE
    );
    source->valid = true;

    SDL_DestroySurface(rgba);

    return true;
}

/*
 * Copy one 32x32 tile into a 34x34 atlas cell.
 *
 * The surrounding pixels duplicate the nearest edge pixels.
 * This prevents linear filtering from sampling neighbouring tiles.
 */
static void copyTileWithGutter(
    uint8_t *atlas,
    uint32_t atlasWidth,
    uint32_t atlasHeight,
    uint32_t columns,
    uint32_t tileIndex,
    const uint8_t *source,
    uint32_t sourceWidth,
    uint32_t sourceTileX
) {
    const uint32_t cellX =
        (tileIndex % columns) * VOXEL_TILE_CELL_SIZE;

    const uint32_t cellY =
        (tileIndex / columns) * VOXEL_TILE_CELL_SIZE;

    for (uint32_t y = 0; y < VOXEL_TILE_CELL_SIZE; ++y) {
        int sourceY = (int)y - VOXEL_TILE_GUTTER;

        if (sourceY < 0)
            sourceY = 0;

        if (sourceY >= VOXEL_TILE_SIZE)
            sourceY = VOXEL_TILE_SIZE - 1;

        for (uint32_t x = 0; x < VOXEL_TILE_CELL_SIZE; ++x) {
            int sourceX = (int)x - VOXEL_TILE_GUTTER;

            if (sourceX < 0)
                sourceX = 0;

            if (sourceX >= VOXEL_TILE_SIZE)
                sourceX = VOXEL_TILE_SIZE - 1;

            const uint32_t sx =
                sourceTileX + (uint32_t)sourceX;

            const size_t sourceOffset =
                ((size_t)sourceY * sourceWidth + sx) * 4;

            const size_t destinationOffset =
                ((size_t)(cellY + y) * atlasWidth +
                    (cellX + x)) * 4;

            SDL_memcpy(
                atlas + destinationOffset,
                source + sourceOffset,
                4
            );
        }
    }

    (void)atlasHeight;
}

static VoxelAtlasRect getTileRect(
    uint32_t tileIndex,
    uint32_t atlasWidth,
    uint32_t atlasHeight,
    uint32_t columns
) {
    const uint32_t cellX =
        (tileIndex % columns) * VOXEL_TILE_CELL_SIZE;

    const uint32_t cellY =
        (tileIndex / columns) * VOXEL_TILE_CELL_SIZE;

    return (VoxelAtlasRect) {
        .u = ((float)cellX + 1.5f) / (float)atlasWidth,
        .v = ((float)cellY + 1.5f) / (float)atlasHeight,
        .width = 31.0f / (float)atlasWidth,
        .height = 31.0f / (float)atlasHeight
    };
}

static void setAllMaterialFaces(
    uint8_t type,
    VoxelAtlasRect rect
){
    for (int face = 0; face < VOXEL_FACE_COUNT; ++face) {
        voxelSetMaterialFaceTexture(
            type,
            (VoxelFace)face,
            rect
        );
    }
}

static void destroySources(
    AtlasSource *sources,
    uint32_t count
) {
    if (!sources)
        return;

    for (uint32_t i = 0; i < count; ++i) {
        SDL_free(sources[i].pixels);
        sources[i].pixels = NULL;
    }
}

static bool makeFallbackFluidTexture(
    AtlasSource *source,
    FluidType type
) {
    if (!source)
        return false;

    const size_t pixelCount =
        VOXEL_TILE_SIZE * VOXEL_TILE_SIZE;

    uint8_t *pixels = SDL_malloc(pixelCount * 4);

    if (!pixels)
        return false;

    for (int y = 0; y < VOXEL_TILE_SIZE; ++y) {
        for (int x = 0; x < VOXEL_TILE_SIZE; ++x) {
            const unsigned int hash =
                (unsigned int)(x * 374761393u) ^
                (unsigned int)(y * 668265263u);

            const unsigned int variation =
                (hash ^ (hash >> 13)) & 7u;

            const size_t index =
                ((size_t)y * VOXEL_TILE_SIZE + x) * 4;

            if (type == FLUID_WATER) {
                /*
                 * Subtle blue variation, with a mostly opaque
                 * texture. The fluid material controls blending.
                 */
                pixels[index + 0] = (uint8_t)(35 + variation);
                pixels[index + 1] = (uint8_t)(115 + variation * 2);
                pixels[index + 2] = (uint8_t)(205 + variation);
                pixels[index + 3] = 255;
            } else {
                /*
                 * Pale, slightly varied steam texture.
                 */
                pixels[index + 0] = (uint8_t)(205 + variation * 2);
                pixels[index + 1] = (uint8_t)(215 + variation * 2);
                pixels[index + 2] = 225;
                pixels[index + 3] = 255;
            }
        }
    }

    source->pixels = pixels;
    source->width = VOXEL_TILE_SIZE;
    source->height = VOXEL_TILE_SIZE;
    source->tileCount = 1;
    source->valid = true;

    SDL_Log(
        "Using procedural fallback texture for fluid type %d.",
        (int)type
    );

    return true;
}

bool voxelAtlasInit(void)
{
    if (atlasInitialized)
        return true;

    const size_t blockCount = voxelContentDefinitions.blockCount;
    const size_t fluidCount = voxelContentDefinitions.fluidCount;

    if (!blockCount || !voxelContentDefinitions.initialized)
        return false;

    const size_t maxSources = blockCount + fluidCount;

    AtlasSource *sources = SDL_calloc(
        maxSources,
        sizeof(AtlasSource)
    );

    int *typeSource = SDL_malloc(
        blockCount * sizeof(int)
    );

    int *fluidSource = SDL_malloc(
        (fluidCount + 1) * sizeof(int)
    );

    if (!sources || !typeSource || !fluidSource) {
        SDL_free(sources);
        SDL_free(typeSource);
        SDL_free(fluidSource);
        return false;
    }

    for (size_t i = 0; i < blockCount; ++i)
        typeSource[i] = -1;

    for (size_t i = 0; i <= fluidCount; ++i)
        fluidSource[i] = -1;

    uint32_t sourceCount = 0;

    /*
     * Collect unique material texture paths.
     */
    for (int type = 1; type < blockCount; ++type) {
        const VoxelMaterial *material =
            voxelGetMaterial((BlockType)type);

        if (!material || !material->texturePath)
            continue;

        int sourceIndex = -1;

        for (uint32_t i = 0; i < sourceCount; ++i) {
            if (SDL_strcmp(
                sources[i].path,
                material->texturePath
            ) == 0) {
                sourceIndex = (int)i;
                break;
            }
        }

        if (sourceIndex < 0) {
            sourceIndex = (int)sourceCount;

            sources[sourceCount].path =
                material->texturePath;

            ++sourceCount;
        }

        typeSource[type] = sourceIndex;
    }

    for (int type = 1; type <= fluidCount; ++type) {
        const VoxelFluidMaterial *material =
            voxelGetFluidMaterial((FluidType)type);

        if (!material || !material->texturePath)
            continue;

        int sourceIndex = -1;

        for (uint32_t i = 0; i < sourceCount; ++i) {
            if (SDL_strcmp(
                sources[i].path,
                material->texturePath
            ) == 0) {
                sourceIndex = (int)i;
                break;
            }
        }

        if (sourceIndex < 0) {
            if (sourceCount >= maxSources)
                return false;

            sourceIndex = (int)sourceCount;

            sources[sourceCount].path = material->texturePath;
            ++sourceCount;
        }

        fluidSource[type] = sourceIndex;
    }

    uint32_t tileCount = 1; /* Tile zero is white. */

    for (uint32_t i = 0; i < sourceCount; ++i) {
        if (!loadSource(&sources[i])) {
            bool isFluidSource = false;
            FluidType fallbackType = FLUID_NONE;

            for (int type = FLUID_WATER; type < FLUID_TYPE_COUNT; ++type) {
                if (fluidSource[type] == (int)i) {
                    isFluidSource = true;
                    fallbackType = (FluidType)type;
                    break;
                }
            }

            if (
                isFluidSource &&
                !makeFallbackFluidTexture(&sources[i], fallbackType)
            ) {
                destroySources(sources, sourceCount);
                return false;
            }
        }

        if (!sources[i].valid)
            continue;

        if (sources[i].tileCount > UINT32_MAX - tileCount) {
            destroySources(sources, sourceCount);
            return false;
        }

        sources[i].firstTile = tileCount;
        tileCount += sources[i].tileCount;
    }

    /*
     * Calculate a compact grid layout.
     */
    uint32_t columns = 1;

    while (columns * columns < tileCount)
        ++columns;

    const uint32_t rows =
        (tileCount + columns - 1) / columns;

    const uint32_t atlasWidth = nextPowerOfTwo(
        columns * VOXEL_TILE_CELL_SIZE
    );

    const uint32_t atlasHeight = nextPowerOfTwo(
        rows * VOXEL_TILE_CELL_SIZE
    );

    if (
        atlasWidth > VOXEL_ATLAS_MAX_SIZE ||
        atlasHeight > VOXEL_ATLAS_MAX_SIZE ||
        atlasWidth > UINT16_MAX ||
        atlasHeight > UINT16_MAX
    ) {
        SDL_Log(
            "Voxel atlas exceeds maximum dimensions: %ux%u",
            atlasWidth,
            atlasHeight
        );

        destroySources(sources, sourceCount);
        return false;
    }

    const uint64_t allocationSize =
        (uint64_t)atlasWidth * atlasHeight * 4u;

    if (allocationSize > SIZE_MAX) {
        destroySources(sources, sourceCount);
        return false;
    }

    uint8_t *atlas = SDL_calloc(
        1,
        (size_t)allocationSize
    );

    if (!atlas) {
        destroySources(sources, sourceCount);
        return false;
    }

    /*
     * Tile zero: pure white fallback.
     */
    const uint8_t whiteTile[4] = {
        255, 255, 255, 255
    };

    copyTileWithGutter(
        atlas,
        atlasWidth,
        atlasHeight,
        columns,
        0,
        whiteTile,
        1,
        0
    );

    /*
     * Copy all source tiles into their atlas cells.
     */
    for (uint32_t i = 0; i < sourceCount; ++i) {
        AtlasSource *source = &sources[i];

        if (!source->valid)
            continue;

        for (uint32_t tile = 0; tile < source->tileCount; ++tile) {
            copyTileWithGutter(
                atlas,
                atlasWidth,
                atlasHeight,
                columns,
                source->firstTile + tile,
                source->pixels,
                (uint32_t)source->width,
                tile * VOXEL_TILE_SIZE
            );
        }
    }

    /*
     * Every material initially points to the white fallback.
     */
    const VoxelAtlasRect whiteRect = getTileRect(
        0,
        atlasWidth,
        atlasHeight,
        columns
    );

    for (int type = BLOCK_GRASS; type < BLOCK_TYPE_COUNT; ++type)
        setAllMaterialFaces((BlockType)type, whiteRect);

    /*
     * Assign the requested source tile to each material face.
     */
    for (int type = 1; type < blockCount; ++type) {
        const int sourceIndex = typeSource[type];

        if (sourceIndex < 0)
            continue;

        AtlasSource *source = &sources[sourceIndex];

        if (!source->valid)
            continue;

        const VoxelMaterial *material =
            voxelGetMaterial((BlockType)type);

        for (int face = 0; face < VOXEL_FACE_COUNT; ++face) {
            const uint32_t slot =
                material->faceTextureSlot[face];

            if (slot >= source->tileCount) {
                SDL_Log(
                    "Texture slot %u is invalid for %s face %d. "
                    "Using white fallback.",
                    slot,
                    source->path,
                    face
                );

                continue;
            }

            const uint32_t tileIndex =
                source->firstTile + slot;

            const VoxelAtlasRect rect = getTileRect(
                tileIndex,
                atlasWidth,
                atlasHeight,
                columns
            );

            voxelSetMaterialFaceTexture(
                (BlockType)type,
                (VoxelFace)face,
                rect
            );
        }
    }

    for (int type = 1; type <= fluidCount; ++type) {
        const int sourceIndex = fluidSource[type];

        if (sourceIndex < 0)
            continue;

        AtlasSource *source = &sources[sourceIndex];

        if (!source->valid || source->tileCount == 0)
            continue;

        const VoxelAtlasRect rect = getTileRect(
            source->firstTile,
            atlasWidth,
            atlasHeight,
            columns
        );

        voxelSetFluidMaterialTexture(
            (FluidType)type,
            rect
        );
    }

    /*
     * Upload the finished atlas.
     */
    const bool uploaded = rendererCreateTextureRGBA(
        &atlasTexture,
        atlas,
        (uint16_t)atlasWidth,
        (uint16_t)atlasHeight
    );

    SDL_free(atlas);
    destroySources(sources, sourceCount);

    if (!uploaded) {
        SDL_Log("Failed to upload voxel texture atlas.");
        return false;
    }

    atlasInitialized = true;

    SDL_Log(
        "Voxel atlas created: %ux%u, %u tiles, %u source images.",
        atlasWidth,
        atlasHeight,
        tileCount,
        sourceCount
    );

    SDL_free(typeSource);
    SDL_free(fluidSource);
    SDL_free(sources);

    return true;
}

const GPUTexture *voxelAtlasGetTexture(void)
{
    return atlasInitialized ? &atlasTexture : NULL;
}

void voxelAtlasShutdown(void)
{
    if (!atlasInitialized)
        return;

    rendererDestroyTexture(&atlasTexture);

    atlasTexture.handle.idx = UINT16_MAX;
    atlasTexture.width = 0;
    atlasTexture.height = 0;

    atlasInitialized = false;
}