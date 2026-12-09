
#ifndef CORNERHED
#define CORNERHED

#include "prims.h"
#include "renderer.h"
#include "physics.h"
#include "fluid.h"

/*
 * A corner contains 32x32x32 blocks.
 *
 * Padding adds a one-block border on every side, allowing
 * the mesher to inspect neighbouring blocks when generating
 * geometry at corner boundaries.
 */
#define CORNER_SIZE 32
#define CORNER_PAD  1

#define CORNER_STRIDE (CORNER_SIZE + CORNER_PAD * 2)

#define CORNER_VOLUME \
    (CORNER_SIZE * CORNER_SIZE * CORNER_SIZE)

#define CORNER_PADDED_VOLUME \
    (CORNER_STRIDE * CORNER_STRIDE * CORNER_STRIDE)

/*
 * Index into the padded block array.
 *
 * Coordinates are in engine space: X right, Y up, Z forward.
 */
#define CORNER_INDEX(x, y, z) \
    ((x) + (y) * CORNER_STRIDE + (z) * CORNER_STRIDE * CORNER_STRIDE)

/*
 * Index into the actual 32x32x32 block area,
 * accounting for the padding border.
 */
#define CORNER_BLOCK_INDEX(x, y, z) \
    CORNER_INDEX( \
        (x) + CORNER_PAD, \
        (y) + CORNER_PAD, \
        (z) + CORNER_PAD \
    )

/*
 * A corner contains its padded block storage and generated meshes.
 */
typedef struct {
    uint8_t x, y, z;

    Block *blocks;
    FluidCell *fluids;

    VoxelMesh mesh;

    GPUMesh opaqueGpuMesh;
    GPUMesh translucentGpuMesh;
    GPUMesh fluidGpuMesh;

    b3BodyId physicsBody;
    b3MeshData *physicsMesh;

    uint64_t blockRevision;
    uint64_t meshRevision;

    uint64_t fluidRevision;
    uint64_t fluidMeshRevision;

    bool dirty;
    bool meshQueued;
    bool meshInFlight;
    bool meshPriority;

    bool fluidDirty;
    bool fluidQueued;
    bool fluidInFlight;
    bool fluidResubmit;

    bool collisionDirty;
    bool collisionQueued;

    bool hasBlocks;
    bool hasFluids;
} Corner;

Corner *voxelCornerInit(void);
void voxelCornerDestroy(Corner *corner);
bool voxelRebuildCorner(Corner *corner);
bool voxelRebuildCornerCollision(Corner *corner, b3Pos worldPosition);
bool voxelCornerEnsureBlockStorage(Corner *corner);
void voxelCornerReleaseIfEmpty(Corner *corner);
bool voxelCornerEnsureFluidStorage(Corner *corner);
FluidCell voxelCornerGetFluid(const Corner *corner, int x, int y, int z);
bool voxelCornerSetFluid(Corner *corner, int x, int y, int z, FluidCell fluid);
void voxelCornerReleaseFluidsIfEmpty(Corner *corner);
bool voxelCornerSetFluidSimulationState(Corner *corner, size_t index, uint16_t evaporationTicks, uint8_t flowTicks);

#endif
