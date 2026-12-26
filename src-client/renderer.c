#include "renderer.h"
#include "window.h"
#include "camera.h"
#include "debug.h"

bgfx_vertex_layout_t vertexLayout = BGFX_INVALID_HANDLE;
bgfx_program_handle_t basicProgram = BGFX_INVALID_HANDLE;
bgfx_uniform_handle_t textureSampler = BGFX_INVALID_HANDLE;
bgfx_uniform_handle_t meshParamsUniform = BGFX_INVALID_HANDLE;
bgfx_uniform_handle_t graphicsParamsUniform = BGFX_INVALID_HANDLE;
bgfx_uniform_handle_t portalClipPlaneUniform = BGFX_INVALID_HANDLE;

static float portalClipPlane[4] = {
    0.0f, 0.0f, 0.0f, 0.0f
};

static bool affineTextureMappingEnabled = false;
static bool uvPixelationEnabled = false;
static bool polygonJitterEnabled = false;

GPUTexture testTexture = {0};
static GPUMesh occlusionProxyMesh = {0};

/* Screen-space crack filling for vertex jitter */
static bgfx_program_handle_t fillProgram = BGFX_INVALID_HANDLE;
static bgfx_uniform_handle_t sceneColorSampler = BGFX_INVALID_HANDLE;
static bgfx_uniform_handle_t sceneDepthSampler = BGFX_INVALID_HANDLE;
static bgfx_uniform_handle_t fillParamsUniform = BGFX_INVALID_HANDLE;
static bgfx_vertex_buffer_handle_t fillTriangle = BGFX_INVALID_HANDLE;
static bgfx_frame_buffer_handle_t sceneBuffer = BGFX_INVALID_HANDLE;
static uint16_t sceneWidth = 0;
static uint16_t sceneHeight = 0;

static void geometryPatchInit(void)
{
    const char *dir = isVulkan ? "vulkan" : "gl";
    char vsPath[64], fsPath[64];
    SDL_snprintf(vsPath, sizeof(vsPath), "resources/shaders/%s/vs_postprocess.bin", dir);
    SDL_snprintf(fsPath, sizeof(fsPath), "resources/shaders/%s/fs_postprocess.bin", dir);

    bgfx_shader_handle_t vs = loadShader(vsPath);
    bgfx_shader_handle_t fs = loadShader(fsPath);

    if (vs.idx == UINT16_MAX || fs.idx == UINT16_MAX) {
        SDL_Log("Failed to load crack fill shaders.");
        return;
    }

    fillProgram = bgfx_create_program(vs, fs, true);
    sceneColorSampler = bgfx_create_uniform("s_sceneColor", BGFX_UNIFORM_TYPE_SAMPLER, 1);
    sceneDepthSampler = bgfx_create_uniform("s_sceneDepth", BGFX_UNIFORM_TYPE_SAMPLER, 1);
    fillParamsUniform = bgfx_create_uniform("u_fillParams", BGFX_UNIFORM_TYPE_VEC4, 1);

    /* One triangle that covers the whole screen */
    static const Vertex3D corners[3] = {
        { .x = -1.0f, .y = -1.0f },
        { .x =  3.0f, .y = -1.0f },
        { .x = -1.0f, .y =  3.0f }
    };

    fillTriangle = bgfx_create_vertex_buffer(
        bgfx_copy(corners, sizeof(corners)), &vertexLayout, BGFX_BUFFER_NONE);
}

static bool geometryPatchResize(uint16_t width, uint16_t height)
{
    if (sceneBuffer.idx != UINT16_MAX) {
        if (width == sceneWidth && height == sceneHeight)
            return true;
        bgfx_destroy_frame_buffer(sceneBuffer);
        sceneBuffer.idx = UINT16_MAX;
    }

    const uint64_t flags = BGFX_TEXTURE_RT |
        BGFX_SAMPLER_POINT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP;

    bgfx_texture_handle_t attachments[2];
    attachments[0] = bgfx_create_texture_2d(width, height, false, 1,
        BGFX_TEXTURE_FORMAT_RGBA8, flags, NULL, 0);
    bgfx_texture_format_t depthFormat =
        (bgfx_get_caps()->formats[BGFX_TEXTURE_FORMAT_D24S8] &
        BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER)
        ? BGFX_TEXTURE_FORMAT_D24S8
        : BGFX_TEXTURE_FORMAT_D32F;

    attachments[1] = bgfx_create_texture_2d(width, height, false, 1,
        depthFormat, flags, NULL, 0);

    sceneBuffer = bgfx_create_frame_buffer_from_handles(2, attachments, true);
    sceneWidth = width;
    sceneHeight = height;

    return sceneBuffer.idx != UINT16_MAX;
}

void rendererGeometryPatch(uint16_t width, uint16_t height)
{
    bgfx_frame_buffer_handle_t backbuffer = BGFX_INVALID_HANDLE;

    if (debugWireframeEnabled() || fillProgram.idx == UINT16_MAX ||
        width == 0 || height == 0 || !geometryPatchResize(width, height)) {
        bgfx_set_view_frame_buffer(GAME_VIEW, backbuffer);
        if (!geometryPatchResize(width, height)) SDL_Log("Crack fill skipped: program=%u buffer=%u", fillProgram.idx, sceneBuffer.idx);
        return;
    }

    bgfx_set_view_frame_buffer(GAME_VIEW, sceneBuffer);
    bgfx_set_view_rect(SCENE_FILL_VIEW, 0, 0, width, height, 0.0f, 1.0f);

    const float params[4] = { polygonJitterEnabled ? 1.0f : 0.0f };
    bgfx_set_uniform(fillParamsUniform, params, 1);

    bgfx_set_texture(0, sceneColorSampler, bgfx_get_texture(sceneBuffer, 0), UINT32_MAX);
    bgfx_set_texture(1, sceneDepthSampler, bgfx_get_texture(sceneBuffer, 1), UINT32_MAX);
    bgfx_set_vertex_buffer(0, fillTriangle, 0, 3);

    /* Writes depth too, so clouds and selection still depth test */
    bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A |
        BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_ALWAYS, 0);

    bgfx_submit(SCENE_FILL_VIEW, fillProgram, 0, BGFX_DISCARD_ALL);
}

static GPUTexture default_white_texture = {
    .handle = BGFX_INVALID_HANDLE,
    .width = 0,
    .height = 0
};

