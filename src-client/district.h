#ifndef DISTRICTHED
#define DISTRICTHED

#include "corner.h"

#define DISTRICT_CORNER_COUNT 32
#define DISTRICT_SIZE (CORNER_SIZE * DISTRICT_CORNER_COUNT)

/*
 * Coordinates of a corner relative to its district.
 * Each axis ranges from 0 to 31.
 */
typedef struct {
    uint8_t x;
    uint8_t y;
    uint8_t z;
} CornerKey;

static inline size_t cornerKeyHash(const CornerKey *key) {
    const uint8_t coords[3] = {
        key->x,
        key->y,
        key->z
    };

    return (size_t)XXH3_64bits(coords, sizeof(coords));
}

static inline bool cornerKeyEqual(const CornerKey *a, const CornerKey *b) {
    return a->x == b->x && a->y == b->y && a->z == b->z;
}

#define T CornerMap, CornerKey, Corner*
#define i_hash cornerKeyHash
#define i_eq cornerKeyEqual
#include <stc/hashmap.h>

/*
 * Global coordinates identify this district in the world.
 * Its corners are stored using district-local coordinates.
 */
typedef struct District {
    int64_t x;
    int64_t y;
    int64_t z;

    CornerMap corners;
} District;

District *voxelDistrictInit(int64_t x, int64_t y, int64_t z);
void voxelDistrictDestroy(District *district);
Corner *voxelDistrictFindCorner(District *district, uint8_t x, uint8_t y, uint8_t z);
bool voxelDistrictAddCorner(District *district, uint8_t x, uint8_t y, uint8_t z);
uint8_t voxelDistrictGetBlock(District *district, int64_t x, int64_t y, int64_t z);
bool voxelDistrictRemoveCorner(District *district, uint8_t x, uint8_t y, uint8_t z);
bool voxelDistrictIsEmpty(const District *district);

#endif