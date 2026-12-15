#ifndef RENDERERHED
#define RENDERERHED

#pragma once

#include <SDL3_image/SDL_image.h>

#include "prims.h"

typedef struct
{
    bgfx_vertex_buffer_handle_t vertexBuffer;
    bgfx_index_buffer_handle_t indexBuffer;

    uint32_t indexCount;
} GPUMesh;

typedef struct {
    bgfx_texture_handle_t handle;
    uint16_t width;
    uint16_t height;
} GPUTexture;

typedef struct {
    bgfx_frame_buffer_handle_t frameBuffer;
    GPUTexture texture;
} GPURenderTarget;

extern bgfx_vertex_layout_t vertexLayout;
extern bgfx_program_handle_t basicProgram;
extern bgfx_uniform_handle_t textureSampler;
extern bgfx_uniform_handle_t meshParamsUniform;
extern GPUTexture testTexture;

bgfx_shader_handle_t loadShader(const char *path);
void rendererInit();
void rendererSetAffineTextureMapping(bool enabled);
void rendererSetUVPixelation(bool enabled);
void rendererSetPolygonJitter(bool enabled);
void transformMesh(mat4 out, vec3 position, vec3 rotation, vec3 scale);
bool rendererUploadMesh(GPUMesh* gpu, const Mesh* mesh);
void rendererDestroyMesh(GPUMesh* gpu);
void rendererDrawMeshTranslucent(const GPUMesh *mesh, bgfx_program_handle_t program, bgfx_view_id_t view, const mat4 transform, const GPUTexture *texture);
void rendererDrawMeshTranslucentAlpha(const GPUMesh *mesh, bgfx_program_handle_t program, bgfx_view_id_t view, const mat4 transform, const GPUTexture *texture, float alpha);
void rendererDrawMesh(const GPUMesh* mesh, bgfx_program_handle_t program, bgfx_view_id_t view, const mat4 transform, const GPUTexture *texture);
void rendererDrawMeshNoEffects(const GPUMesh* mesh, bgfx_program_handle_t program, bgfx_view_id_t view, const mat4 transform, const GPUTexture *texture);
bool rendererLoadTexture(GPUTexture *texture, const char *path);
void rendererDestroyTexture(GPUTexture *texture);
bool rendererCreateTextureRGBA(GPUTexture *texture, const uint8_t *pixels, uint16_t width, uint16_t height);
void rendererShutdown();
bool rendererCreateRenderTarget(GPURenderTarget *target, uint16_t width, uint16_t height);
void rendererDestroyRenderTarget(GPURenderTarget *target);
void rendererSetPortalClipPlane(bool enabled, const float plane[4], const float right[4], const float up[4], const float center[4]);

#endif