static bool create_default_texture()
{
    const uint8_t white_pixel[] = {
        255, 255, 255, 255
    };

    const bgfx_memory_t *memory = bgfx_copy(
        white_pixel,
        sizeof(white_pixel)
    );

    if (!memory)
    {
        SDL_Log("Failed to allocate default texture memory.");
        return false;
    }

    default_white_texture.handle = bgfx_create_texture_2d(
        1,
        1,
        false,
        1,
        BGFX_TEXTURE_FORMAT_RGBA8,
        BGFX_TEXTURE_NONE,
        memory,
        0
    );

    if (default_white_texture.handle.idx == (uint16_t)BGFX_INVALID_HANDLE)
    {
        SDL_Log("Failed to create default white texture.");
        return false;
    }

    default_white_texture.width = 1;
    default_white_texture.height = 1;

    SDL_Log("Created default white texture.");

    return true;
}

static bool rendererMeshIsValid(const GPUMesh *mesh)
{
    if (!mesh || mesh->indexCount == 0 || mesh->vertexCount == 0)
        return false;

    if (mesh->terrainPooled) {
        return
            mesh->dynamicVertexBuffer.idx != UINT16_MAX &&
            mesh->dynamicIndexBuffer.idx != UINT16_MAX;
    }

    return
        mesh->vertexBuffer.idx != UINT16_MAX &&
        mesh->indexBuffer.idx != UINT16_MAX;
}

static void rendererBindMeshBuffers(const GPUMesh *mesh)
{
    if (mesh->terrainPooled) {
        bgfx_set_dynamic_vertex_buffer(
            0,
            mesh->dynamicVertexBuffer,
            mesh->vertexStart,
            mesh->vertexCount
        );

        bgfx_set_dynamic_index_buffer(
            mesh->dynamicIndexBuffer,
            mesh->indexStart,
            mesh->indexCount
        );
    }
    else {
        bgfx_set_vertex_buffer(
            0,
            mesh->vertexBuffer,
            mesh->vertexStart,
            mesh->vertexCount
        );

        bgfx_set_index_buffer(
            mesh->indexBuffer,
            mesh->indexStart,
            mesh->indexCount
        );
    }
}

#define TERRAIN_GPU_CHUNK_VERTEX_CAPACITY 262144u
#define TERRAIN_GPU_CHUNK_INDEX_CAPACITY 786432u
#define TERRAIN_GPU_MAX_CHUNKS 512u

typedef struct
{
    uint32_t start;
    uint32_t count;
} TerrainGpuRange;

typedef struct
{
    bgfx_dynamic_vertex_buffer_handle_t vertexBuffer;
    bgfx_dynamic_index_buffer_handle_t indexBuffer;

    uint32_t vertexCapacity;
    uint32_t indexCapacity;

    TerrainGpuRange *freeVertices;
    TerrainGpuRange *freeIndices;

    size_t freeVertexCount;
    size_t freeIndexCount;

    size_t freeVertexCapacity;
    size_t freeIndexCapacity;
} TerrainGpuChunk;

static TerrainGpuChunk terrainGpuChunks[TERRAIN_GPU_MAX_CHUNKS];
static uint16_t terrainGpuChunkCount = 0;

static uint32_t terrainGpuNextPowerOfTwo(uint32_t value)
{
    if (value <= 1)
        return 1;

    --value;

    value |= value >> 1;
    value |= value >> 2;
    value |= value >> 4;
    value |= value >> 8;
    value |= value >> 16;

    if (value == UINT32_MAX)
        return 0;

    return value + 1;
}

static bool terrainGpuRangeAllocate(
    TerrainGpuRange *ranges,
    size_t *rangeCount,
    uint32_t requested,
    uint32_t *outStart
) {
    if (!ranges || !rangeCount || !outStart || requested == 0)
        return false;

    for (size_t i = 0; i < *rangeCount; ++i) {
        TerrainGpuRange *range = &ranges[i];

        if (range->count < requested)
            continue;

        *outStart = range->start;

        range->start += requested;
        range->count -= requested;

        if (range->count == 0) {
            SDL_memmove(
                &ranges[i],
                &ranges[i + 1],
                (*rangeCount - i - 1) * sizeof(*ranges)
            );

            --(*rangeCount);
        }

        return true;
    }

    return false;
}

static bool terrainGpuRangeReserve(
    TerrainGpuRange **ranges,
    size_t *capacity,
    size_t required
) {
    if (*capacity >= required)
        return true;

    size_t newCapacity = *capacity ? *capacity * 2 : 8;

    while (newCapacity < required) {
        if (newCapacity > SIZE_MAX / 2)
            return false;

        newCapacity *= 2;
    }

    if (newCapacity > SIZE_MAX / sizeof(TerrainGpuRange))
        return false;

    TerrainGpuRange *newRanges = SDL_realloc(
        *ranges,
        newCapacity * sizeof(TerrainGpuRange)
    );

    if (!newRanges)
        return false;

    *ranges = newRanges;
    *capacity = newCapacity;

    return true;
}

static void terrainGpuRangeFree(
    TerrainGpuRange **ranges,
    size_t *rangeCount,
    size_t *rangeCapacity,
    uint32_t start,
    uint32_t count
) {
    if (!ranges || !rangeCount || !rangeCapacity || count == 0)
        return;

    if (!terrainGpuRangeReserve(
        ranges,
        rangeCapacity,
        *rangeCount + 1
    )) {
        SDL_Log("Terrain GPU allocator: failed to grow free-range list.");
        return;
    }

    size_t insertAt = 0;

    while (
        insertAt < *rangeCount &&
        (*ranges)[insertAt].start < start
    ) {
        ++insertAt;
    }

    SDL_memmove(
        &(*ranges)[insertAt + 1],
        &(*ranges)[insertAt],
        (*rangeCount - insertAt) * sizeof(TerrainGpuRange)
    );

    (*ranges)[insertAt] = (TerrainGpuRange) {
        .start = start,
        .count = count
    };

    ++(*rangeCount);

    /*
     * Coalesce adjacent ranges. The list remains sorted by start.
     */
    size_t write = 0;

    for (size_t read = 0; read < *rangeCount; ++read) {
        TerrainGpuRange current = (*ranges)[read];

        if (write > 0) {
            TerrainGpuRange *previous = &(*ranges)[write - 1];

            if (
                previous->start + previous->count ==
                current.start
            ) {
                previous->count += current.count;
                continue;
            }
        }

        (*ranges)[write++] = current;
    }

    *rangeCount = write;
}

