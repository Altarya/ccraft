
#ifndef PHYSICSHED
#define PHYSICSHED

#include "commonHeaders.h"
#include <box3d/box3d.h>

typedef struct {
    b3Vec3 center;
    b3Vec3 halfExtents;
    float density;
} PhysicsBox;

typedef struct {
    const b3Vec3 *vertices;
    int vertexCount;
    float density;
} PhysicsConvexHull;

extern b3WorldId physicsWorld;
extern b3Counters physCounter;
extern b3Profile physProf;

bool physicsInit();
void physicsUpdate(float deltaTime);
void physicsDestroy();
b3BodyId physicsCreateDynamicBox(b3Pos position, b3Vec3 halfExtents, float density);
b3BodyId physicsCreateDynamicSphere(b3Pos position, float radius, float density);
b3BodyId physicsCreateStaticPlane(b3Pos position, float width, float depth);
b3BodyId physicsCreateDynamicCapsule(b3Pos position, float radius, float halfSegmentLength, float density);
void physicsDestroyBody(b3BodyId bodyId);
bool physicsGetBodyTransform(b3BodyId bodyId, b3WorldTransform *transform);
b3BodyId physicsThrowCube(b3Pos origin, b3Vec3 direction);
b3BodyId physicsCreateStaticMesh(b3Pos position, const void *vertices, size_t vertexStride, const int32_t *indices, int vertexCount, int triangleCount, b3MeshData **meshDataOut);
void physicsDestroyStaticMesh(b3BodyId bodyId, b3MeshData *meshData);
b3BodyId physicsCreateDynamicCompoundBoxes(b3Pos position, const PhysicsBox *boxes, size_t boxCount, float gravityScale);
bool physicsGetBodyMass(b3BodyId bodyId, float *mass);
b3BodyId physicsCreateDynamicCompoundHulls(b3Pos position, const PhysicsConvexHull *hulls, size_t hullCount, float gravityScale);
b3BodyId physicsCreateDynamicCompound(b3Pos position, const PhysicsBox *boxes, size_t boxCount, const PhysicsConvexHull *hulls, size_t hullCount, float gravityScale);

bool physicsTestSceneCreate(void);
void physicsTestSceneDestroy(void);
bool physicsTestSceneIsInitialized(void);
void physicsTestSceneRender(bgfx_view_id_t view);
void physicsTestSceneThrowCube(void);

#endif
