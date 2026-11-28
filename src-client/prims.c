#include "prims.h"

Mesh primitiveCube(float size, vec4 rgba) {
    Mesh mesh = {0};

    const float h = size * 0.5f;

    mesh.vertexCount = 24;
    mesh.indexCount = 36;

    mesh.vertices = malloc(sizeof(Vertex3D) * mesh.vertexCount);
    mesh.indices = malloc(sizeof(uint32_t) * mesh.indexCount);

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

void primitiveDestroy(Mesh* mesh) {
    if (!mesh)
        return;

    free(mesh->vertices);
    free(mesh->indices);
    *mesh = (Mesh){0};
}