static bool terrainGpuCreateChunk(
    uint32_t minimumVertices,
    uint32_t minimumIndices,
    uint16_t *outChunk
) {
    if (
        terrainGpuChunkCount >= TERRAIN_GPU_MAX_CHUNKS ||
        !outChunk
    ) {
        SDL_Log(
            "Terrain GPU allocator: maximum chunk count reached (%u).",
            TERRAIN_GPU_MAX_CHUNKS
        );

        return false;
    }

    uint32_t vertexCapacity =
        TERRAIN_GPU_CHUNK_VERTEX_CAPACITY;

    uint32_t indexCapacity =
        TERRAIN_GPU_CHUNK_INDEX_CAPACITY;

    if (minimumVertices > vertexCapacity) {
        vertexCapacity = terrainGpuNextPowerOfTwo(minimumVertices);

        if (!vertexCapacity)
            return false;
    }

    if (minimumIndices > indexCapacity) {
        indexCapacity = terrainGpuNextPowerOfTwo(minimumIndices);

        if (!indexCapacity)
            return false;
    }

    TerrainGpuChunk chunk = {0};

    chunk.vertexBuffer.idx = UINT16_MAX;
    chunk.indexBuffer.idx = UINT16_MAX;

    chunk.vertexCapacity = vertexCapacity;
    chunk.indexCapacity = indexCapacity;

    chunk.freeVertexCapacity = 8;
    chunk.freeIndexCapacity = 8;

    chunk.freeVertices = SDL_calloc(
        chunk.freeVertexCapacity,
        sizeof(TerrainGpuRange)
    );

    chunk.freeIndices = SDL_calloc(
        chunk.freeIndexCapacity,
        sizeof(TerrainGpuRange)
    );

    if (!chunk.freeVertices || !chunk.freeIndices)
        goto fail;

    chunk.vertexBuffer = bgfx_create_dynamic_vertex_buffer(
        vertexCapacity,
        &vertexLayout,
        BGFX_BUFFER_NONE
    );

    if (chunk.vertexBuffer.idx == UINT16_MAX)
        goto fail;

    chunk.indexBuffer = bgfx_create_dynamic_index_buffer(
        indexCapacity,
        BGFX_BUFFER_INDEX32
    );

    if (chunk.indexBuffer.idx == UINT16_MAX)
        goto fail;

    chunk.freeVertices[0] = (TerrainGpuRange) {
        .start = 0,
        .count = vertexCapacity
    };

    chunk.freeIndices[0] = (TerrainGpuRange) {
        .start = 0,
        .count = indexCapacity
    };

    chunk.freeVertexCount = 1;
    chunk.freeIndexCount = 1;

    const uint16_t index = terrainGpuChunkCount++;

    terrainGpuChunks[index] = chunk;
    *outChunk = index;

    SDL_Log(
        "Terrain GPU allocator: created chunk %u "
        "(%u vertices, %u indices).",
        index,
        vertexCapacity,
        indexCapacity
    );

    return true;

fail:
    if (chunk.vertexBuffer.idx != UINT16_MAX)
        bgfx_destroy_dynamic_vertex_buffer(chunk.vertexBuffer);

    if (chunk.indexBuffer.idx != UINT16_MAX)
        bgfx_destroy_dynamic_index_buffer(chunk.indexBuffer);

    SDL_free(chunk.freeVertices);
    SDL_free(chunk.freeIndices);

    SDL_Log("Terrain GPU allocator: failed to create chunk.");

    return false;
}

static bool terrainGpuAllocate(
    uint32_t vertexCount,
    uint32_t indexCount,
    uint16_t *outChunk,
    uint32_t *outVertexStart,
    uint32_t *outIndexStart
) {
    if (
        vertexCount == 0 ||
        indexCount == 0 ||
        !outChunk ||
        !outVertexStart ||
        !outIndexStart
    ) {
        return false;
    }

    for (uint16_t i = 0; i < terrainGpuChunkCount; ++i) {
        TerrainGpuChunk *chunk = &terrainGpuChunks[i];

        if (
            chunk->vertexCapacity < vertexCount ||
            chunk->indexCapacity < indexCount
        ) {
            continue;
        }

        uint32_t vertexStart;
        uint32_t indexStart;

        if (!terrainGpuRangeAllocate(
            chunk->freeVertices,
            &chunk->freeVertexCount,
            vertexCount,
            &vertexStart
        )) {
            continue;
        }

        if (!terrainGpuRangeAllocate(
            chunk->freeIndices,
            &chunk->freeIndexCount,
            indexCount,
            &indexStart
        )) {
            terrainGpuRangeFree(
                &chunk->freeVertices,
                &chunk->freeVertexCount,
                &chunk->freeVertexCapacity,
                vertexStart,
                vertexCount
            );

            continue;
        }

        *outChunk = i;
        *outVertexStart = vertexStart;
        *outIndexStart = indexStart;

        return true;
    }

    /*
     * No existing chunk has enough contiguous space.
     * Create another chunk sized for this mesh.
     */
    uint16_t newChunkIndex;

    if (!terrainGpuCreateChunk(
        vertexCount,
        indexCount,
        &newChunkIndex
    )) {
        return false;
    }

    TerrainGpuChunk *chunk = &terrainGpuChunks[newChunkIndex];

    uint32_t vertexStart;
    uint32_t indexStart;

    if (!terrainGpuRangeAllocate(
        chunk->freeVertices,
        &chunk->freeVertexCount,
        vertexCount,
        &vertexStart
    )) {
        return false;
    }

    if (!terrainGpuRangeAllocate(
        chunk->freeIndices,
        &chunk->freeIndexCount,
        indexCount,
        &indexStart
    )) {
        terrainGpuRangeFree(
            &chunk->freeVertices,
            &chunk->freeVertexCount,
            &chunk->freeVertexCapacity,
            vertexStart,
            vertexCount
        );

        return false;
    }

    *outChunk = newChunkIndex;
    *outVertexStart = vertexStart;
    *outIndexStart = indexStart;

    return true;
}

