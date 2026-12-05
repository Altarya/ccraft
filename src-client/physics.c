
#include "physics.h"
#include "prims.h"

#define PHYSICS_TIMESTEP (1.0f / 60.0f)
#define PHYSICS_SUBSTEPS 4
#define PHYSICS_MAX_STEPS 8

#define PHYSICS_PLANE_THICKNESS 0.2f

b3WorldId physicsWorld = {0};
static bool physicsInitialized = false;
static float physicsAccumulator = 0.0f;

bool physicsInit() {
    if (physicsInitialized)
        return true;

    b3WorldDef worldDef = b3DefaultWorldDef();

    // Engine coordinate system is Y-up.
    worldDef.gravity = (b3Vec3){ 0.0f, -9.81f, 0.0f };

    physicsWorld = b3CreateWorld(&worldDef);

    if (!b3World_IsValid(physicsWorld))
    {
        physicsWorld = b3_nullWorldId;
        return false;
    }

    physicsAccumulator = 0.0f;
    physicsInitialized = true;

    return true;
}

void physicsUpdate(float deltaTime) {
    if (!physicsInitialized || !(deltaTime > 0.0f))
        return;

    const float maxDeltaTime =
        PHYSICS_TIMESTEP * PHYSICS_MAX_STEPS;

    if (deltaTime > maxDeltaTime)
        deltaTime = maxDeltaTime;

    physicsAccumulator += deltaTime;

    int steps = 0;

    while (physicsAccumulator >= PHYSICS_TIMESTEP &&
           steps < PHYSICS_MAX_STEPS)
    {
        b3World_Step(
            physicsWorld,
            PHYSICS_TIMESTEP,
            PHYSICS_SUBSTEPS
        );

        physicsAccumulator -= PHYSICS_TIMESTEP;
        steps++;
    }
}

void physicsDestroy() {
    if (!physicsInitialized)
        return;

    b3DestroyWorld(physicsWorld);

    physicsWorld = b3_nullWorldId;
    physicsAccumulator = 0.0f;
    physicsInitialized = false;
}

static b3BodyId createDynamicBody(b3Pos position, float density) {
    if (!physicsInitialized || !(density > 0.0f))
        return b3_nullBodyId;

    b3BodyDef bodyDef = b3DefaultBodyDef();

    bodyDef.type = b3_dynamicBody;
    bodyDef.position = position;

    return b3CreateBody(physicsWorld, &bodyDef);
}

b3BodyId physicsCreateDynamicBox(b3Pos position, b3Vec3 halfExtents, float density) {
    if (!(halfExtents.x > 0.0f) ||
        !(halfExtents.y > 0.0f) ||
        !(halfExtents.z > 0.0f))
        return b3_nullBodyId;

    b3BodyId bodyId = createDynamicBody(position, density);

    if (!b3Body_IsValid(bodyId))
        return b3_nullBodyId;

    b3BoxHull box = b3MakeBoxHull(
        halfExtents.x,
        halfExtents.y,
        halfExtents.z
    );

    b3ShapeDef shapeDef = b3DefaultShapeDef();
    shapeDef.density = density;

    b3ShapeId shapeId = b3CreateHullShape(
        bodyId,
        &shapeDef,
        &box.base
    );

    if (!b3Shape_IsValid(shapeId))
    {
        b3DestroyBody(bodyId);
        return b3_nullBodyId;
    }

    return bodyId;
}

b3BodyId physicsCreateDynamicSphere(b3Pos position, float radius, float density) {
    if (!(radius > 0.0f))
        return b3_nullBodyId;

    b3BodyId bodyId = createDynamicBody(position, density);

    if (!b3Body_IsValid(bodyId))
        return b3_nullBodyId;

    b3Sphere sphere = physicsPrimitiveSphere(radius);

    b3ShapeDef shapeDef = b3DefaultShapeDef();
    shapeDef.density = density;

    b3ShapeId shapeId = b3CreateSphereShape(
        bodyId,
        &shapeDef,
        &sphere
    );

    if (!b3Shape_IsValid(shapeId))
    {
        b3DestroyBody(bodyId);
        return b3_nullBodyId;
    }

    return bodyId;
}

