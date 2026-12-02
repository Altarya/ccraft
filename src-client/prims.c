#include "prims.h"

Mesh primitiveCube(float size, vec4 rgba) {
    Mesh mesh = {0};

    const float h = size * 0.5f;

    mesh.vertexCount = 24;
    mesh.indexCount = 36;

    mesh.vertices = SDL_malloc(sizeof(Vertex3D) * mesh.vertexCount);
    mesh.indices = SDL_malloc(sizeof(uint32_t) * mesh.indexCount);

    if (!mesh.vertices || !mesh.indices)
    {
        primitiveDestroy(&mesh);
        return (Mesh){0};
    }

    const Vertex3D vertices[] =
    {
        // Front
        {-h,-h, h,  0, 0, 1,  0, 1},
        { h,-h, h,  0, 0, 1,  1, 1},
        { h, h, h,  0, 0, 1,  1, 0},
        {-h, h, h,  0, 0, 1,  0, 0},

        // Back
        { h,-h,-h,  0, 0,-1,  0, 1},
        {-h,-h,-h,  0, 0,-1,  1, 1},
        {-h, h,-h,  0, 0,-1,  1, 0},
        { h, h,-h,  0, 0,-1,  0, 0},

        // Left
        {-h,-h,-h, -1, 0, 0,  0, 1},
        {-h,-h, h, -1, 0, 0,  1, 1},
        {-h, h, h, -1, 0, 0,  1, 0},
        {-h, h,-h, -1, 0, 0,  0, 0},

        // Right
        { h,-h, h,  1, 0, 0,  0, 1},
        { h,-h,-h,  1, 0, 0,  1, 1},
        { h, h,-h,  1, 0, 0,  1, 0},
        { h, h, h,  1, 0, 0,  0, 0},

        // Top
        {-h, h, h,  0, 1, 0,  0, 1},
        { h, h, h,  0, 1, 0,  1, 1},
        { h, h,-h,  0, 1, 0,  1, 0},
        {-h, h,-h,  0, 1, 0,  0, 0},

        // Bottom
        {-h,-h,-h,  0,-1, 0,  0, 1},
        { h,-h,-h,  0,-1, 0,  1, 1},
        { h,-h, h,  0,-1, 0,  1, 0},
        {-h,-h, h,  0,-1, 0,  0, 0},
    };

    const uint32_t indices[] =
    {
         0, 2, 1,  0, 3, 2,  // Front
     4, 6, 5,  4, 7, 6,  // Back
     8,10, 9,  8,11,10,  // Left
    12,14,13, 12,15,14,  // Right
    16,18,17, 16,19,18,  // Top
    20,22,21, 20,23,22   // Bottom
    };

    for (uint32_t i = 0; i < mesh.vertexCount; ++i) {
        mesh.vertices[i] = vertices[i];
        mesh.vertices[i].r = rgba[0];
        mesh.vertices[i].g = rgba[1];
        mesh.vertices[i].b = rgba[2];
        mesh.vertices[i].a = rgba[3];
    }

    for (uint32_t i = 0; i < mesh.indexCount; ++i)
        mesh.indices[i] = indices[i];

    return mesh;
}