static void terrainGpuReleaseAllocation(GPUMesh *gpu)
{
    if (!gpu || !gpu->terrainPooled)
        return;

    if (gpu->poolChunk < terrainGpuChunkCount) {
        TerrainGpuChunk *chunk =
            &terrainGpuChunks[gpu->poolChunk];

        terrainGpuRangeFree(
            &chunk->freeVertices,
            &chunk->freeVertexCount,
            &chunk->freeVertexCapacity,
            gpu->vertexStart,
            gpu->vertexCapacity
        );

        terrainGpuRangeFree(
            &chunk->freeIndices,
            &chunk->freeIndexCount,
            &chunk->freeIndexCapacity,
            gpu->indexStart,
            gpu->indexCapacity
        );
    }

    gpu->terrainPooled = false;
    gpu->poolChunk = UINT16_MAX;
}

static void terrainGpuPoolShutdown(void)
{
    for (uint16_t i = 0; i < terrainGpuChunkCount; ++i) {
        TerrainGpuChunk *chunk = &terrainGpuChunks[i];

        if (chunk->vertexBuffer.idx != UINT16_MAX)
            bgfx_destroy_dynamic_vertex_buffer(chunk->vertexBuffer);

        if (chunk->indexBuffer.idx != UINT16_MAX)
            bgfx_destroy_dynamic_index_buffer(chunk->indexBuffer);

        SDL_free(chunk->freeVertices);
        SDL_free(chunk->freeIndices);

        SDL_memset(chunk, 0, sizeof(*chunk));
    }

    terrainGpuChunkCount = 0;
}

bgfx_shader_handle_t loadShader(const char *path) {
    FILE *file = fopen(path, "rb");

    if (!file) {
        SDL_Log("Could not open shader: %s", path);
        return (bgfx_shader_handle_t)BGFX_INVALID_HANDLE;
    }

    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    rewind(file);

    if (size <= 0) {
        fclose(file);
        return (bgfx_shader_handle_t)BGFX_INVALID_HANDLE;
    }

    void *data = SDL_malloc((size_t)size);

    if (!data) {
        fclose(file);
        return (bgfx_shader_handle_t)BGFX_INVALID_HANDLE;
    }

    size_t bytes_read = fread(data, 1, (size_t)size, file);
    fclose(file);

    if (bytes_read != (size_t)size) {
        SDL_free(data);
        return (bgfx_shader_handle_t)BGFX_INVALID_HANDLE;
    }

    const bgfx_memory_t *memory = bgfx_copy(data, (uint32_t)size);

    SDL_free(data);

    if (!memory)
        return (bgfx_shader_handle_t)BGFX_INVALID_HANDLE;

    return bgfx_create_shader(memory);
}

void rendererInit() {

    SDL_Log("Initialising 3D renderer...");

    bgfx_shader_handle_t vertex_shader = isVulkan ? loadShader("resources/shaders/vulkan/vs_3d.bin") : loadShader("resources/shaders/gl/vs_3d.bin");

    if (vertex_shader.idx == (uint16_t)BGFX_INVALID_HANDLE)
        return;

    bgfx_shader_handle_t fragment_shader = isVulkan ? loadShader("resources/shaders/vulkan/fs_3d.bin") : loadShader("resources/shaders/gl/fs_3d.bin");

    if (fragment_shader.idx == (uint16_t)BGFX_INVALID_HANDLE) {
        bgfx_destroy_shader(vertex_shader);
        return;
    }

    basicProgram = bgfx_create_program(
        vertex_shader,
        fragment_shader,
        true
    );

    if (basicProgram.idx == (uint16_t)BGFX_INVALID_HANDLE)
        return;

    textureSampler = bgfx_create_uniform(
        "s_texColor",
        BGFX_UNIFORM_TYPE_SAMPLER,
        1
    );

    if (textureSampler.idx == (uint16_t)BGFX_INVALID_HANDLE)
        return;

    meshParamsUniform = bgfx_create_uniform(
        "u_meshParams",
        BGFX_UNIFORM_TYPE_VEC4,
        1
    );

    if (meshParamsUniform.idx == (uint16_t)BGFX_INVALID_HANDLE)
        return;

    graphicsParamsUniform = bgfx_create_uniform(
        "u_graphicsParams",
        BGFX_UNIFORM_TYPE_VEC4,
        1
    );

    if (graphicsParamsUniform.idx == (uint16_t)BGFX_INVALID_HANDLE)
        return;

    portalClipPlaneUniform = bgfx_create_uniform(
        "u_portalClipPlane",
        BGFX_UNIFORM_TYPE_VEC4,
        1
    );

    if (portalClipPlaneUniform.idx == (uint16_t)BGFX_INVALID_HANDLE)
        return;

    bgfx_vertex_layout_begin(
    &vertexLayout,
    bgfx_get_renderer_type()
    );

    bgfx_vertex_layout_add(
        &vertexLayout,
        BGFX_ATTRIB_POSITION,
        3,
        BGFX_ATTRIB_TYPE_FLOAT,
        false,
        false
    );

    bgfx_vertex_layout_add(
        &vertexLayout,
        BGFX_ATTRIB_NORMAL,
        3,
        BGFX_ATTRIB_TYPE_FLOAT,
        false,
        false
    );

    bgfx_vertex_layout_add(
        &vertexLayout,
        BGFX_ATTRIB_TEXCOORD0,
        2,
        BGFX_ATTRIB_TYPE_FLOAT,
        false,
        false
    );

    bgfx_vertex_layout_add(
        &vertexLayout,
        BGFX_ATTRIB_TEXCOORD1,
        4,
        BGFX_ATTRIB_TYPE_FLOAT,
        false,
        false
    );

    bgfx_vertex_layout_add(
        &vertexLayout,
        BGFX_ATTRIB_COLOR0,
        4,
        BGFX_ATTRIB_TYPE_FLOAT,
        false,
        false
    );

    bgfx_vertex_layout_add(
        &vertexLayout,
        BGFX_ATTRIB_TEXCOORD2,
        1,
        BGFX_ATTRIB_TYPE_FLOAT,
        false,
        false
    );

    bgfx_vertex_layout_end(&vertexLayout);

    vec4 proxyColor = {1.0f, 1.0f, 1.0f, 1.0f};

    Mesh proxy = primitiveCube(1.0f, proxyColor);

    if (
        proxy.vertices &&
        proxy.indices &&
        rendererUploadMesh(&occlusionProxyMesh, &proxy)
    ) {
        SDL_Log("Occlusion proxy mesh initialized.");
    }
    else {
        SDL_Log("Failed to initialize occlusion proxy mesh.");
    }

    primitiveDestroy(&proxy);

    geometryPatchInit();

    create_default_texture();
}

