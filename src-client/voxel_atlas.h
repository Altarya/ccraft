#ifndef VOXEL_ATLAS_H
#define VOXEL_ATLAS_H

#include "renderer.h"

bool voxelAtlasInit(void);
void voxelAtlasShutdown(void);

const GPUTexture *voxelAtlasGetTexture(void);

#endif