Mesh primitiveSphere(float radius, uint32_t segments, uint32_t rings, vec4 rgba) {
    Mesh mesh = {0};

    if (radius <= 0.0f || segments < 3 || rings < 2)
        return mesh;

    const uint64_t columns = (uint64_t)segments + 1;
    const uint64_t rows = (uint64_t)rings + 1;

    const uint64_t vertex_count = columns * rows;

    if (columns > UINT32_MAX / rows ||
        (uint64_t)segments * rings > UINT32_MAX / 6 ||
        vertex_count > SIZE_MAX / sizeof(Vertex3D))
        return mesh;

    mesh.vertexCount = (uint32_t)vertex_count;
    mesh.indexCount = segments * rings * 6;

    if ((size_t)mesh.indexCount > SIZE_MAX / sizeof(uint32_t))
        return (Mesh){0};

    mesh.vertices = SDL_malloc(sizeof(Vertex3D) * mesh.vertexCount);
    mesh.indices = SDL_malloc(sizeof(uint32_t) * mesh.indexCount);

    if (!mesh.vertices || !mesh.indices)
    {
        primitiveDestroy(&mesh);
        return (Mesh){0};
    }

    for (uint32_t i = 0; i <= rings; ++i)
    {
        const float v = (float)i / (float)rings;
        const float phi = v * GLM_PI;

        for (uint32_t j = 0; j <= segments; ++j)
        {
            const float u = (float)j / (float)segments;
            const float theta = u * GLM_PI * 2.0f;

            const float x = sinf(phi) * cosf(theta);
            const float y = cosf(phi);
            const float z = sinf(phi) * sinf(theta);

            const uint32_t index = i * (segments + 1) + j;

            Vertex3D *vertex = &mesh.vertices[index];

            vertex->x = x * radius;
            vertex->y = y * radius;
            vertex->z = z * radius;

            // Normal
            vertex->nx = x;
            vertex->ny = y;
            vertex->nz = z;

            // UV
            vertex->u = u;
            vertex->v = v;

            // Colour
            vertex->r = rgba[0];
            vertex->g = rgba[1];
            vertex->b = rgba[2];
            vertex->a = rgba[3];
        }
    }

    // Generate indices
    uint32_t index = 0;

    for (uint32_t i = 0; i < rings; ++i)
    {
        for (uint32_t j = 0; j < segments; ++j)
        {
            const uint32_t a = i * (segments + 1) + j;
            const uint32_t b = a + segments + 1;
            const uint32_t c = b + 1;
            const uint32_t d = a + 1;

            // Outward-facing triangles
            mesh.indices[index++] = a;
            mesh.indices[index++] = d;
            mesh.indices[index++] = b;

            mesh.indices[index++] = d;
            mesh.indices[index++] = c;
            mesh.indices[index++] = b;
        }
    }

    return mesh;
}

Mesh primitivePlane(float width, float depth, vec4 rgba)
{
    Mesh mesh = {0};

    if (width <= 0.0f || depth <= 0.0f)
        return mesh;

    const float hw = width * 0.5f;
    const float hd = depth * 0.5f;

    mesh.vertexCount = 4;
    mesh.indexCount = 6;

    mesh.vertices = SDL_malloc(sizeof(Vertex3D) * mesh.vertexCount);
    mesh.indices = SDL_malloc(sizeof(uint32_t) * mesh.indexCount);

    if (!mesh.vertices || !mesh.indices)
    {
        primitiveDestroy(&mesh);
        return (Mesh){0};
    }

    const Vertex3D vertices[] =
    {
        // Position          Normal       UV
        {-hw, 0, -hd,         0, 1, 0,     0, 1},
        { hw, 0, -hd,         0, 1, 0,     1, 1},
        { hw, 0,  hd,         0, 1, 0,     1, 0},
        {-hw, 0,  hd,         0, 1, 0,     0, 0},
    };

    // Outward-facing (+Y) winding
    const uint32_t indices[] =
    {
        0, 1, 2,
        0, 2, 3
    };

    for (uint32_t i = 0; i < mesh.vertexCount; ++i)
    {
        mesh.vertices[i] = vertices[i];

        mesh.vertices[i].r = rgba[0];
        mesh.vertices[i].g = rgba[1];
        mesh.vertices[i].b = rgba[2];
        mesh.vertices[i].a = rgba[3];
    }

    for (uint32_t i = 0; i < mesh.indexCount; ++i)
        mesh.indices[i] = indices[i];

    return mesh;
}

void primitiveDestroy(Mesh* mesh) {
    if (!mesh)
        return;

    SDL_free(mesh->vertices);
    SDL_free(mesh->indices);
    *mesh = (Mesh){0};
}