void transformMesh(mat4 out, vec3 position, vec3 rotation, vec3 scale) {
    glm_mat4_identity(out);

    // Move the object.
    glm_translate(out, position);

    // Rotate around each axis (radians).
    glm_rotate_x(out, rotation[0], out);
    glm_rotate_y(out, rotation[1], out);
    glm_rotate_z(out, rotation[2], out);

    // Apply scale.
    glm_scale(out, scale);
}

void rendererSetAffineTextureMapping(bool enabled) {
    affineTextureMappingEnabled = enabled;
}

void rendererSetUVPixelation(bool enabled) {
    uvPixelationEnabled = enabled;
}

void rendererSetPolygonJitter(bool enabled)
{
    polygonJitterEnabled = enabled;
}

bool rendererUploadMesh(GPUMesh* gpu, const Mesh* mesh) {
    
    if (!gpu || !mesh ||
        !mesh->vertices || !mesh->indices ||
        mesh->vertexCount == 0 || mesh->indexCount == 0)
        return false;

    memset(gpu, 0, sizeof(*gpu));

    const bgfx_memory_t* vertex_memory = bgfx_copy(
        mesh->vertices,
        mesh->vertexCount * sizeof(Vertex3D)
    );

    gpu->vertexBuffer = bgfx_create_vertex_buffer(
        vertex_memory,
        &vertexLayout,
        BGFX_BUFFER_NONE
    );

    const bgfx_memory_t* index_memory = bgfx_copy(
        mesh->indices,
        mesh->indexCount * sizeof(uint32_t)
    );

    gpu->indexBuffer = bgfx_create_index_buffer(
        index_memory,
        BGFX_BUFFER_INDEX32
    );

    if (gpu->vertexBuffer.idx == UINT16_MAX ||
        gpu->indexBuffer.idx == UINT16_MAX)
    {
        rendererDestroyMesh(gpu);
        return false;
    }

    gpu->indexCount = mesh->indexCount;

    gpu->vertexCount = mesh->vertexCount;
    gpu->vertexCapacity = mesh->vertexCount;
    gpu->indexCapacity = mesh->indexCount;
    gpu->vertexStart = 0;
    gpu->indexStart = 0;
    gpu->poolChunk = UINT16_MAX;
    gpu->terrainPooled = false;

    return true;
}

void rendererDestroyMesh(GPUMesh *gpu) {
    if (!gpu)
        return;

    if (gpu->terrainPooled) {
        terrainGpuReleaseAllocation(gpu);
    }
    else {
        if (gpu->vertexBuffer.idx != UINT16_MAX)
            bgfx_destroy_vertex_buffer(gpu->vertexBuffer);

        if (gpu->indexBuffer.idx != UINT16_MAX)
            bgfx_destroy_index_buffer(gpu->indexBuffer);
    }

    SDL_memset(gpu, 0, sizeof(*gpu));

    gpu->vertexBuffer.idx = UINT16_MAX;
    gpu->indexBuffer.idx = UINT16_MAX;

    gpu->dynamicVertexBuffer.idx = UINT16_MAX;
    gpu->dynamicIndexBuffer.idx = UINT16_MAX;

    gpu->poolChunk = UINT16_MAX;
}

void rendererDrawMesh(const GPUMesh* mesh, bgfx_program_handle_t program, bgfx_view_id_t view, const mat4 transform, const GPUTexture *texture) {
    if (!mesh || !transform)
        return;

    if (!rendererMeshIsValid(mesh))
        return;

    bgfx_set_transform(transform, 1);

    rendererBindMeshBuffers(mesh);

    bgfx_set_state(
        BGFX_STATE_WRITE_RGB |
        BGFX_STATE_WRITE_A |
        BGFX_STATE_WRITE_Z |
        BGFX_STATE_DEPTH_TEST_LESS |
        BGFX_STATE_CULL_CCW |
        BGFX_STATE_MSAA |
        BGFX_STATE_LINEAA,
        0x000000ff
    );

    if (texture && texture->handle.idx != (uint16_t)BGFX_INVALID_HANDLE) {
        bgfx_set_texture(
            0,
            textureSampler,
            texture->handle,
            UINT32_MAX
        );
    } else {
        bgfx_set_texture(
            0,
            textureSampler,
            default_white_texture.handle,
            UINT32_MAX
        );
    }

    const float meshParams[4] = {
        1.0f, 0.0f, 0.0f, 0.0f
    };

    bgfx_set_uniform(meshParamsUniform, meshParams, 1);

    const float graphicsParams[4] = {
        uvPixelationEnabled ? 1.0f : 0.0f,
        affineTextureMappingEnabled ? 1.0f : 0.0f,
        polygonJitterEnabled ? 1.0f : 0.0f,
        0.0f
    };

    bgfx_set_uniform(graphicsParamsUniform, graphicsParams, 1);

    bgfx_set_uniform(portalClipPlaneUniform, portalClipPlane, 1);

    bgfx_submit(view, program, 0, BGFX_DISCARD_ALL);
}

bool rendererDrawOcclusionProxy(bgfx_view_id_t view, bgfx_occlusion_query_handle_t query, const mat4 transform) {    if (
        query.idx == UINT16_MAX ||
        !transform ||
        !rendererMeshIsValid(&occlusionProxyMesh)
    ) {
        return false;
    }

    bgfx_set_transform(transform, 1);

    rendererBindMeshBuffers(&occlusionProxyMesh);

    /*
     * Depth test only:
     * - No color writes.
     * - No depth writes.
     * - No face culling, to keep the proxy conservative.
     */
    bgfx_set_state(
        BGFX_STATE_DEPTH_TEST_LESS |
        BGFX_STATE_MSAA,
        0
    );

    bgfx_set_texture(
        0,
        textureSampler,
        default_white_texture.handle,
        UINT32_MAX
    );

    const float meshParams[4] = {
        1.0f, 0.0f, 0.0f, 0.0f
    };

    const float graphicsParams[4] = {
        0.0f, 0.0f, 0.0f, 0.0f
    };

    const float noClipPlane[4] = {
        0.0f, 0.0f, 0.0f, 0.0f
    };

    bgfx_set_uniform(meshParamsUniform, meshParams, 1);
    bgfx_set_uniform(graphicsParamsUniform, graphicsParams, 1);
    bgfx_set_uniform(portalClipPlaneUniform, noClipPlane, 1);

    bgfx_submit_occlusion_query(
        view,
        basicProgram,
        query,
        0,
        BGFX_DISCARD_ALL
    );

    return true;
}

