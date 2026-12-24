#ifndef VOXEL_GEOMETRY_H
#define VOXEL_GEOMETRY_H

#include "corner.h"
#include "definition_loader.h"
#include "prims.h"

typedef Mesh VoxelGeometry;

bool voxelBuildBlockGeometry(Block block, VoxelGeometry *out);
void voxelGeometryDestroy(VoxelGeometry *geometry);
bool voxelBuildMeshFromBlocks(const Block blocks[CORNER_PADDED_VOLUME], VoxelMesh *out, bool buildCollisionMesh);
void voxelMeshDestroy(VoxelMesh *mesh);
bool voxelBlockHasCollision(Block block);
bool voxelBuildCollisionFromBlocks(const Block blocks[CORNER_PADDED_VOLUME], VoxelMesh *out);

typedef enum {
    VOXEL_FACE_NEG_X = 0,
    VOXEL_FACE_POS_X,
    VOXEL_FACE_NEG_Y,
    VOXEL_FACE_POS_Y,
    VOXEL_FACE_NEG_Z,
    VOXEL_FACE_POS_Z,
    VOXEL_FACE_COUNT
} VoxelFace;

typedef struct {
    float u;
    float v;
    float width;
    float height;
} VoxelAtlasRect;

typedef struct {
    float opacity;
    bool translucent;
    bool occludesOpaque;
    bool collidable;
    float textureScale;

    float density;
    float friction;

    int32_t hardness;
    int32_t toolLevel;

    uint8_t tint[3];

    bool cancelsGravity;
    bool flammable;

    bool slabSideTextureFullHeight;

    const char *texturePath;

    uint8_t faceTextureSlot[VOXEL_FACE_COUNT];
    uint8_t textureRotation[VOXEL_FACE_COUNT];
    uint8_t randomTextureRotationMask;

    VoxelAtlasRect textures[VOXEL_FACE_COUNT];
} VoxelMaterial;

typedef struct {
    const char *texturePath;
    float opacity;
    float textureScale;

    uint8_t tint[3];

    VoxelAtlasRect texture;

    uint8_t faceTextureSlot[VOXEL_FACE_COUNT];
    uint8_t textureRotation[VOXEL_FACE_COUNT];
    uint8_t randomTextureRotationMask;
} VoxelFluidMaterial;

bool voxelMaterialsInit(const DefinitionRegistry *registry);
void voxelMaterialsShutdown(void);

const VoxelFluidMaterial *voxelGetFluidMaterial(uint8_t type);
bool voxelSetFluidMaterialTexture(uint8_t type, VoxelAtlasRect rect);
const VoxelMaterial *voxelGetMaterial(uint8_t type);
bool isRegisteredBlockType(uint8_t type);
bool voxelSetMaterialOpacity(uint8_t type, float opacity);
bool voxelSetMaterialFaceTexture(uint8_t type, VoxelFace face, VoxelAtlasRect rect);
bool voxelSetMaterialFaceRotation(uint8_t type, VoxelFace face, uint8_t quarterTurns);
bool voxelSetMaterialFaceRandomRotation(uint8_t type, VoxelFace face, bool enabled);

#define VOXEL_FLUID_GRID_SIZE 10
#define VOXEL_FLUID_MESH_GRID_SIZE 4

#define VOXEL_FLUID_SAMPLE_COUNT \
    (VOXEL_FLUID_GRID_SIZE * VOXEL_FLUID_GRID_SIZE * VOXEL_FLUID_GRID_SIZE)

#define VOXEL_FLUID_SPACE_BYTES \
    ((VOXEL_FLUID_SAMPLE_COUNT + 7) / 8)

typedef struct {
    uint8_t solid[VOXEL_FLUID_SPACE_BYTES];

    uint16_t capacity;
} VoxelFluidSpace;

typedef struct {
    uint8_t filled[VOXEL_FLUID_SPACE_BYTES];

    uint16_t amount;
} VoxelFluidOccupancy;

bool voxelBuildFluidOccupancy(const VoxelFluidSpace *space, uint16_t amount, int8_t flowY, VoxelFluidOccupancy *out);
bool voxelFluidOccupancyIsFilled(const VoxelFluidOccupancy *occupancy, uint8_t x, uint8_t y, uint8_t z);
bool voxelBuildFluidCellOccupancy(Block block, FluidCell fluid, VoxelFluidSpace *space, VoxelFluidOccupancy *occupancy);
bool voxelBuildFluidSpace(Block block, VoxelFluidSpace *out);
bool voxelFluidSpaceIsSolid(const VoxelFluidSpace *space, uint8_t x, uint8_t y, uint8_t z);
uint16_t voxelBlockSolidVolume(Block block);
uint16_t voxelBlockFluidCapacity(Block block);
bool voxelBuildMeshFromBlocksAndFluids(const Block blocks[CORNER_PADDED_VOLUME], const FluidCell fluids[CORNER_PADDED_VOLUME], VoxelMesh *out, bool buildCollisionMesh);
bool voxelBuildFluidMeshFromBlocksAndFluids(const Block blocks[CORNER_PADDED_VOLUME], const FluidCell fluids[CORNER_PADDED_VOLUME], VoxelMesh *out);

#endif