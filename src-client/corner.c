#include "corner.h"

#include <SDL3/SDL_stdinc.h>

#define STBVOX_CONFIG_MODE 20
#define STBVOX_CONFIG_PRECISION_Z 1
#define STB_VOXEL_RENDER_IMPLEMENTATION
#include <stb_voxel_render.h>

static const stbvox_rgb block_palette[] = {
    [BLOCK_AIR]   = {   0,   0,   0 },
    [BLOCK_GRASS] = {  80, 180,  60 },
    [BLOCK_DIRT]  = { 120,  80,  45 },
    [BLOCK_STONE] = { 130, 130, 135 },
    [BLOCK_SAND]  = { 220, 200, 130 },
    [BLOCK_WATER] = {  50, 110, 220 },
    [BLOCK_CLOUD] = { 255, 255, 255 },
};

static unsigned char block_geometry[] = {
    [BLOCK_AIR]   = STBVOX_GEOM_empty,
    [BLOCK_GRASS] = STBVOX_GEOM_solid,
    [BLOCK_DIRT]  = STBVOX_GEOM_solid,
    [BLOCK_STONE] = STBVOX_GEOM_solid,
    [BLOCK_SAND]  = STBVOX_GEOM_solid,
    [BLOCK_WATER] = STBVOX_GEOM_solid,
    [BLOCK_CLOUD] = STBVOX_GEOM_solid,
};

static bool buildStbInput(const uint8_t *blocks, stbvox_block_type *blocktypes, stbvox_rgb *colors) {
    for (int z = 0; z < CORNER_STRIDE; ++z) {
        for (int y = 0; y < CORNER_STRIDE; ++y) {
            for (int x = 0; x < CORNER_STRIDE; ++x) {

                // Engine Y-up -> stb Z-up.
                int src = CORNER_INDEX(x, z, y);

                // stb requires Z to be consecutive.
                int dst =
                    x * CORNER_STRIDE * CORNER_STRIDE +
                    y * CORNER_STRIDE +
                    z;

                uint8_t type = blocks[src];

                if (type >= BLOCK_TYPE_COUNT)
                    return false;

                blocktypes[dst] = type;
                colors[dst] = block_palette[type];
            }
        }
    }

    return true;
}

/*
 * Mode 20 produces four vertices per quad,
 * with each vertex occupying 8 bytes.
 */
#define STB_QUAD_SIZE 32

static const float stb_normals[6][3] = {
    {  1,  0,  0 }, // East
    {  0,  1,  0 }, // North
    { -1,  0,  0 }, // West
    {  0, -1,  0 }, // South
    {  0,  0,  1 }, // Up
    {  0,  0, -1 }  // Down
};

static void decodeVertex(Vertex3D *vertex, uint32_t packed, const uint8_t face[4], bool _isAssembly) {
    float sx = (float)( packed        & 127u);
    float sy = (float)((packed >>  7) & 127u);
    float sz = (float)((packed >> 14) & 511u) * 0.5f;

    // Convert stb Z-up coordinates back into engine Y-up.
    // Subtract one to remove the padded-border offset.
    vertex->x = sx - (_isAssembly ? 2.0f : 1.0f);
    vertex->y = sz - (_isAssembly ? 2.0f : 1.0f);
    vertex->z = sy - (_isAssembly ? 2.0f : 1.0f);

    uint8_t normal_index = (face[3] >> 2) & 31u;

    if (normal_index < 6) {
        vertex->nx = stb_normals[normal_index][0];
        vertex->ny = stb_normals[normal_index][2];
        vertex->nz = stb_normals[normal_index][1];
    } else {
        vertex->nx = 0.0f;
        vertex->ny = 1.0f;
        vertex->nz = 0.0f;
    }

    vertex->u = 0.0f;
    vertex->v = 0.0f;

    vertex->r = face[0] / 255.0f;
    vertex->g = face[1] / 255.0f;
    vertex->b = face[2] / 255.0f;
    vertex->a = 1.0f;
}

