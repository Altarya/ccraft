#ifndef WORLD_RENDERER_H
#define WORLD_RENDERER_H

#include "renderer.h"
#include "camera.h"

void worldRendererRender(
    bgfx_view_id_t view,
    const struct Camera *renderCamera
);

#endif