b3BodyId physicsCreateStaticPlane(b3Pos position, float width, float depth) {
    if (!physicsInitialized ||
        !(width > 0.0f) ||
        !(depth > 0.0f))
        return b3_nullBodyId;

    const float halfThickness =
        PHYSICS_PLANE_THICKNESS * 0.5f;

    // The supplied position represents the upper surface.
    position.y -= halfThickness;

    b3BodyDef bodyDef = b3DefaultBodyDef();
    bodyDef.type = b3_staticBody;
    bodyDef.position = position;

    b3BodyId bodyId = b3CreateBody(physicsWorld, &bodyDef);

    if (!b3Body_IsValid(bodyId))
        return b3_nullBodyId;

    b3BoxHull plane = physicsPrimitivePlane(
        width,
        depth,
        PHYSICS_PLANE_THICKNESS
    );

    b3ShapeDef shapeDef = b3DefaultShapeDef();

    b3ShapeId shapeId = b3CreateHullShape(
        bodyId,
        &shapeDef,
        &plane.base
    );

    if (!b3Shape_IsValid(shapeId))
    {
        b3DestroyBody(bodyId);
        return b3_nullBodyId;
    }

    return bodyId;
}

b3BodyId physicsCreateDynamicCapsule(b3Pos position, float radius, float halfSegmentLength, float density) {
    if (!(radius > 0.0f) ||
        halfSegmentLength < 0.0f)
        return b3_nullBodyId;

    b3BodyId bodyId = createDynamicBody(position, density);

    if (!b3Body_IsValid(bodyId))
        return b3_nullBodyId;

    b3Capsule capsule = physicsPrimitiveCapsule(
        radius,
        halfSegmentLength
    );

    b3ShapeDef shapeDef = b3DefaultShapeDef();
    shapeDef.density = density;

    b3ShapeId shapeId = b3CreateCapsuleShape(
        bodyId,
        &shapeDef,
        &capsule
    );

    if (!b3Shape_IsValid(shapeId))
    {
        b3DestroyBody(bodyId);
        return b3_nullBodyId;
    }

    return bodyId;
}

void physicsDestroyBody(b3BodyId bodyId)
{
    if (!physicsInitialized || !b3Body_IsValid(bodyId))
        return;

    b3DestroyBody(bodyId);
}

bool physicsGetBodyTransform(b3BodyId bodyId, b3WorldTransform *transform) {
    if (!physicsInitialized ||
        !transform ||
        !b3Body_IsValid(bodyId))
        return false;

    *transform = b3Body_GetTransform(bodyId);

    return true;
}

