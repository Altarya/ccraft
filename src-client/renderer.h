#pragma once

#include "prims.h"

typedef struct
{
    bgfx_vertex_buffer_handle_t vertexBuffer;
    bgfx_index_buffer_handle_t indexBuffer;

    uint32_t indexCount;
} GpuMesh;

typedef struct {
    bgfx_texture_handle_t handle;
    uint16_t width;
    uint16_t height;
} GpuTexture;

extern bgfx_vertex_layout_t vertexLayout;
extern bgfx_program_handle_t basic_program;
extern bgfx_uniform_handle_t texture_sampler;

static bgfx_shader_handle_t load_shader(const char *path);
void renderer_init();
void transform_mesh(mat4 out, vec3 position, vec3 rotation, vec3 scale);
bool renderer_upload_mesh(GpuMesh* gpu, const Mesh* mesh);
void renderer_destroy_mesh(GpuMesh* gpu);
void renderer_draw_mesh(const GpuMesh* mesh, bgfx_program_handle_t program, bgfx_view_id_t view, const mat4 transform, const GpuTexture *texture);
bool renderer_load_texture(GpuTexture *texture, const char *path);
void renderer_destroy_texture(GpuTexture *texture);
void renderer_shutdown();