#ifndef VOXELWORLDHED
#define VOXELWORLDHED

#include "commonHeaders.h"

// Forward declaration.
// The actual definition will be in district.h.
typedef struct District District;

// A district's position in the global district grid.
typedef struct {
    int64_t x;
    int64_t y;
    int64_t z;
} DistrictKey;


// --------------------------------------------------
// District key hashing
// --------------------------------------------------

static inline size_t districtKeyHash(const DistrictKey *key)
{
    // Hash explicit coordinates rather than struct memory.
    // This avoids hashing any potential padding bytes.
    const int64_t coords[3] = {
        key->x,
        key->y,
        key->z
    };

    return (size_t)XXH3_64bits(coords, sizeof(coords));
}

static inline bool districtKeyEqual(
    const DistrictKey *a,
    const DistrictKey *b)
{
    return a->x == b->x &&
           a->y == b->y &&
           a->z == b->z;
}


// --------------------------------------------------
// District map specialization
// --------------------------------------------------

#define T DistrictMap, DistrictKey, District*
#define i_hash districtKeyHash
#define i_eq districtKeyEqual
#include <stc/hashmap.h>


// --------------------------------------------------
// Voxel world
// --------------------------------------------------

typedef struct {
    DistrictMap districts;
} VoxelWorld;


// --------------------------------------------------
// World functions
// --------------------------------------------------

bool voxelWorldInit(VoxelWorld *world);

District *voxelWorldFindDistrict(
    VoxelWorld *world,
    int64_t x,
    int64_t y,
    int64_t z
);

bool voxelWorldAddDistrict(
    VoxelWorld *world,
    int64_t x,
    int64_t y,
    int64_t z
);

void voxelWorldDestroy(VoxelWorld *world);

bool voxelWorldRemoveDistrict(
    VoxelWorld *world,
    int64_t x,
    int64_t y,
    int64_t z
);

#endif