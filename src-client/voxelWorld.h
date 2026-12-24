#ifndef VOXELWORLDHED
#define VOXELWORLDHED

#include "commonHeaders.h"
#include "assembly.h"

// Forward declaration.
// The actual definition will be in district.h.
typedef struct District District;

typedef struct {
    int64_t x;
    int64_t y;
    int64_t z;
} DistrictKey;

static inline size_t districtKeyHash(const DistrictKey *key) {
    const int64_t coords[3] = {
        key->x,
        key->y,
        key->z
    };

    return (size_t)XXH3_64bits(coords, sizeof(coords));
}

static inline bool districtKeyEqual(const DistrictKey *a, const DistrictKey *b) {
    return a->x == b->x &&
           a->y == b->y &&
           a->z == b->z;
}

#define T DistrictMap, DistrictKey, District*
#define i_hash districtKeyHash
#define i_eq districtKeyEqual
#include <stc/hashmap.h>

static inline size_t assemblyIdHash(const uint64_t *id) {
    return (size_t)XXH3_64bits(id, sizeof(*id));
}

static inline bool assemblyIdEqual(const uint64_t *a, const uint64_t *b) {
    return *a == *b;
}

#define T AssemblyMap, uint64_t, VoxelAssembly*
#define i_hash assemblyIdHash
#define i_eq assemblyIdEqual
#include <stc/hashmap.h>

typedef struct VoxelWorld {
    DistrictMap districts;
    AssemblyMap assemblies;

    uint64_t nextAssemblyId;

    uint64_t *dirtyAssemblyIds;
    size_t dirtyAssemblyCount;
    size_t dirtyAssemblyRead;
    size_t dirtyAssemblyCapacity;

    bool assemblyQueueFallback;
} VoxelWorld;

extern VoxelWorld theWorld;
extern uint64_t worldSeed;
extern bool theWorldInitialized;

bool voxelWorldInit(VoxelWorld *world);
District *voxelWorldFindDistrict(VoxelWorld *world, int64_t x, int64_t y, int64_t z);
bool voxelWorldAddDistrict(VoxelWorld *world, int64_t x, int64_t y, int64_t z);
void voxelWorldDestroy(VoxelWorld *world);
bool voxelWorldRemoveDistrict(VoxelWorld *world, int64_t x, int64_t y, int64_t z);
VoxelAssembly *voxelWorldFindAssembly(VoxelWorld *world, uint64_t id);
VoxelAssembly *voxelWorldCreateAssembly(VoxelWorld *world);
bool voxelWorldRemoveAssembly(VoxelWorld *world, uint64_t id);
bool voxelWorldRebuildDirtyAssemblies(VoxelWorld *world);
bool voxelWorldQueueAssembly(VoxelWorld *world, VoxelAssembly *assembly);
bool voxelWorldProcessDirtyAssemblies(VoxelWorld *world, size_t maxAssemblies);

#endif