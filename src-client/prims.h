
#ifndef PRIMSHED
#define PRIMSHED

#include "camera.h"
#include "physics.h"

typedef struct
{
    float x, y, z;
    float nx, ny, nz;

    float u, v;

    float atlasU, atlasV;
    float atlasWidth, atlasHeight;

    float r, g, b, a;
    float textureMode;
} Vertex3D;

typedef struct
{
    Vertex3D* vertices;
    uint32_t* indices;

    int32_t* physicsIndices;

    uint32_t vertexCount;
    uint32_t indexCount;
} Mesh;

typedef struct {
    Mesh opaque;
    Mesh translucent;
    Mesh collision;
} VoxelMesh;

Mesh primitiveCube(float size, vec4 rgba);
Mesh primitiveSphere(float radius, uint32_t segments, uint32_t rings, vec4 rgba);
Mesh primitivePlane(float width, float depth, vec4 rgba);
Mesh primitiveCapsule(float radius, float halfSegmentLength, uint32_t segments, uint32_t rings, vec4 rgba);
void primitiveDestroy(Mesh* mesh);
b3BoxHull physicsPrimitiveCube(float size);
b3Sphere physicsPrimitiveSphere(float radius);
b3BoxHull physicsPrimitivePlane(float width, float depth, float thickness);
b3Capsule physicsPrimitiveCapsule(float radius, float halfSegmentLength);

#endif