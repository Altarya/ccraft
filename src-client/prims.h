#include "camera.h"
#include "window.h"

typedef struct
{
    float x, y, z;
    float nx, ny, nz;
    float u, v;
    float r, g, b, a;
} Vertex3D;

typedef struct
{
    Vertex3D* vertices;
    uint32_t* indices;

    uint32_t vertexCount;
    uint32_t indexCount;
} Mesh;

Mesh primitiveCube(float size, vec4 rgba);
void primitiveDestroy(Mesh* mesh);