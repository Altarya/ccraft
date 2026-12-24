#ifndef PORTAL_INTERACTION_H
#define PORTAL_INTERACTION_H

#include <stdbool.h>

#include "voxel_interaction.h"

bool portalInteractionPlaceTestPortal(const VoxelRayHit *hit, bool portalA);
void portalInteractionReset(void);
void createTestPortalPair();
float portalSnapGridCoordinate(float value);

#endif