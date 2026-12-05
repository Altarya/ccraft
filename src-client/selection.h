#ifndef SELECTIONHED
#define SELECTIONHED

#include "commonHeaders.h"

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "renderer.h"
#include "voxelWorld.h"

typedef enum {
    VOXEL_SOURCE_NONE,
    VOXEL_SOURCE_TERRAIN,
    VOXEL_SOURCE_ASSEMBLY
} VoxelSource;

typedef struct {
    bool hit;
    VoxelSource source;

    BlockType blockType;
    Block block;

    // Integer coordinates of the hit voxel.
    int64_t x, y, z;

    // Dominant-axis face normal, in voxel-local coordinates.
    // Used by existing block placement code.
    int normalX, normalY, normalZ;

    float distance;

    // Exact intersection data, in block-local coordinates.
    float hitPosition[3];
    float hitNormal[3];
    float hitTriangle[3][3];

    // Only valid for assembly hits.
    uint64_t assemblyId;
} VoxelRayHit;

typedef struct {
    GPUMesh outline;
    GPUMesh face;
    bool initialized;

    VoxelRayHit hit;
    bool hasHit;

    float flashTimer;
    float flashBrightness;
    float lastBrightness;
} VoxelSelection;

extern vec3 blockPalette[BLOCK_TYPE_COUNT];

bool selectionInit(VoxelSelection *selection);
void selectionDestroy(VoxelSelection *selection);
void selectionUpdate(VoxelSelection *selection, const VoxelRayHit *hit, float deltaTime);
void selectionRender(const VoxelSelection *selection);

#endif