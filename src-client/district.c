#include "district.h"

#include <SDL3/SDL_stdinc.h>

District *voxelDistrictInit(int64_t x, int64_t y, int64_t z) {
    District *district = SDL_calloc(1, sizeof(*district));

    if (!district)
        return NULL;

    district->x = x;
    district->y = y;
    district->z = z;

    district->corners = CornerMap_init();

    return district;
}

void voxelDistrictDestroy(District *district) {
    if (!district)
        return;

    for (c_each(it, CornerMap, district->corners)) {
        Corner *corner = it.ref->second;

        voxelCornerDestroy(corner);
    }

    CornerMap_drop(&district->corners);

    SDL_free(district);
}

Corner *voxelDistrictFindCorner(
    District *district,
    uint8_t x,
    uint8_t y,
    uint8_t z
) {
    if (!district)
        return NULL;

    CornerKey key = {
        .x = x,
        .y = y,
        .z = z
    };

    CornerMap_iter it = CornerMap_find(&district->corners, key);

    return it.ref ? it.ref->second : NULL;
}

bool voxelDistrictAddCorner(
    District *district,
    uint8_t x,
    uint8_t y,
    uint8_t z
) {
    if (!district)
        return false;

    if (x >= DISTRICT_CORNER_COUNT ||
        y >= DISTRICT_CORNER_COUNT ||
        z >= DISTRICT_CORNER_COUNT)
        return false;

    if (voxelDistrictFindCorner(district, x, y, z))
        return false;

    Corner *corner = voxelCornerInit();

    if (!corner)
        return false;

    corner->x = x;
    corner->y = y;
    corner->z = z;

    CornerKey key = {
        .x = x,
        .y = y,
        .z = z
    };

    CornerMap_insert(&district->corners, key, corner);

    return true;
}

uint8_t voxelDistrictGetBlock(
    District *district,
    int64_t x,
    int64_t y,
    int64_t z
) {
    if (!district)
        return BLOCK_AIR;

    if (x < 0 || y < 0 || z < 0 ||
        x >= DISTRICT_SIZE ||
        y >= DISTRICT_SIZE ||
        z >= DISTRICT_SIZE)
        return BLOCK_AIR;

    /*
     * Find which corner contains this block.
     */
    uint8_t cornerX = (uint8_t)(x / CORNER_SIZE);
    uint8_t cornerY = (uint8_t)(y / CORNER_SIZE);
    uint8_t cornerZ = (uint8_t)(z / CORNER_SIZE);

    Corner *corner = voxelDistrictFindCorner(
        district,
        cornerX,
        cornerY,
        cornerZ
    );

    if (!corner)
        return BLOCK_AIR;

    /*
     * Coordinates within the corner itself.
     */
    int blockX = (int)(x % CORNER_SIZE);
    int blockY = (int)(y % CORNER_SIZE);
    int blockZ = (int)(z % CORNER_SIZE);

    return corner->blocks[
        CORNER_BLOCK_INDEX(blockX, blockY, blockZ)
    ];
}

bool voxelDistrictRemoveCorner(
    District *district,
    uint8_t x,
    uint8_t y,
    uint8_t z
) {
    if (!district)
        return false;

    CornerKey key = {
        .x = x,
        .y = y,
        .z = z
    };

    CornerMap_iter it = CornerMap_find(&district->corners, key);

    if (!it.ref)
        return false;

    /*
     * Destroy CPU and GPU resources before removing the entry.
     */
    voxelCornerDestroy(it.ref->second);

    CornerMap_erase_at(&district->corners, it);

    return true;
}

bool voxelDistrictIsEmpty(const District *district) {
    if (!district)
        return true;

    return CornerMap_size(&district->corners) == 0;
}