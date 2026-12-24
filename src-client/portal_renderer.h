#ifndef PORTAL_RENDERER_H
#define PORTAL_RENDERER_H

#include "renderer.h"
#include "portal.h"
#include "camera.h"

#define PORTAL_RENDER_VIEW_BASE 3
#define PORTAL_RENDER_MAX 253
#define PORTAL_RENDER_WIDTH 512
#define PORTAL_RENDER_MIN_HEIGHT 128
#define PORTAL_RENDER_MAX_HEIGHT 1024
#define PORTAL_PLACEMENT_CLEARANCE 0.15f
#define PORTAL_PLACEMENT_WIDTH  1.25f
#define PORTAL_PLACEMENT_HEIGHT 2.0f

bool portalRendererInit(void);
void portalRendererShutdown(void);
void portalRendererRender(void);
void portalRendererRenderSplitObjects(void);

void portalRendererRegisterRenderable(
    b3BodyId body,
    const GPUMesh *opaqueMesh,
    const GPUMesh *translucentMesh,
    const GPUTexture *texture,
    float boundsRadius
);

void portalRendererUnregisterRenderable(b3BodyId body);

bool portalRendererGetEnteringObjectClipPlane(
    b3BodyId body,
    float radius,
    float plane[4]
);

float portalSnapGridCoordinate(float value);

#endif