b3BodyId physicsThrowCube(b3Pos origin, b3Vec3 direction) {
    if (!physicsInitialized)
        return b3_nullBodyId;

    // Normalize the supplied direction.
    float length = sqrtf(
        direction.x * direction.x +
        direction.y * direction.y +
        direction.z * direction.z
    );

    if (length < 0.0001f)
        return b3_nullBodyId;

    direction.x /= length;
    direction.y /= length;
    direction.z /= length;

    // Cast a ray from the camera into the world.
    const float rayDistance = 100.0f;

    b3Vec3 rayTranslation = {
        direction.x * rayDistance,
        direction.y * rayDistance,
        direction.z * rayDistance
    };

    b3RayResult hit = b3World_CastRayClosest(
        physicsWorld,
        origin,
        rayTranslation,
        b3DefaultQueryFilter()
    );

    // Spawn the cube just in front of the camera.
    b3Pos spawnPosition = {
        origin.x + direction.x * 1.0f,
        origin.y + direction.y * 1.0f,
        origin.z + direction.z * 1.0f
    };

    // Aim towards the raycast hit, if one exists.
    if (hit.hit) {
        b3Vec3 toTarget = {
            hit.point.x - spawnPosition.x,
            hit.point.y - spawnPosition.y,
            hit.point.z - spawnPosition.z
        };

        float targetLength = sqrtf(
            toTarget.x * toTarget.x +
            toTarget.y * toTarget.y +
            toTarget.z * toTarget.z
        );

        // Avoid reversing direction when the hit is very close.
        if (targetLength > 0.25f) {
            direction.x = toTarget.x / targetLength;
            direction.y = toTarget.y / targetLength;
            direction.z = toTarget.z / targetLength;
        }
    }

    // Create a 1x1x1 dynamic cube.
    b3BodyId cube = physicsCreateDynamicBox(
        spawnPosition,
        (b3Vec3){ 0.5f, 0.5f, 0.5f },
        1000.0f
    );

    if (!b3Body_IsValid(cube))
        return b3_nullBodyId;

    // Launch it.
    const float throwSpeed = 20.0f;

    b3Body_SetLinearVelocity(cube, (b3Vec3) {
        direction.x * throwSpeed,
        direction.y * throwSpeed,
        direction.z * throwSpeed
    });

    return cube;
}

b3BodyId physicsCreateStaticMesh(b3Pos position, b3Vec3 *vertices, int vertexCount, int32_t *indices, int triangleCount, b3MeshData **meshDataOut) {
    if (meshDataOut)
        *meshDataOut = NULL;

    if (!physicsInitialized ||
        !vertices ||
        !indices ||
        !meshDataOut ||
        vertexCount < 3 ||
        triangleCount < 1)
        return b3_nullBodyId;

    // Construct the collision mesh.
    b3MeshDef meshDef = {0};

    meshDef.vertices = vertices;
    meshDef.stride = sizeof(b3Vec3);
    meshDef.indices = indices;
    meshDef.vertexCount = vertexCount;
    meshDef.triangleCount = triangleCount;

    // Weld shared vertices and identify adjacent triangle edges.
    meshDef.weldVertices = true;
    meshDef.identifyEdges = true;

    b3MeshData *meshData = b3CreateMesh(
        &meshDef,
        NULL,
        0
    );

    if (!meshData)
        return b3_nullBodyId;

    // Create the static body.
    b3BodyDef bodyDef = b3DefaultBodyDef();

    bodyDef.type = b3_staticBody;
    bodyDef.position = position;

    b3BodyId bodyId = b3CreateBody(
        physicsWorld,
        &bodyDef
    );

    if (!b3Body_IsValid(bodyId)) {
        b3DestroyMesh(meshData);
        return b3_nullBodyId;
    }

    // Attach the triangle mesh.
    b3ShapeDef shapeDef = b3DefaultShapeDef();

    b3ShapeId shapeId = b3CreateMeshShape(
        bodyId,
        &shapeDef,
        meshData,
        (b3Vec3){1.0f, 1.0f, 1.0f}
    );

    if (!b3Shape_IsValid(shapeId)) {
        b3DestroyBody(bodyId);
        b3DestroyMesh(meshData);
        return b3_nullBodyId;
    }

    // The caller now owns meshData.
    *meshDataOut = meshData;

    return bodyId;
}

void physicsDestroyStaticMesh(b3BodyId bodyId, b3MeshData *meshData) {
    // Destroy the shape/body before its referenced mesh data.
    if (b3Body_IsValid(bodyId))
        b3DestroyBody(bodyId);

    if (meshData)
        b3DestroyMesh(meshData);
}