void rendererDrawMeshNoEffects(const GPUMesh* mesh, bgfx_program_handle_t program, bgfx_view_id_t view, const mat4 transform, const GPUTexture *texture) {
    if (!mesh || !transform)
        return;

    if (!rendererMeshIsValid(mesh))
        return;

    bgfx_set_transform(transform, 1);

    rendererBindMeshBuffers(mesh);

    bgfx_set_state(
        BGFX_STATE_WRITE_RGB |
        BGFX_STATE_WRITE_A |
        BGFX_STATE_WRITE_Z |
        BGFX_STATE_DEPTH_TEST_LESS |
        BGFX_STATE_CULL_CCW |
        BGFX_STATE_MSAA |
        BGFX_STATE_LINEAA,
        0x000000ff
    );

    if (texture && texture->handle.idx != (uint16_t)BGFX_INVALID_HANDLE) {
        bgfx_set_texture(
            0,
            textureSampler,
            texture->handle,
            UINT32_MAX
        );
    } else {
        bgfx_set_texture(
            0,
            textureSampler,
            default_white_texture.handle,
            UINT32_MAX
        );
    }

    const float meshParams[4] = {
        1.0f, 0.0f, 0.0f, 0.0f
    };

    bgfx_set_uniform(meshParamsUniform, meshParams, 1);

    const float graphicsParams[4] = {
        0.0f,
        0.0f,
        0.0f,
        0.0f
    };

    bgfx_set_uniform(graphicsParamsUniform, graphicsParams, 1);

    bgfx_set_uniform(portalClipPlaneUniform, portalClipPlane, 1);

    bgfx_submit(view, program, 0, BGFX_DISCARD_ALL);
}

void rendererDrawMeshTranslucent(
    const GPUMesh *mesh,
    bgfx_program_handle_t program,
    bgfx_view_id_t view,
    const mat4 transform,
    const GPUTexture *texture
) {
    rendererDrawMeshTranslucentAlpha(
        mesh,
        program,
        view,
        transform,
        texture,
        1.0f
    );
}

void rendererDrawMeshTranslucentAlpha(
    const GPUMesh *mesh,
    bgfx_program_handle_t program,
    bgfx_view_id_t view,
    const mat4 transform,
    const GPUTexture *texture,
    float alpha
) {
    if (!mesh || !transform)
        return;

    if (!rendererMeshIsValid(mesh))
        return;

    alpha = fmaxf(0.0f, fminf(1.0f, alpha));

    bgfx_set_transform(transform, 1);

    rendererBindMeshBuffers(mesh);

    bgfx_set_state(
        BGFX_STATE_WRITE_RGB |
        BGFX_STATE_WRITE_A |
        BGFX_STATE_DEPTH_TEST_LESS |
        BGFX_STATE_BLEND_ALPHA |
        BGFX_STATE_CULL_CCW |
        BGFX_STATE_MSAA |
        BGFX_STATE_LINEAA,
        0x000000ff
    );

    if (
        texture &&
        texture->handle.idx != (uint16_t)BGFX_INVALID_HANDLE
    ) {
        bgfx_set_texture(
            0,
            textureSampler,
            texture->handle,
            UINT32_MAX
        );
    }
    else {
        bgfx_set_texture(
            0,
            textureSampler,
            default_white_texture.handle,
            UINT32_MAX
        );
    }

    const float meshParams[4] = {
        alpha, 0.0f, 0.0f, 0.0f
    };

    bgfx_set_uniform(meshParamsUniform, meshParams, 1);

    const float graphicsParams[4] = {
        uvPixelationEnabled ? 1.0f : 0.0f,
        affineTextureMappingEnabled ? 1.0f : 0.0f,
        polygonJitterEnabled ? 1.0f : 0.0f,
        0.0f
    };

    bgfx_set_uniform(graphicsParamsUniform, graphicsParams, 1);

    bgfx_set_uniform(portalClipPlaneUniform, portalClipPlane, 1);

    bgfx_submit(view, program, 0, BGFX_DISCARD_ALL);
}

bool rendererLoadTexture(GPUTexture *texture, const char *path)
{
    if (!texture || !path)
        return false;

    texture->handle.idx = (uint16_t)BGFX_INVALID_HANDLE;
    texture->width = 0;
    texture->height = 0;

    SDL_Surface *loaded = IMG_Load(path);

    if (!loaded) {
        SDL_Log("IMG_Load failed: %s", SDL_GetError());
        return false;
    }

    SDL_Surface *rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32);

    SDL_DestroySurface(loaded);

    if (!rgba) {
        SDL_Log("SDL_ConvertSurface failed: %s\n", SDL_GetError());
        return false;
    }

    if (rgba->w <= 0 || rgba->h <= 0 ||
        rgba->w > UINT16_MAX || rgba->h > UINT16_MAX) {
        SDL_DestroySurface(rgba);
        return false;
    }

    size_t row_size = (size_t)rgba->w * 4;
    size_t image_size = row_size * (size_t)rgba->h;

    uint8_t *pixels = SDL_malloc(image_size);

    if (!pixels) {
        SDL_DestroySurface(rgba);
        return false;
    }

    if (SDL_MUSTLOCK(rgba) && !SDL_LockSurface(rgba)) {
        SDL_free(pixels);
        SDL_DestroySurface(rgba);
        return false;
    }

    // Copy row-by-row because SDL surfaces can have padded rows.
    for (int y = 0; y < rgba->h; ++y) {
        memcpy(
            pixels + (size_t)y * row_size,
            (const uint8_t *)rgba->pixels + (size_t)y * rgba->pitch,
            row_size
        );
    }

    if (SDL_MUSTLOCK(rgba))
        SDL_UnlockSurface(rgba);

    const bgfx_memory_t *memory = bgfx_copy(
        pixels,
        (uint32_t)image_size
    );

    SDL_free(pixels);

    if (!memory) {
        SDL_DestroySurface(rgba);
        return false;
    }

    texture->handle = bgfx_create_texture_2d(
        (uint16_t)rgba->w,
        (uint16_t)rgba->h,
        false,
        1,
        BGFX_TEXTURE_FORMAT_RGBA8,
        BGFX_TEXTURE_NONE,
        memory,
        0
    );

    texture->width = (uint16_t)rgba->w;
    texture->height = (uint16_t)rgba->h;

    SDL_DestroySurface(rgba);

    if (texture->handle.idx == (uint16_t)BGFX_INVALID_HANDLE) {
        texture->width = 0;
        texture->height = 0;
        return false;
    }

    return true;
}

