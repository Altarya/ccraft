
#include "physics.h"
#include "prims.h"
#include "portal.h"

#define PHYSICS_TIMESTEP (1.0f / 60.0f)
#define PHYSICS_SUBSTEPS 4
#define PHYSICS_MAX_STEPS 6

#define PHYSICS_PLANE_THICKNESS 0.2f

b3WorldId physicsWorld = {0};
b3Counters physCounter = {0};
b3Profile physProf = {0};
PortalSystem portalSystem = {0};

static bool physicsInitialized = false;
static float physicsAccumulator = 0.0f;



static float physicsPortalProjectedExtent(
    b3Vec3 bodyExtent,
    b3Quat bodyRotation,
    b3Quat portalRotation,
    b3Vec3 portalLocalAxis
)
{
    // Express the portal axis in the body's local coordinate system.
    b3Vec3 worldAxis = b3RotateVector(
        portalRotation,
        portalLocalAxis
    );

    b3Vec3 bodyAxis = b3InvRotateVector(
        bodyRotation,
        worldAxis
    );

    // Project the body's conservative local extents onto that axis.
    return
        fabsf(bodyAxis.x) * bodyExtent.x +
        fabsf(bodyAxis.y) * bodyExtent.y +
        fabsf(bodyAxis.z) * bodyExtent.z;
}

static bool physicsPortalContactAllowsPassage(
    PortalSystem *system,
    b3BodyId body,
    b3Pos contactPoint
)
{
    if (!system || !b3Body_IsValid(body))
        return false;

    b3WorldTransform bodyTransform =
        b3Body_GetTransform(body);

    b3Vec3 velocity =
        b3Body_GetLinearVelocity(body);

    // Conservative body extents measured from its origin.
    b3Vec3 extent = b3Body_GetMaxExtentOrigin(body);

    const float apertureEpsilon = 0.025f;
    const float colliderDepthAllowance = 0.5f;

    for (size_t i = 0; i < system->count; ++i) {
        const Portal *portal = &system->portals[i];

        if (!portal->active ||
            portal->linked_id == PORTAL_NULL_ID)
            continue;

        const Portal *destination = portalGetConst(
            system,
            portal->linked_id
        );

        if (!destination || !destination->active)
            continue;

        b3Vec3 localBodyPosition = b3InvTransformWorldPoint(
            portal->transform,
            bodyTransform.p
        );

        // Calculate the body's actual projected footprint
        // along the portal's horizontal and vertical axes.
        float extentX = physicsPortalProjectedExtent(
            extent,
            bodyTransform.q,
            portal->transform.q,
            (b3Vec3){1.0f, 0.0f, 0.0f}
        );

        float extentY = physicsPortalProjectedExtent(
            extent,
            bodyTransform.q,
            portal->transform.q,
            (b3Vec3){0.0f, 1.0f, 0.0f}
        );

        // The complete body must fit through the aperture.
        if (fabsf(localBodyPosition.x) + extentX >
            portal->width * 0.5f + apertureEpsilon)
            continue;

        if (fabsf(localBodyPosition.y) + extentY >
            portal->height * 0.5f + apertureEpsilon)
            continue;

        // The body must be close enough to overlap the
        // backing collider at the portal plane.
        float bodyRadius = sqrtf(
            extent.x * extent.x +
            extent.y * extent.y +
            extent.z * extent.z
        );

        if (fabsf(localBodyPosition.z) >
            bodyRadius + colliderDepthAllowance)
            continue;

        // Only suppress collisions while approaching
        // the front of the portal.
        b3Vec3 normal = portalGetNormal(portal);

        float approachSpeed =
            velocity.x * normal.x +
            velocity.y * normal.y +
            velocity.z * normal.z;

        if (approachSpeed >= -0.001f)
            continue;

        return true;
    }

    return false;
}


static bool physicsPortalPreSolve(
    b3ShapeId shapeA,
    b3ShapeId shapeB,
    b3Pos contactPoint,
    b3Vec3 normal,
    void *context
)
{
    (void)normal;

    PortalSystem *system = context;

    if (!system)
        return true;

    b3BodyId bodyA = b3Shape_GetBody(shapeA);
    b3BodyId bodyB = b3Shape_GetBody(shapeB);

    /*
     * Only suppress dynamic-versus-static contacts.
     * Objects must still collide with one another.
     */
    if (b3Body_IsValid(bodyA) &&
        b3Body_IsValid(bodyB)) {

        b3BodyType typeA = b3Body_GetType(bodyA);
        b3BodyType typeB = b3Body_GetType(bodyB);

        if (typeA == b3_dynamicBody &&
            typeB == b3_staticBody) {

            return !physicsPortalContactAllowsPassage(
                system,
                bodyA,
                contactPoint
            );
        }

        if (typeB == b3_dynamicBody &&
            typeA == b3_staticBody) {

            return !physicsPortalContactAllowsPassage(
                system,
                bodyB,
                contactPoint
            );
        }
    }

    return true;
}

typedef void b3TaskCallback(void* taskContext);

