
#ifndef ASSEMBLYHED
#define ASSEMBLYHED

#include "commonHeaders.h"
#include "prims.h"
#include "renderer.h"
#include "physics.h"
#include "corner.h"

struct VoxelWorld;

typedef struct {
    int64_t x;
    int64_t y;
    int64_t z;
} AssemblyBlockKey;

static inline size_t assemblyBlockKeyHash(const AssemblyBlockKey *key) {
    const int64_t coords[3] = {
        key->x,
        key->y,
        key->z
    };

    return (size_t)XXH3_64bits(coords, sizeof(coords));
}

static inline bool assemblyBlockKeyEqual(
    const AssemblyBlockKey *a,
    const AssemblyBlockKey *b
) {
    return a->x == b->x &&
           a->y == b->y &&
           a->z == b->z;
}

/*
 * Assembly blocks use exactly the same Block representation
 * as static Corner terrain.
 */
#define T AssemblyBlockMap, AssemblyBlockKey, Block
#define i_hash assemblyBlockKeyHash
#define i_eq assemblyBlockKeyEqual
#include <stc/hashmap.h>

typedef struct {
    uint64_t id;

    // World-space origin.
    b3Pos position;

    // Sparse assembly-local block storage.
    AssemblyBlockMap blocks;

    VoxelMesh mesh;

    GPUMesh opaqueGpuMesh;
    GPUMesh translucentGpuMesh;

    b3BodyId physicsBody;

    struct VoxelWorld *world;
    bool rebuildQueued;

    bool dirty;
    bool gpuDirty;
    bool collisionDirty;
} VoxelAssembly;

VoxelAssembly *voxelAssemblyInit(uint64_t id);
void voxelAssemblyDestroy(VoxelAssembly *assembly);

/*
 * Creates or replaces a full-sized cube block.
 */
bool voxelAssemblySetBlock(
    VoxelAssembly *assembly,
    int64_t x,
    int64_t y,
    int64_t z,
    BlockType type
);

/*
 * Creates or replaces a block with custom geometry.
 */
bool voxelAssemblySetBlockShape(
    VoxelAssembly *assembly,
    int64_t x,
    int64_t y,
    int64_t z,
    Block block
);

Block voxelAssemblyGetBlock(
    const VoxelAssembly *assembly,
    int64_t x,
    int64_t y,
    int64_t z
);

bool voxelAssemblyRemoveBlock(
    VoxelAssembly *assembly,
    int64_t x,
    int64_t y,
    int64_t z
);

bool voxelAssemblyRebuildMesh(VoxelAssembly *assembly);
bool voxelAssemblyRebuildGPU(VoxelAssembly *assembly);
bool voxelAssemblyRebuildCollision(VoxelAssembly *assembly);
bool voxelAssemblyRebuild(VoxelAssembly *assembly);
bool voxelAssemblyGetMass(const VoxelAssembly *assembly, float *mass);
bool voxelAssemblySetBlockShape(VoxelAssembly *assembly, int64_t x, int64_t y, int64_t z, Block block);
Block voxelAssemblyGetBlock(const VoxelAssembly *assembly, int64_t x, int64_t y, int64_t z);

#endif