static bool buildStbMesh(const uint8_t *blocks, Mesh *out, bool _isAssembly) {
    if (!blocks || !out)
        return false;

    SDL_memset(out, 0, sizeof(*out));

    stbvox_mesh_maker maker;
    stbvox_init_mesh_maker(&maker);

    const size_t padded_volume = CORNER_PADDED_VOLUME;
    const size_t max_quads = (size_t)CORNER_VOLUME * 6;

    /*
     * Query the buffer count first. This refreshes the
     * maker's configuration before querying its quad size.
     */
    int buffer_count = stbvox_get_buffer_count(&maker);
    int bytes_per_quad = stbvox_get_buffer_size_per_quad(&maker, 0);

    if (buffer_count != 1 || bytes_per_quad != STB_QUAD_SIZE) {
        SDL_Log(
            "Invalid stb voxel output configuration: "
            "buffers=%d, bytes_per_quad=%d",
            buffer_count,
            bytes_per_quad
        );

        return false;
    }

    const size_t output_capacity =
        max_quads * (size_t)bytes_per_quad;

    stbvox_block_type *blocktypes = NULL;
    stbvox_rgb *colors = NULL;
    uint8_t *stb_output = NULL;

    Mesh result = {0};

    blocktypes = SDL_malloc(
        padded_volume * sizeof(*blocktypes)
    );

    colors = SDL_malloc(
        padded_volume * sizeof(*colors)
    );

    stb_output = SDL_malloc(output_capacity);

    if (!blocktypes || !colors || !stb_output) {
        SDL_Log("Failed to allocate stb voxel input/output buffers.");
        goto fail;
    }

    if (!buildStbInput(blocks, blocktypes, colors)) {
        SDL_Log("Failed to construct stb voxel input.");
        goto fail;
    }

    // Configure the mesh maker.
    stbvox_input_description *input =
        stbvox_get_input_description(&maker);

    SDL_memset(input, 0, sizeof(*input));

    input->blocktype = blocktypes;
    input->block_geometry = block_geometry;
    input->rgb = colors;

    // Z is consecutive in memory.
    stbvox_set_input_stride(
        &maker,
        CORNER_STRIDE * CORNER_STRIDE,
        CORNER_STRIDE
    );

    // Upper bounds are exclusive.
    stbvox_set_input_range(
        &maker,
        CORNER_PAD,
        CORNER_PAD,
        CORNER_PAD,
        CORNER_PAD + CORNER_SIZE,
        CORNER_PAD + CORNER_SIZE,
        CORNER_PAD + CORNER_SIZE
    );

    stbvox_set_buffer(
        &maker,
        0,
        0,
        stb_output,
        output_capacity
    );

    // Generate the mesh exactly once.
    int success = stbvox_make_mesh(&maker);

    int quad_count = stbvox_get_quad_count(&maker, 0);

    if (!success) {
        SDL_Log("STB voxel mesh generation ran out of output buffer space.");
        goto fail;
    }

    if (quad_count < 0)
        goto fail;

    if (quad_count == 0)
        goto success_empty;

    if ((uint64_t)quad_count * 4 > UINT32_MAX ||
        (uint64_t)quad_count * 6 > UINT32_MAX)
        goto fail;

    result.vertexCount = (uint32_t)quad_count * 4;
    result.indexCount = (uint32_t)quad_count * 6;

    result.vertices = SDL_malloc(
        (size_t)result.vertexCount * sizeof(Vertex3D)
    );

    result.indices = SDL_malloc(
        (size_t)result.indexCount * sizeof(uint32_t)
    );

    if (!result.vertices || !result.indices) {
        SDL_Log("Failed to allocate converted voxel mesh.");
        goto fail;
    }

    // Convert stb's packed quads into indexed triangles.
    for (int q = 0; q < quad_count; ++q) {

        const uint8_t *quad =
            stb_output + (size_t)q * (size_t)bytes_per_quad;

        uint32_t base_vertex = (uint32_t)q * 4;
        uint32_t base_index = (uint32_t)q * 6;

        for (int v = 0; v < 4; ++v) {

            uint32_t packed;

            const uint8_t *record =
                quad + (size_t)v * 8;

            SDL_memcpy(&packed, record, sizeof(packed));

            decodeVertex(&result.vertices[base_vertex + v], packed, record + 4, _isAssembly);
        }

        // Reverse winding after swapping Y and Z.
        result.indices[base_index + 0] = base_vertex + 0;
        result.indices[base_index + 1] = base_vertex + 2;
        result.indices[base_index + 2] = base_vertex + 1;

        result.indices[base_index + 3] = base_vertex + 0;
        result.indices[base_index + 4] = base_vertex + 3;
        result.indices[base_index + 5] = base_vertex + 2;
    }

    *out = result;

    SDL_free(blocktypes);
    SDL_free(colors);
    SDL_free(stb_output);

    return true;

success_empty:
    SDL_free(blocktypes);
    SDL_free(colors);
    SDL_free(stb_output);

    return true;

fail:
    SDL_free(result.vertices);
    SDL_free(result.indices);

    SDL_free(blocktypes);
    SDL_free(colors);
    SDL_free(stb_output);

    return false;
}