typedef void* b3EnqueueTaskCallback(
    b3TaskCallback* task,
    void* taskContext,
    void* userContext,
    b3TaskType taskType
);

typedef void b3FinishTaskCallback(
    void* userTask,
    void* userContext
);

typedef struct PhysicsTask PhysicsTask;

typedef struct PhysicsScheduler
{
    SDL_Mutex* mutex;
    SDL_Condition* condition;

    SDL_Thread** threads;
    int threadCount;
    int workerCount;

    bool stopping;

    PhysicsTask* first;
    PhysicsTask* last;

} PhysicsScheduler;

static PhysicsScheduler PhysicsSchedulerManager;

struct PhysicsTask
{
    b3TaskCallback* callback;
    void* context;

    b3TaskType type;

    bool complete;

    PhysicsTask* next;
};

static PhysicsTask* popTask(PhysicsScheduler* scheduler)
{
    PhysicsTask* task = scheduler->first;

    if (!task)
        return NULL;

    scheduler->first = task->next;

    if (!scheduler->first)
        scheduler->last = NULL;

    task->next = NULL;

    return task;
}

static void executeTask(
    PhysicsScheduler* scheduler,
    PhysicsTask* task
)
{
    task->callback(task->context);

    SDL_LockMutex(scheduler->mutex);

    task->complete = true;

    SDL_BroadcastCondition(scheduler->condition);

    SDL_UnlockMutex(scheduler->mutex);
}

static int SDLCALL physicsWorkerMain(void* userdata) {
    PhysicsScheduler* scheduler = userdata;

    for (;;)
    {
        SDL_LockMutex(scheduler->mutex);

        while (!scheduler->first && !scheduler->stopping)
            SDL_WaitCondition(scheduler->condition, scheduler->mutex);

        if (scheduler->stopping && !scheduler->first)
        {
            SDL_UnlockMutex(scheduler->mutex);
            return 0;
        }

        PhysicsTask* task = popTask(scheduler);

        SDL_UnlockMutex(scheduler->mutex);

        if (task)
            executeTask(scheduler, task);
    }
}

static void* physicsEnqueueTask(b3TaskCallback* callback, void* taskContext, void* userContext, b3TaskType taskType) {
    PhysicsScheduler* scheduler = userContext;

    PhysicsTask* task = calloc(1, sizeof(PhysicsTask));

    if (!task)
    {
        // Execute synchronously if allocation fails.
        callback(taskContext);
        return NULL;
    }

    task->callback = callback;
    task->context = taskContext;
    task->type = taskType;

    SDL_LockMutex(scheduler->mutex);

    if (scheduler->last)
        scheduler->last->next = task;
    else
        scheduler->first = task;

    scheduler->last = task;

    SDL_SignalCondition(scheduler->condition);

    SDL_UnlockMutex(scheduler->mutex);

    return task;
}

static void physicsFinishTask(void* userTask, void* userContext) {
    PhysicsScheduler* scheduler = userContext;
    PhysicsTask* target = userTask;

    for (;;)
    {
        SDL_LockMutex(scheduler->mutex);

        if (target->complete)
        {
            SDL_UnlockMutex(scheduler->mutex);

            free(target);
            return;
        }

        // Help other workers by executing queued tasks.
        PhysicsTask* task = popTask(scheduler);

        if (task)
        {
            SDL_UnlockMutex(scheduler->mutex);

            executeTask(scheduler, task);
        }
        else
        {
            // Nothing available: wait for a worker to finish.
            SDL_WaitCondition(
                scheduler->condition,
                scheduler->mutex
            );

            SDL_UnlockMutex(scheduler->mutex);
        }
    }
}

static void physicsSchedulerShutdown(PhysicsScheduler* scheduler) {
    if (scheduler->mutex)
    {
        SDL_LockMutex(scheduler->mutex);

        scheduler->stopping = true;

        SDL_BroadcastCondition(scheduler->condition);

        SDL_UnlockMutex(scheduler->mutex);
    }

    for (int i = 0; i < scheduler->threadCount; ++i)
    {
        if (scheduler->threads[i])
            SDL_WaitThread(scheduler->threads[i], NULL);
    }

    free(scheduler->threads);

    PhysicsTask* task = scheduler->first;

    while (task)
    {
        PhysicsTask* next = task->next;
        free(task);
        task = next;
    }

    if (scheduler->condition)
        SDL_DestroyCondition(scheduler->condition);

    if (scheduler->mutex)
        SDL_DestroyMutex(scheduler->mutex);

    *scheduler = (PhysicsScheduler){0};
}