void rendererDestroyTexture(GPUTexture *texture) {
    if (!texture) return;

    if (texture->handle.idx != (uint16_t)BGFX_INVALID_HANDLE) {
        bgfx_destroy_texture(texture->handle);
        texture->handle.idx = (uint16_t)BGFX_INVALID_HANDLE;
    }

    texture->width = 0;
    texture->height = 0;
}

void rendererShutdown() {
    SDL_Log("Shutting down 3D renderer...");

    rendererDestroyMesh(&occlusionProxyMesh);

    if (fillProgram.idx != UINT16_MAX) {
        bgfx_destroy_program(fillProgram);
        bgfx_destroy_uniform(sceneColorSampler);
        bgfx_destroy_uniform(sceneDepthSampler);
        bgfx_destroy_uniform(fillParamsUniform);
        bgfx_destroy_vertex_buffer(fillTriangle);
    }

    if (sceneBuffer.idx != UINT16_MAX)
        bgfx_destroy_frame_buffer(sceneBuffer);

    // Shader program (also destroys shaders created with destroyShaders=true)
    if (basicProgram.idx != (uint16_t)BGFX_INVALID_HANDLE) {
        bgfx_destroy_program(basicProgram);
        basicProgram.idx = (uint16_t)BGFX_INVALID_HANDLE;
    }

    // Sampler uniform
    if (textureSampler.idx != (uint16_t)BGFX_INVALID_HANDLE) {
        bgfx_destroy_uniform(textureSampler);
        textureSampler.idx = (uint16_t)BGFX_INVALID_HANDLE;
    }

    if (meshParamsUniform.idx != (uint16_t)BGFX_INVALID_HANDLE) {
        bgfx_destroy_uniform(meshParamsUniform);
        meshParamsUniform.idx = (uint16_t)BGFX_INVALID_HANDLE;
    }

    if (graphicsParamsUniform.idx != (uint16_t)BGFX_INVALID_HANDLE) {
        bgfx_destroy_uniform(graphicsParamsUniform);
        graphicsParamsUniform.idx = (uint16_t)BGFX_INVALID_HANDLE;
    }

    if (portalClipPlaneUniform.idx != (uint16_t)BGFX_INVALID_HANDLE) {
        bgfx_destroy_uniform(portalClipPlaneUniform);
        portalClipPlaneUniform.idx = (uint16_t)BGFX_INVALID_HANDLE;
    }

    // Default white texture
    if (default_white_texture.handle.idx != (uint16_t)BGFX_INVALID_HANDLE) {
        bgfx_destroy_texture(default_white_texture.handle);
        default_white_texture.handle.idx = (uint16_t)BGFX_INVALID_HANDLE;
        default_white_texture.width = 0;
        default_white_texture.height = 0;
    }

    terrainGpuPoolShutdown();

    SDL_Log("3D renderer shut down.");
}

bool rendererCreateTextureRGBA(
    GPUTexture *texture,
    const uint8_t *pixels,
    uint16_t width,
    uint16_t height
) {
    if (!texture || !pixels || width == 0 || height == 0)
        return false;

    texture->handle.idx = (uint16_t)BGFX_INVALID_HANDLE;
    texture->width = 0;
    texture->height = 0;

    const uint64_t imageSize =
        (uint64_t)width * (uint64_t)height * 4u;

    if (imageSize > UINT32_MAX)
        return false;

    const bgfx_memory_t *memory = bgfx_copy(
        pixels,
        (uint32_t)imageSize
    );

    if (!memory) {
        SDL_Log("Failed to allocate BGFX atlas memory.");
        return false;
    }

    bgfx_texture_handle_t handle = bgfx_create_texture_2d(
        width,
        height,
        false,
        1,
        BGFX_TEXTURE_FORMAT_RGBA8,
        BGFX_TEXTURE_NONE,
        memory,
        0
    );

    if (handle.idx == (uint16_t)BGFX_INVALID_HANDLE) {
        SDL_Log("Failed to create BGFX RGBA texture.");
        return false;
    }

    texture->handle = handle;
    texture->width = width;
    texture->height = height;

    return true;
}


bool rendererCreateRenderTarget(
    GPURenderTarget *target,
    uint16_t width,
    uint16_t height
) {
    if (!target || width == 0 || height == 0)
        return false;

    memset(target, 0, sizeof(*target));

    target->frameBuffer.idx = (uint16_t)BGFX_INVALID_HANDLE;
    target->texture.handle.idx = (uint16_t)BGFX_INVALID_HANDLE;

    const bgfx_caps_t *caps = bgfx_get_caps();

    if (!caps)
        return false;

    // Choose a supported depth format.
    bgfx_texture_format_t depthFormat;

    if (caps->formats[BGFX_TEXTURE_FORMAT_D24S8] &
        BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER) {
        depthFormat = BGFX_TEXTURE_FORMAT_D24S8;
    }
    else if (caps->formats[BGFX_TEXTURE_FORMAT_D24] &
             BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER) {
        depthFormat = BGFX_TEXTURE_FORMAT_D24;
    }
    else if (caps->formats[BGFX_TEXTURE_FORMAT_D16] &
             BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER) {
        depthFormat = BGFX_TEXTURE_FORMAT_D16;
    }
    else {
        SDL_Log("No supported depth format for portal render target.");
        return false;
    }

    bgfx_texture_handle_t color = bgfx_create_texture_2d(
        width,
        height,
        false,
        1,
        BGFX_TEXTURE_FORMAT_RGBA8,
        BGFX_TEXTURE_RT |
        BGFX_SAMPLER_U_CLAMP |
        BGFX_SAMPLER_V_CLAMP,
        NULL,
        0
    );

    if (color.idx == (uint16_t)BGFX_INVALID_HANDLE)
        return false;

    bgfx_texture_handle_t depth = bgfx_create_texture_2d(
        width,
        height,
        false,
        1,
        depthFormat,
        BGFX_TEXTURE_RT,
        NULL,
        0
    );

    if (depth.idx == (uint16_t)BGFX_INVALID_HANDLE) {
        bgfx_destroy_texture(color);
        return false;
    }

    bgfx_texture_handle_t attachments[2] = {
        color,
        depth
    };

    target->frameBuffer = bgfx_create_frame_buffer_from_handles(
        2,
        attachments,
        true
    );

    if (target->frameBuffer.idx == (uint16_t)BGFX_INVALID_HANDLE) {
        bgfx_destroy_texture(color);
        bgfx_destroy_texture(depth);

        SDL_Log("Failed to create portal framebuffer (%ux%u).",
            width, height);

        return false;
    }

    target->texture.handle = bgfx_get_texture(
        target->frameBuffer,
        0
    );

    if (target->texture.handle.idx == (uint16_t)BGFX_INVALID_HANDLE) {
        bgfx_destroy_frame_buffer(target->frameBuffer);

        target->frameBuffer.idx = (uint16_t)BGFX_INVALID_HANDLE;

        return false;
    }

    target->texture.width = width;
    target->texture.height = height;

    return true;
}