b3BodyId physicsCreateDynamicCompoundBoxes(b3Pos position, const PhysicsBox *boxes, size_t boxCount, float gravityScale) {
    if (!physicsInitialized ||
        !boxes ||
        boxCount == 0 ||
        !isfinite(gravityScale)) {
        return b3_nullBodyId;
    }

    // Create the dynamic body.
    b3BodyId bodyId = createDynamicBody(position, 1.0f);

    if (!b3Body_IsValid(bodyId))
        return b3_nullBodyId;

    b3Body_SetGravityScale(bodyId, gravityScale);

    // Add each box as an offset convex hull.
    for (size_t i = 0; i < boxCount; ++i) {
        const PhysicsBox *box = &boxes[i];

        if (!isfinite(box->center.x) ||
            !isfinite(box->center.y) ||
            !isfinite(box->center.z) ||
            !isfinite(box->halfExtents.x) ||
            !isfinite(box->halfExtents.y) ||
            !isfinite(box->halfExtents.z) ||
            !isfinite(box->density) ||
            box->halfExtents.x <= 0.0f ||
            box->halfExtents.y <= 0.0f ||
            box->halfExtents.z <= 0.0f ||
            box->density <= 0.0f) {
            physicsDestroyBody(bodyId);
            return b3_nullBodyId;
        }

        b3BoxHull hull = b3MakeOffsetBoxHull(
            box->halfExtents.x,
            box->halfExtents.y,
            box->halfExtents.z,
            box->center
        );

        b3ShapeDef shapeDef = b3DefaultShapeDef();
        shapeDef.density = box->density;
        shapeDef.updateBodyMass = false;

        b3ShapeId shapeId = b3CreateHullShape(
            bodyId,
            &shapeDef,
            &hull.base
        );

        if (!b3Shape_IsValid(shapeId)) {
            physicsDestroyBody(bodyId);
            return b3_nullBodyId;
        }
    }

    // Calculate total mass and inertia once all shapes are attached.
    b3Body_ApplyMassFromShapes(bodyId);

    return bodyId;
}

bool physicsGetBodyMass(b3BodyId bodyId, float *mass) {
    if (!physicsInitialized ||
        !mass ||
        !b3Body_IsValid(bodyId)) {
        return false;
    }

    *mass = b3Body_GetMass(bodyId);

    return true;
}

b3BodyId physicsCreateDynamicCompoundHulls(b3Pos position, const PhysicsConvexHull *hulls, size_t hullCount, float gravityScale) {
    if (!physicsInitialized ||
        !hulls ||
        hullCount == 0 ||
        !isfinite(gravityScale)) {
        return b3_nullBodyId;
    }

    b3BodyId bodyId = createDynamicBody(position, 1.0f);

    if (!b3Body_IsValid(bodyId))
        return b3_nullBodyId;

    b3Body_SetGravityScale(bodyId, gravityScale);

    for (size_t i = 0; i < hullCount; ++i) {
        const PhysicsConvexHull *source = &hulls[i];

        if (!source->vertices ||
            source->vertexCount < 4 ||
            source->vertexCount > INT_MAX ||
            !isfinite(source->density) ||
            source->density <= 0.0f) {
            physicsDestroyBody(bodyId);
            return b3_nullBodyId;
        }

        // Validate every vertex before passing it to Box3D.
        for (int v = 0; v < source->vertexCount; ++v) {
            const b3Vec3 *p = &source->vertices[v];

            if (!isfinite(p->x) ||
                !isfinite(p->y) ||
                !isfinite(p->z)) {
                physicsDestroyBody(bodyId);
                return b3_nullBodyId;
            }
        }

        // Generate a convex hull from the supplied point cloud.
        b3HullData *hull = b3CreateHull(
            source->vertices,
            source->vertexCount,
            source->vertexCount
        );

        if (!hull) {
            physicsDestroyBody(bodyId);
            return b3_nullBodyId;
        }

        b3ShapeDef shapeDef = b3DefaultShapeDef();

        shapeDef.density = source->density;
        shapeDef.updateBodyMass = false;

        b3ShapeId shapeId = b3CreateHullShape(
            bodyId,
            &shapeDef,
            hull
        );

        // Box3D copies the hull data when creating the shape.
        b3DestroyHull(hull);

        if (!b3Shape_IsValid(shapeId)) {
            physicsDestroyBody(bodyId);
            return b3_nullBodyId;
        }
    }

    // Calculate mass and inertia after all shapes are attached.
    b3Body_ApplyMassFromShapes(bodyId);

    return bodyId;
}