bool voxelBuildMeshFromBlocks(const uint8_t blocks[CORNER_PADDED_VOLUME], Mesh *out, bool _isAssembly) {
    return buildStbMesh(blocks, out, _isAssembly);
}

Corner *voxelCornerInit() {
    Corner *corner = SDL_calloc(1, sizeof(*corner));

    if (!corner)
        return NULL;

    corner->gpuMesh.vertexBuffer.idx = UINT16_MAX;
    corner->gpuMesh.indexBuffer.idx = UINT16_MAX;

    corner->physicsBody = b3_nullBodyId;

    corner->dirty = true;
    corner->collisionDirty = true;

    return corner;
}

void voxelCornerDestroy(Corner *corner) {
    if (!corner)
        return;

    physicsDestroyStaticMesh(corner->physicsBody, corner->physicsMesh);

    rendererDestroyMesh(&corner->gpuMesh);
    primitiveDestroy(&corner->mesh);

    SDL_memset(&corner->mesh, 0, sizeof(corner->mesh));

    SDL_free(corner);
}

bool voxelRebuildCorner(Corner *corner) {
    if (!corner)
        return false;

    /*
     * Padding must already have been updated by the
     * district/world layer before calling this function.
     */
    Mesh generated = {0};

    if (!voxelBuildMeshFromBlocks(corner->blocks, &generated, false))
        return false;

    // Replace the old CPU mesh.
    primitiveDestroy(&corner->mesh);
    corner->mesh = generated;

    // Replace the old GPU mesh.
    rendererDestroyMesh(&corner->gpuMesh);

    // Empty corners don't need GPU buffers.
    if (corner->mesh.indexCount > 0) {
        if (!rendererUploadMesh(
            &corner->gpuMesh,
            &corner->mesh
        )) {
            corner->dirty = true;
            return false;
        }
    }

    corner->dirty = false;

    return true;
}

bool voxelRebuildCornerCollision(Corner *corner, b3Pos worldPosition) {
    if (!corner)
        return false;

    // Remove the previous collision representation.
    physicsDestroyStaticMesh(
        corner->physicsBody,
        corner->physicsMesh
    );

    corner->physicsBody = b3_nullBodyId;
    corner->physicsMesh = NULL;

    // Empty corners don't need collision.
    if (corner->mesh.vertexCount == 0 ||
        corner->mesh.indexCount == 0) {
        corner->collisionDirty = false;
        return true;
    }

    if (corner->mesh.indexCount % 3 != 0)
        return false;

    // Box3D requires position-only vertices.
    b3Vec3 *vertices = SDL_malloc(
        (size_t)corner->mesh.vertexCount * sizeof(b3Vec3)
    );

    int32_t *indices = SDL_malloc(
        (size_t)corner->mesh.indexCount * sizeof(int32_t)
    );

    if (!vertices || !indices) {
        SDL_free(vertices);
        SDL_free(indices);
        return false;
    }

    // Extract positions from the existing visual mesh.
    for (uint32_t i = 0; i < corner->mesh.vertexCount; ++i) {
        const Vertex3D *source = &corner->mesh.vertices[i];

        vertices[i] = (b3Vec3) {
            source->x,
            source->y,
            source->z
        };
    }

    // Convert the indices to Box3D's signed index type.
    for (uint32_t i = 0; i < corner->mesh.indexCount; ++i) {
        uint32_t index = corner->mesh.indices[i];

        if (index >= corner->mesh.vertexCount ||
            index > INT32_MAX) {
            SDL_free(vertices);
            SDL_free(indices);
            return false;
        }

        indices[i] = (int32_t)index;
    }

    // Reverse triangle winding so collision faces point outward.
    for (uint32_t i = 0; i < corner->mesh.indexCount; i += 3) {
        int32_t temp = indices[i + 1];
        indices[i + 1] = indices[i + 2];
        indices[i + 2] = temp;
    }

    corner->physicsBody = physicsCreateStaticMesh(
        worldPosition,
        vertices,
        (int)corner->mesh.vertexCount,
        indices,
        (int)(corner->mesh.indexCount / 3),
        &corner->physicsMesh
    );

    SDL_free(vertices);
    SDL_free(indices);

    if (!b3Body_IsValid(corner->physicsBody)) {
        corner->physicsBody = b3_nullBodyId;
        corner->physicsMesh = NULL;
        corner->collisionDirty = true;
        return false;
    }

    corner->collisionDirty = false;

    return true;
}