void rendererDestroyRenderTarget(GPURenderTarget *target)
{
    if (!target)
        return;

    /*
     * The framebuffer owns its attachment texture.
     * Do not separately destroy target->texture.handle.
     */
    if (target->frameBuffer.idx != (uint16_t)BGFX_INVALID_HANDLE) {
        bgfx_destroy_frame_buffer(target->frameBuffer);
    }

    memset(target, 0, sizeof(*target));

    target->frameBuffer.idx = (uint16_t)BGFX_INVALID_HANDLE;
    target->texture.handle.idx = (uint16_t)BGFX_INVALID_HANDLE;
}

void rendererSetPortalClipPlane(
    bool enabled,
    const float plane[4]
) {
    if (!enabled || !plane) {
        memset(portalClipPlane, 0, sizeof(portalClipPlane));
        return;
    }

    memcpy(portalClipPlane, plane, sizeof(portalClipPlane));
}

bool rendererUploadTerrainMesh(
    GPUMesh *gpu,
    const Mesh *mesh
) {
    if (!gpu || !mesh)
        return false;

    if (
        mesh->vertexCount == 0 ||
        mesh->indexCount == 0
    ) {
        rendererDestroyMesh(gpu);
        return true;
    }

    if (
        !mesh->vertices ||
        !mesh->indices ||
        mesh->vertexCount > UINT32_MAX / sizeof(Vertex3D) ||
        mesh->indexCount > UINT32_MAX / sizeof(uint32_t)
    ) {
        return false;
    }

    /*
     * If the existing allocation is large enough, reuse it.
     * No new allocation or buffer handles are needed.
     */
    if (
        gpu->terrainPooled &&
        gpu->poolChunk < terrainGpuChunkCount &&
        mesh->vertexCount <= gpu->vertexCapacity &&
        mesh->indexCount <= gpu->indexCapacity
    ) {
        TerrainGpuChunk *chunk =
            &terrainGpuChunks[gpu->poolChunk];

        const bgfx_memory_t *vertexMemory = bgfx_copy(
            mesh->vertices,
            mesh->vertexCount * sizeof(Vertex3D)
        );

        if (!vertexMemory)
            return false;

        const bgfx_memory_t *indexMemory = bgfx_copy(
            mesh->indices,
            mesh->indexCount * sizeof(uint32_t)
        );

        if (!indexMemory)
            return false;

        bgfx_update_dynamic_vertex_buffer(
            chunk->vertexBuffer,
            gpu->vertexStart,
            vertexMemory
        );

        bgfx_update_dynamic_index_buffer(
            chunk->indexBuffer,
            gpu->indexStart,
            indexMemory
        );

        gpu->vertexCount = mesh->vertexCount;
        gpu->indexCount = mesh->indexCount;

        gpu->dynamicVertexBuffer = chunk->vertexBuffer;
        gpu->dynamicIndexBuffer = chunk->indexBuffer;

        return true;
    }

    /*
     * Allocate replacement space before releasing the old
     * allocation. This keeps the old mesh drawable if allocation
     * or upload fails.
     */
    uint16_t chunkIndex;
    uint32_t vertexStart;
    uint32_t indexStart;

    if (!terrainGpuAllocate(
        mesh->vertexCount,
        mesh->indexCount,
        &chunkIndex,
        &vertexStart,
        &indexStart
    )) {
        return false;
    }

    TerrainGpuChunk *chunk = &terrainGpuChunks[chunkIndex];

    const bgfx_memory_t *vertexMemory = bgfx_copy(
        mesh->vertices,
        mesh->vertexCount * sizeof(Vertex3D)
    );

    if (!vertexMemory) {
        terrainGpuRangeFree(
            &chunk->freeVertices,
            &chunk->freeVertexCount,
            &chunk->freeVertexCapacity,
            vertexStart,
            mesh->vertexCount
        );

        terrainGpuRangeFree(
            &chunk->freeIndices,
            &chunk->freeIndexCount,
            &chunk->freeIndexCapacity,
            indexStart,
            mesh->indexCount
        );

        return false;
    }

    const bgfx_memory_t *indexMemory = bgfx_copy(
        mesh->indices,
        mesh->indexCount * sizeof(uint32_t)
    );

    if (!indexMemory) {
        terrainGpuRangeFree(
            &chunk->freeVertices,
            &chunk->freeVertexCount,
            &chunk->freeVertexCapacity,
            vertexStart,
            mesh->vertexCount
        );

        terrainGpuRangeFree(
            &chunk->freeIndices,
            &chunk->freeIndexCount,
            &chunk->freeIndexCapacity,
            indexStart,
            mesh->indexCount
        );

        return false;
    }

    bgfx_update_dynamic_vertex_buffer(
        chunk->vertexBuffer,
        vertexStart,
        vertexMemory
    );

    bgfx_update_dynamic_index_buffer(
        chunk->indexBuffer,
        indexStart,
        indexMemory
    );

    GPUMesh replacement = {0};

    replacement.vertexBuffer.idx = UINT16_MAX;
    replacement.indexBuffer.idx = UINT16_MAX;

    replacement.dynamicVertexBuffer = chunk->vertexBuffer;
    replacement.dynamicIndexBuffer = chunk->indexBuffer;

    replacement.vertexStart = vertexStart;
    replacement.indexStart = indexStart;

    replacement.vertexCount = mesh->vertexCount;
    replacement.indexCount = mesh->indexCount;

    replacement.vertexCapacity = mesh->vertexCount;
    replacement.indexCapacity = mesh->indexCount;

    replacement.poolChunk = chunkIndex;
    replacement.terrainPooled = true;

    rendererDestroyMesh(gpu);

    *gpu = replacement;

    return true;
}