static bool physicsSchedulerInit(PhysicsScheduler* scheduler, int workerCount) {
    *scheduler = (PhysicsScheduler){0};

    int cores = SDL_GetNumLogicalCPUCores();

    if (cores < 1)
        cores = 1;

    if (workerCount <= 0)
        workerCount = cores;

    if (workerCount > B3_MAX_WORKERS)
        workerCount = B3_MAX_WORKERS;

    if (workerCount < 1)
        workerCount = 1;

    scheduler->workerCount = workerCount;

    scheduler->mutex = SDL_CreateMutex();
    scheduler->condition = SDL_CreateCondition();

    if (!scheduler->mutex || !scheduler->condition)
        goto fail;

    // The calling thread participates in task execution.
    // Only create the remaining background workers here.
    scheduler->threadCount = workerCount;

    if (scheduler->threadCount > 0)
    {
        scheduler->threads = calloc(
            scheduler->threadCount,
            sizeof(SDL_Thread*)
        );

        if (!scheduler->threads)
            goto fail;

        for (int i = 0; i < scheduler->threadCount; ++i)
        {
            scheduler->threads[i] = SDL_CreateThread(
                physicsWorkerMain,
                "Box3D worker",
                scheduler
            );

            if (!scheduler->threads[i])
            {
                scheduler->threadCount = i;
                goto fail;
            }
        }
    }

    return true;

fail:
    physicsSchedulerShutdown(scheduler);
    return false;
}


bool physicsInit() {
    if (physicsInitialized)
        return true;

    b3WorldDef worldDef = b3DefaultWorldDef();

    worldDef.gravity = (b3Vec3){ 0.0f, -11.43f, 0.0f };

    if (!physicsSchedulerInit(&PhysicsSchedulerManager, 4))
        return false;

    worldDef.workerCount = PhysicsSchedulerManager.workerCount;

    worldDef.enqueueTask = physicsEnqueueTask;
    worldDef.finishTask = physicsFinishTask;

    worldDef.userTaskContext = &PhysicsSchedulerManager;

    physicsWorld = b3CreateWorld(&worldDef);

    if (!b3World_IsValid(physicsWorld))
    {
        physicsWorld = b3_nullWorldId;
        return false;
    }

    physicsAccumulator = 0.0f;
    physicsInitialized = true;

    portalSystemInit(&portalSystem);
    b3World_SetPreSolveCallback(
        physicsWorld,
        physicsPortalPreSolve,
        &portalSystem
    );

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

        portalProcessPhysics(&portalSystem);

        physicsAccumulator -= PHYSICS_TIMESTEP;
        steps++;
    }
    physCounter = b3World_GetCounters(physicsWorld);
    physProf = b3World_GetProfile(physicsWorld);
}

void physicsDestroy() {
    if (!physicsInitialized)
        return;

    portalSystemDestroy(&portalSystem);

    b3DestroyWorld(physicsWorld);

    physicsWorld = b3_nullWorldId;
    physicsAccumulator = 0.0f;
    physicsInitialized = false;

    physicsSchedulerShutdown(&PhysicsSchedulerManager);
}

static b3BodyId createDynamicBody(b3Pos position, float density) {
    if (!physicsInitialized || !(density > 0.0f))
        return b3_nullBodyId;

    b3BodyDef bodyDef = b3DefaultBodyDef();

    bodyDef.type = b3_dynamicBody;
    bodyDef.position = position;

    b3BodyId bodyId = b3CreateBody(physicsWorld, &bodyDef);

    if (b3Body_IsValid(bodyId)) {
        portalTrackBody(&portalSystem, bodyId);
    }

    return bodyId;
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
    shapeDef.enablePreSolveEvents = true;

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
    shapeDef.enablePreSolveEvents = true;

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
    shapeDef.enablePreSolveEvents = true;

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

    portalUntrackBody(&portalSystem, bodyId);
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

b3BodyId physicsCreateStaticMesh(
    b3Pos position,
    const void *vertices,
    size_t vertexStride,
    const int32_t *indices,
    int vertexCount,
    int triangleCount,
    b3MeshData **meshDataOut
) {
    if (meshDataOut)
        *meshDataOut = NULL;

    if (!physicsInitialized ||
        !vertices ||
        !indices ||
        !meshDataOut ||
        vertexCount < 3 ||
        triangleCount < 1 ||
        vertexStride < sizeof(b3Vec3) ||
        vertexStride > INT_MAX)
        return b3_nullBodyId;

    b3MeshDef meshDef = {0};

    meshDef.vertices = (b3Vec3 *)vertices;
    meshDef.stride = (int)vertexStride;
    meshDef.indices = (int32_t *)indices;
    meshDef.vertexCount = vertexCount;
    meshDef.triangleCount = triangleCount;

    meshDef.weldVertices = true;
    meshDef.identifyEdges = true;

    b3MeshData *meshData = b3CreateMesh(
        &meshDef,
        NULL,
        0
    );

    if (!meshData)
        return b3_nullBodyId;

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

    *meshDataOut = meshData;

    return bodyId;
}

void physicsDestroyStaticMesh(b3BodyId bodyId, b3MeshData *meshData) {
    if (meshData)
        b3DestroyMesh(meshData);
    if (b3Body_IsValid(bodyId))
        b3DestroyBody(bodyId);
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
        shapeDef.enablePreSolveEvents = true;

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
        shapeDef.enablePreSolveEvents = true;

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
        shapeDef.enablePreSolveEvents = true;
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
        shapeDef.enablePreSolveEvents = true;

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