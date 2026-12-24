#ifndef VOXEL_INTERACTION_H
#define VOXEL_INTERACTION_H

#include "selection.h"

/* Selected material and shape configuration. */
extern int selectedBlockType;
extern int selectedBlockWidth;
extern int selectedBlockHeight;
extern int selectedBlockDepth;
extern int selectedBlockShape;

/* World interaction. */
bool voxelInteractionRaycast(VoxelRayHit *outHit);
bool voxelInteractionBreak(const VoxelRayHit *hit);
bool voxelInteractionPlace(const VoxelRayHit *hit, bool createAssembly);

#endif