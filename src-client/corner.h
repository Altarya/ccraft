
#ifndef CORNERHED
#define CORNERHED

#include "block_storage.h"
#include "prims.h"
#include "renderer.h"
#include "physics.h"
#include "fluid.h"

/*
 * A corner contains its padded block storage and generated meshes.
 */
typedef struct {
    uint8_t x, y, z;

    BlockStore *blocks;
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

    uint8_t visibilityConnections[6];
    bool visibilityCacheValid;

    bool occlusionVisible;

    bgfx_occlusion_query_handle_t occlusionQuery;

    bool occlusionQuerySubmitted;
    bool occlusionQueryVisible;

    uint8_t occlusionInvisibleFrames;
} Corner;

Corner *voxelCornerInit(void);
void voxelCornerDestroy(Corner *corner);
bool voxelRebuildCorner(Corner *corner);
bool voxelRebuildCornerCollision(Corner *corner, b3Pos worldPosition);
bool voxelCornerEnsureFluidStorage(Corner *corner);
FluidCell voxelCornerGetFluid(const Corner *corner, int x, int y, int z);
bool voxelCornerSetFluid(Corner *corner, int x, int y, int z, FluidCell fluid);
void voxelCornerReleaseFluidsIfEmpty(Corner *corner);
bool voxelCornerSetFluidSimulationState(Corner *corner, size_t index, uint16_t evaporationTicks, uint8_t flowTicks);
void voxelCornerUpdateVisibilityCache(Corner *corner);

#endif