b3BodyId physicsCreateDynamicCompound(
    b3Pos position,
    const PhysicsBox *boxes,
    size_t boxCount,
    const PhysicsConvexHull *hulls,
    size_t hullCount,
    float gravityScale
) {
    if (!physicsInitialized ||
        !isfinite(gravityScale) ||
        (boxCount > 0 && !boxes) ||
        (hullCount > 0 && !hulls) ||
        (boxCount == 0 && hullCount == 0))
        return b3_nullBodyId;

    b3BodyId bodyId = createDynamicBody(position, 1.0f);

    if (!b3Body_IsValid(bodyId))
        return b3_nullBodyId;

    b3Body_SetGravityScale(bodyId, gravityScale);

    // Attach merged box shapes.
    for (size_t i = 0; i < boxCount; ++i) {
        const PhysicsBox *box = &boxes[i];

        if (!isfinite(box->center.x) ||
            !isfinite(box->center.y) ||
            !isfinite(box->center.z) ||
            !isfinite(box->halfExtents.x) ||
            !isfinite(box->halfExtents.y) ||
            !isfinite(box->halfExtents.z) ||
            !isfinite(box->density) ||
            box->halfExtents.x <= 0.0f ||
            box->halfExtents.y <= 0.0f ||
            box->halfExtents.z <= 0.0f ||
            box->density <= 0.0f) {
            physicsDestroyBody(bodyId);
            return b3_nullBodyId;
        }

        b3BoxHull hull = b3MakeOffsetBoxHull(
            box->halfExtents.x,
            box->halfExtents.y,
            box->halfExtents.z,
            box->center
        );

        b3ShapeDef shapeDef = b3DefaultShapeDef();
        shapeDef.density = box->density;
        shapeDef.updateBodyMass = false;

        b3ShapeId shapeId = b3CreateHullShape(
            bodyId,
            &shapeDef,
            &hull.base
        );

        if (!b3Shape_IsValid(shapeId)) {
            physicsDestroyBody(bodyId);
            return b3_nullBodyId;
        }
    }

    // Attach special convex hull shapes.
    for (size_t i = 0; i < hullCount; ++i) {
        const PhysicsConvexHull *source = &hulls[i];

        if (!source->vertices ||
            source->vertexCount < 4 ||
            !isfinite(source->density) ||
            source->density <= 0.0f) {
            physicsDestroyBody(bodyId);
            return b3_nullBodyId;
        }

        for (int v = 0; v < source->vertexCount; ++v) {
            const b3Vec3 *p = &source->vertices[v];

            if (!isfinite(p->x) ||
                !isfinite(p->y) ||
                !isfinite(p->z)) {
                physicsDestroyBody(bodyId);
                return b3_nullBodyId;
            }
        }

        b3HullData *hull = b3CreateHull(
            source->vertices,
            source->vertexCount,
            source->vertexCount
        );

        if (!hull) {
            physicsDestroyBody(bodyId);
            return b3_nullBodyId;
        }

        b3ShapeDef shapeDef = b3DefaultShapeDef();
        shapeDef.density = source->density;
        shapeDef.updateBodyMass = false;

        b3ShapeId shapeId = b3CreateHullShape(
            bodyId,
            &shapeDef,
            hull
        );

        b3DestroyHull(hull);

        if (!b3Shape_IsValid(shapeId)) {
            physicsDestroyBody(bodyId);
            return b3_nullBodyId;
        }
    }

    // Calculate mass and inertia once for the entire compound.
    b3Body_ApplyMassFromShapes(bodyId);

    return bodyId;
}