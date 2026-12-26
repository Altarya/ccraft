#include "worldWorldRenderer.h"

#include "portal_renderer.h"
#include "scene.h"
#include "voxelWorld.h"
#include "district.h"
#include "corner.h"
#include "assembly.h"
#include "voxel_atlas.h"
#include "portal.h"
#include "camera.h"
#include "renderer.h"

// --------------------------------------------------
// Rendering helpers
// --------------------------------------------------

typedef struct {
    District *district;
    Corner *corner;

    vec3 position;
    float distanceSquared;
} CornerRenderItem;

static int compareCornerRenderItems(
    const void *a,
    const void *b
) {
    const CornerRenderItem *left = a;
    const CornerRenderItem *right = b;

    if (left->distanceSquared < right->distanceSquared)
        return -1;

    if (left->distanceSquared > right->distanceSquared)
        return 1;

    return 0;
}

static const int visibilityOppositeFace[6] = {
    1, 0, 3, 2, 5, 4
};

static bool cornerInFrustum(
    const struct Camera *renderCamera,
    const vec3 position
) {
    if (!renderCamera)
        return false;

    const float halfSize = CORNER_SIZE * 0.5f;

    const float centerX = position[0] + halfSize;
    const float centerY = position[1] + halfSize;
    const float centerZ = position[2] + halfSize;

    for (int i = 0; i < 6; ++i) {
        const float *plane = renderCamera->frustum[i];

        const float distance =
            plane[0] * centerX +
            plane[1] * centerY +
            plane[2] * centerZ +
            plane[3];

        const float radius = halfSize * (
            fabsf(plane[0]) +
            fabsf(plane[1]) +
            fabsf(plane[2])
        );

        if (distance + radius < 0.0f)
            return false;
    }

    return true;
}

static void getCornerWorldPosition(
    const District *district,
    const Corner *corner,
    vec3 position
) {
    position[0] = (float)(
        district->x * DISTRICT_SIZE +
        corner->x * CORNER_SIZE
    );

    position[1] = (float)(
        district->y * DISTRICT_SIZE +
        corner->y * CORNER_SIZE
    );

    position[2] = (float)(
        district->z * DISTRICT_SIZE +
        corner->z * CORNER_SIZE
    );
}

typedef struct {
    Corner *corner;

    int64_t x;
    int64_t y;
    int64_t z;
} CornerVisibilityNode;

static const int visibilityDirections[6][3] = {
    { -1,  0,  0 },
    {  1,  0,  0 },
    {  0, -1,  0 },
    {  0,  1,  0 },
    {  0,  0, -1 },
    {  0,  0,  1 }
};

static const uint8_t visibilityFaceBits[6] = {
    1u << 0,
    1u << 1,
    1u << 2,
    1u << 3,
    1u << 4,
    1u << 5
};

static const uint8_t visibilityOppositeFaceBits[6] = {
    1u << 1,
    1u << 0,
    1u << 3,
    1u << 2,
    1u << 5,
    1u << 4
};

static int64_t worldToCornerCoordinate(float position)
{
    return (int64_t)floor(
        (double)position / (double)CORNER_SIZE
    );
}

static size_t visibilityGridIndex(
    int64_t x,
    int64_t y,
    int64_t z,
    int64_t minX,
    int64_t minY,
    int64_t minZ,
    size_t sizeX,
    size_t sizeY
) {
    const size_t localX = (size_t)(x - minX);
    const size_t localY = (size_t)(y - minY);
    const size_t localZ = (size_t)(z - minZ);

    return (localZ * sizeY + localY) * sizeX + localX;
}

static void worldRendererSetAllCornersVisible(void)
{
    for (c_each(it, DistrictMap, theWorld.districts)) {
        District *district = it.ref->second;

        for (c_each(cit, CornerMap, district->corners)) {
            Corner *corner = cit.ref->second;

            if (corner)
                corner->occlusionVisible = true;
        }
    }
}

static void worldRendererUpdateOcclusion(
    const struct Camera *renderCamera
) {
    if (!renderCamera) {
        worldRendererSetAllCornersVisible();
        return;
    }

    size_t cornerCount = 0;

    int64_t minX = worldToCornerCoordinate(
        renderCamera->position[0]
    );

    int64_t minY = worldToCornerCoordinate(
        renderCamera->position[1]
    );

    int64_t minZ = worldToCornerCoordinate(
        renderCamera->position[2]
    );

    int64_t maxX = minX;
    int64_t maxY = minY;
    int64_t maxZ = minZ;

    /*
     * First pass: count corners and find the grid bounds.
     */
    for (c_each(it, DistrictMap, theWorld.districts)) {
        District *district = it.ref->second;

        for (c_each(cit, CornerMap, district->corners)) {
            Corner *corner = cit.ref->second;

            if (!corner)
                continue;

            const int64_t x =
                district->x * DISTRICT_CORNER_COUNT + corner->x;

            const int64_t y =
                district->y * DISTRICT_CORNER_COUNT + corner->y;

            const int64_t z =
                district->z * DISTRICT_CORNER_COUNT + corner->z;

            if (x < minX) minX = x;
            if (y < minY) minY = y;
            if (z < minZ) minZ = z;

            if (x > maxX) maxX = x;
            if (y > maxY) maxY = y;
            if (z > maxZ) maxZ = z;

            ++cornerCount;
        }
    }

    if (cornerCount == 0)
        return;

    if (cornerCount > INT32_MAX) {
        worldRendererSetAllCornersVisible();
        return;
    }

    const size_t sizeX = (size_t)(maxX - minX + 1);
    const size_t sizeY = (size_t)(maxY - minY + 1);
    const size_t sizeZ = (size_t)(maxZ - minZ + 1);

    if (
        sizeX == 0 ||
        sizeY == 0 ||
        sizeZ == 0 ||
        sizeX > SIZE_MAX / sizeY ||
        sizeX * sizeY > SIZE_MAX / sizeZ
    ) {
        worldRendererSetAllCornersVisible();
        return;
    }

    const size_t gridVolume = sizeX * sizeY * sizeZ;

    if (gridVolume > 1024u * 1024u) {
        worldRendererSetAllCornersVisible();
        return;
    }

    CornerVisibilityNode *nodes = SDL_malloc(
        cornerCount * sizeof(*nodes)
    );

    int32_t *nodeAt = SDL_malloc(
        gridVolume * sizeof(*nodeAt)
    );

    if (
        gridVolume > SIZE_MAX / 7 ||
        gridVolume * 7 > UINT32_MAX
    ) {
        SDL_free(nodes);
        SDL_free(nodeAt);
        worldRendererSetAllCornersVisible();
        return;
    }

    const size_t stateCount = gridVolume * 7;

    uint8_t *visited = SDL_calloc(
        stateCount,
        sizeof(*visited)
    );

    uint32_t *queue = SDL_malloc(
        stateCount * sizeof(*queue)
    );

    for (size_t i = 0; i < gridVolume; ++i)
        nodeAt[i] = -1;

    /*
     * Second pass: create the corner lookup grid.
     */
    size_t nodeCount = 0;

    for (c_each(it, DistrictMap, theWorld.districts)) {
        District *district = it.ref->second;

        for (c_each(cit, CornerMap, district->corners)) {
            Corner *corner = cit.ref->second;

            if (!corner)
                continue;

            if (!corner->visibilityCacheValid)
                voxelCornerUpdateVisibilityCache(corner);

            corner->occlusionVisible = false;

            const int64_t x =
                district->x * DISTRICT_CORNER_COUNT + corner->x;

            const int64_t y =
                district->y * DISTRICT_CORNER_COUNT + corner->y;

            const int64_t z =
                district->z * DISTRICT_CORNER_COUNT + corner->z;

            const size_t index = visibilityGridIndex(
                x, y, z,
                minX, minY, minZ,
                sizeX, sizeY
            );

            nodes[nodeCount] = (CornerVisibilityNode) {
                .corner = corner,
                .x = x,
                .y = y,
                .z = z
            };

            nodeAt[index] = (int32_t)nodeCount;
            ++nodeCount;
        }
    }

    /*
    * Camera's containing corner is the flood-fill origin.
    */
    const int64_t cameraX = worldToCornerCoordinate(
        renderCamera->position[0]
    );

    const int64_t cameraY = worldToCornerCoordinate(
        renderCamera->position[1]
    );

    const int64_t cameraZ = worldToCornerCoordinate(
        renderCamera->position[2]
    );

    const size_t startIndex = visibilityGridIndex(
        cameraX, cameraY, cameraZ,
        minX, minY, minZ,
        sizeX, sizeY
    );

    size_t queueRead = 0;
    size_t queueWrite = 0;

    const uint32_t startState =
        (uint32_t)(startIndex * 7 + 6);

    queue[queueWrite++] = startState;
    visited[startState] = 1;

    while (queueRead < queueWrite) {
        const uint32_t state = queue[queueRead++];

        const size_t currentIndex = state / 7;
        const int entryFace = state % 7;

        const int32_t currentNode = nodeAt[currentIndex];

        Corner *currentCorner = currentNode >= 0
            ? nodes[currentNode].corner
            : NULL;

        if (currentCorner)
            currentCorner->occlusionVisible = true;

        const size_t localX = currentIndex % sizeX;
        const size_t localY = (currentIndex / sizeX) % sizeY;
        const size_t localZ = currentIndex / (sizeX * sizeY);

        const int64_t x = minX + (int64_t)localX;
        const int64_t y = minY + (int64_t)localY;
        const int64_t z = minZ + (int64_t)localZ;

        for (int direction = 0; direction < 6; ++direction) {
            /*
            * Once inside a loaded corner, only traverse exits
            * connected to the face through which we entered.
            *
            * The camera's starting corner is unrestricted.
            * Missing corners are also unrestricted.
            */
            if (
                currentCorner &&
                entryFace < 6 &&
                !(currentCorner->visibilityConnections[entryFace] &
                    visibilityFaceBits[direction])
            ) {
                continue;
            }

            const int64_t nextX =
                x + visibilityDirections[direction][0];

            const int64_t nextY =
                y + visibilityDirections[direction][1];

            const int64_t nextZ =
                z + visibilityDirections[direction][2];

            if (
                nextX < minX || nextX > maxX ||
                nextY < minY || nextY > maxY ||
                nextZ < minZ || nextZ > maxZ
            ) {
                continue;
            }

            const size_t nextIndex = visibilityGridIndex(
                nextX, nextY, nextZ,
                minX, minY, minZ,
                sizeX, sizeY
            );

            /*
            * The destination's entry face is the opposite
            * of the direction we are travelling.
            */
            const int nextEntryFace =
                visibilityOppositeFace[direction];

            const uint32_t nextState =
                (uint32_t)(nextIndex * 7 + nextEntryFace);

            if (visited[nextState])
                continue;

            visited[nextState] = 1;
            queue[queueWrite++] = nextState;
        }
    }


    SDL_free(nodes);
    SDL_free(nodeAt);
    SDL_free(visited);
    SDL_free(queue);
}

static void worldRendererPollOcclusionQueries(void)
{
    for (c_each(it, DistrictMap, theWorld.districts)) {
        District *district = it.ref->second;

        for (c_each(cit, CornerMap, district->corners)) {
            Corner *corner = cit.ref->second;

            if (!corner)
                continue;

            if (corner->occlusionQuery.idx == UINT16_MAX) {
                corner->occlusionQueryVisible = true;
                corner->occlusionInvisibleFrames = 0;
                continue;
            }

            if (!corner->occlusionQuerySubmitted)
                continue;

            bgfx_occlusion_query_result_t result =
                bgfx_get_result(corner->occlusionQuery, NULL);

            /*
             * Keep the previous visibility while waiting.
             * Do not turn pending queries into visible corners.
             */
            if (result == BGFX_OCCLUSION_QUERY_RESULT_NORESULT)
                continue;

            corner->occlusionQuerySubmitted = false;

            if (result == BGFX_OCCLUSION_QUERY_RESULT_VISIBLE) {
                corner->occlusionInvisibleFrames = 0;
                corner->occlusionQueryVisible = true;
            }
            else {
                /*
                 * Require two consecutive invisible results.
                 * This prevents a single stale result from making
                 * corners disappear while the camera is moving.
                 */
                if (corner->occlusionInvisibleFrames < 2)
                    corner->occlusionInvisibleFrames++;

                corner->occlusionQueryVisible =
                    corner->occlusionInvisibleFrames < 2;
            }
        }
    }
}

static bool worldRendererSubmitCornerOcclusionQuery(
    District *district,
    Corner *corner,
    bgfx_view_id_t view,
    const struct Camera *renderCamera
) {
    if (!district || !corner || !renderCamera)
        return true;

    /*
     * Never query the corner containing the camera.
     */
    const int64_t cameraX = worldToCornerCoordinate(
        renderCamera->position[0]
    );

    const int64_t cameraY = worldToCornerCoordinate(
        renderCamera->position[1]
    );

    const int64_t cameraZ = worldToCornerCoordinate(
        renderCamera->position[2]
    );

    const int64_t cornerX =
        district->x * DISTRICT_CORNER_COUNT + corner->x;

    const int64_t cornerY =
        district->y * DISTRICT_CORNER_COUNT + corner->y;

    const int64_t cornerZ =
        district->z * DISTRICT_CORNER_COUNT + corner->z;

    if (
        cornerX == cameraX &&
        cornerY == cameraY &&
        cornerZ == cameraZ
    ) {
        corner->occlusionQueryVisible = true;
        corner->occlusionInvisibleFrames = 0;
        return true;
    }

    if (corner->occlusionQuerySubmitted)
        return corner->occlusionQueryVisible;

    if (corner->occlusionQuery.idx == UINT16_MAX) {
        corner->occlusionQuery = bgfx_create_occlusion_query();

        if (corner->occlusionQuery.idx == UINT16_MAX) {
            corner->occlusionQueryVisible = true;
            return true;
        }
    }

    vec3 position;
    getCornerWorldPosition(district, corner, position);

    /*
     * Slightly expand the proxy to avoid coplanar depth
     * comparisons against terrain on the corner boundaries.
     */
    const float halfSize = CORNER_SIZE * 0.5f;

    vec3 center = {
        position[0] + halfSize,
        position[1] + halfSize,
        position[2] + halfSize
    };

    vec3 rotation = {
        0.0f, 0.0f, 0.0f
    };

    vec3 scale = {
        CORNER_SIZE + 0.02f,
        CORNER_SIZE + 0.02f,
        CORNER_SIZE + 0.02f
    };

    mat4 transform;

    transformMesh(
        transform,
        center,
        rotation,
        scale
    );

    if (!rendererDrawOcclusionProxy(
        view,
        corner->occlusionQuery,
        transform
    )) {
        corner->occlusionQueryVisible = true;
        return true;
    }

    corner->occlusionQuerySubmitted = true;

    return corner->occlusionQueryVisible;
}

static void worldRendererRenderOpaqueCorners(
    bgfx_view_id_t view,
    const struct Camera *renderCamera,
    const vec3 rotation,
    const vec3 scale
) {
    size_t count = 0;

    /*
     * First count the corners that could contribute geometry.
     */
    for (c_each(it, DistrictMap, theWorld.districts)) {
        District *district = it.ref->second;

        for (c_each(cit, CornerMap, district->corners)) {
            Corner *corner = cit.ref->second;

            if (!corner || !corner->occlusionVisible)
                continue;

            if (
                corner->opaqueGpuMesh.indexCount == 0 &&
                corner->translucentGpuMesh.indexCount == 0 &&
                corner->fluidGpuMesh.indexCount == 0
            ) {
                continue;
            }

            vec3 position;
            getCornerWorldPosition(district, corner, position);

            if (!cornerInFrustum(renderCamera, position))
                continue;

            count++;
        }
    }

    if (count == 0)
        return;

    CornerRenderItem *items = SDL_malloc(
        count * sizeof(*items)
    );

    /*
     * Allocation failure must not make terrain disappear.
     * Fall back to drawing everything without query culling.
     */
    if (!items) {
        for (c_each(it, DistrictMap, theWorld.districts)) {
            District *district = it.ref->second;

            for (c_each(cit, CornerMap, district->corners)) {
                Corner *corner = cit.ref->second;

                if (
                    !corner ||
                    !corner->occlusionVisible ||
                    corner->opaqueGpuMesh.indexCount == 0
                ) {
                    continue;
                }

                vec3 position;
                getCornerWorldPosition(district, corner, position);

                if (!cornerInFrustum(renderCamera, position))
                    continue;

                corner->occlusionQueryVisible = true;

                mat4 transform;
                transformMesh(
                    transform,
                    position,
                    (float*)rotation,
                    (float*)scale
                );

                rendererDrawMesh(
                    &corner->opaqueGpuMesh,
                    basicProgram,
                    view,
                    transform,
                    voxelAtlasGetTexture()
                );
            }
        }

        return;
    }

    /*
     * Collect the renderable corners and calculate their
     * distance from the camera.
     */
    size_t index = 0;

    for (c_each(it, DistrictMap, theWorld.districts)) {
        District *district = it.ref->second;

        for (c_each(cit, CornerMap, district->corners)) {
            Corner *corner = cit.ref->second;

            if (!corner || !corner->occlusionVisible)
                continue;

            if (
                corner->opaqueGpuMesh.indexCount == 0 &&
                corner->translucentGpuMesh.indexCount == 0 &&
                corner->fluidGpuMesh.indexCount == 0
            ) {
                continue;
            }

            vec3 position;
            getCornerWorldPosition(district, corner, position);

            if (!cornerInFrustum(renderCamera, position))
                continue;

            CornerRenderItem *item = &items[index++];

            item->district = district;
            item->corner = corner;
            glm_vec3_copy(position, item->position);

            const float dx =
                position[0] + CORNER_SIZE * 0.5f -
                renderCamera->position[0];

            const float dy =
                position[1] + CORNER_SIZE * 0.5f -
                renderCamera->position[1];

            const float dz =
                position[2] + CORNER_SIZE * 0.5f -
                renderCamera->position[2];

            item->distanceSquared =
                dx * dx + dy * dy + dz * dz;
        }
    }

    /*
     * The closest corners must be submitted first.
     * Their opaque geometry then populates the depth buffer
     * before queries are issued for farther corners.
     */
    qsort(
        items,
        index,
        sizeof(*items),
        compareCornerRenderItems
    );

    mat4 transform;

    for (size_t i = 0; i < index; ++i) {
        CornerRenderItem *item = &items[i];

        Corner *corner = item->corner;

        /*
         * Query BEFORE drawing this corner's own geometry.
         * Otherwise its own mesh could occlude its proxy.
         */
        if (
            view == GAME_VIEW &&
            !worldRendererSubmitCornerOcclusionQuery(
                item->district,
                corner,
                view,
                renderCamera
            )
        ) {
            continue;
        }

        if (corner->opaqueGpuMesh.indexCount == 0)
            continue;

        transformMesh(
            transform,
            item->position,
            (float*)rotation,
            (float*)scale
        );

        rendererDrawMesh(
            &corner->opaqueGpuMesh,
            basicProgram,
            view,
            transform,
            voxelAtlasGetTexture()
        );
    }

    SDL_free(items);
}

/*
 * Returns a conservative bounding sphere radius for an assembly.
 * Each block is bounded by its complete 1x1x1 local cell.
 */
static float voxelAssemblyBoundingRadius(
    const VoxelAssembly *assembly
) {
    if (!assembly)
        return 0.0f;

    double maxDistanceSquared = 0.0;
    bool foundBlock = false;

    for (c_each(it, AssemblyBlockMap, assembly->blocks)) {
        const AssemblyBlockKey *key = &it.ref->first;

        double x[2] = {
            (double)key->x,
            (double)key->x + 1.0
        };

        double y[2] = {
            (double)key->y,
            (double)key->y + 1.0
        };

        double z[2] = {
            (double)key->z,
            (double)key->z + 1.0
        };

        for (int ix = 0; ix < 2; ++ix) {
            for (int iy = 0; iy < 2; ++iy) {
                for (int iz = 0; iz < 2; ++iz) {
                    double distanceSquared =
                        x[ix] * x[ix] +
                        y[iy] * y[iy] +
                        z[iz] * z[iz];

                    if (distanceSquared > maxDistanceSquared)
                        maxDistanceSquared = distanceSquared;
                }
            }
        }

        foundBlock = true;
    }

    if (!foundBlock)
        return 0.0f;

    float radius = (float)sqrt(maxDistanceSquared);

    return isfinite(radius) ? radius : 0.0f;
}

static void renderVoxelAssembly(
    const VoxelAssembly *assembly,
    bgfx_view_id_t view,
    const struct Camera *renderCamera
) {
    if (
        !assembly ||
        (
            assembly->mesh.opaque.indexCount == 0 &&
            assembly->mesh.translucent.indexCount == 0
        )
    )
        return;

    if (!b3Body_IsValid(assembly->physicsBody))
        return;

    b3WorldTransform bodyTransform;

    if (!physicsGetBodyTransform(
        assembly->physicsBody,
        &bodyTransform
    )) {
        return;
    }

    vec3 position = {
        (float)bodyTransform.p.x,
        (float)bodyTransform.p.y,
        (float)bodyTransform.p.z
    };

    if (!cornerInFrustum(renderCamera, position))
        return;

    versor rotation = {
        bodyTransform.q.v.x,
        bodyTransform.q.v.y,
        bodyTransform.q.v.z,
        bodyTransform.q.s
    };

    mat4 transform;

    glm_quat_mat4(rotation, transform);

    transform[3][0] = (float)bodyTransform.p.x;
    transform[3][1] = (float)bodyTransform.p.y;
    transform[3][2] = (float)bodyTransform.p.z;

    portalRendererRegisterRenderable(
        assembly->physicsBody,
        &assembly->opaqueGpuMesh,
        &assembly->translucentGpuMesh,
        voxelAtlasGetTexture(),
        voxelAssemblyBoundingRadius(assembly)
    );

    const GPUTexture *atlas = voxelAtlasGetTexture();

    float clipPlane[4];

    bool clippedEnteringObject =
        view == GAME_VIEW &&
        portalRendererGetEnteringObjectClipPlane(
            assembly->physicsBody,
            voxelAssemblyBoundingRadius(assembly),
            clipPlane
        );

    if (clippedEnteringObject)
        rendererSetPortalClipPlane(true, clipPlane);

    rendererDrawMesh(
        &assembly->opaqueGpuMesh,
        basicProgram,
        view,
        transform,
        atlas
    );

    rendererDrawMeshTranslucent(
        &assembly->translucentGpuMesh,
        basicProgram,
        view,
        transform,
        atlas
    );

    if (clippedEnteringObject)
        rendererSetPortalClipPlane(false, NULL);
}

void worldRendererRender(
    bgfx_view_id_t view,
    const struct Camera *renderCamera
) {
    if (!theWorldInitialized || !renderCamera)
        return;

    if (view == GAME_VIEW)
        bgfx_set_view_mode(view, BGFX_VIEW_MODE_SEQUENTIAL);

    worldRendererUpdateOcclusion(renderCamera);

    if (view == GAME_VIEW)
        worldRendererPollOcclusionQueries();

    /* Render moving voxel assemblies. */
    for (c_each(it, AssemblyMap, theWorld.assemblies)) {
        VoxelAssembly *assembly = it.ref->second;

        renderVoxelAssembly(
            assembly,
            view,
            renderCamera
        );
    }

    vec3 rotation = { 0.0f, 0.0f, 0.0f };
    vec3 scale = { 1.0f, 1.0f, 1.0f };

    mat4 transform;

    /* Opaque geometry. */
    worldRendererRenderOpaqueCorners(
        view,
        renderCamera,
        rotation,
        scale
    );

    /* Translucent geometry. */
    for (c_each(it, DistrictMap, theWorld.districts)) {
        District *district = it.ref->second;

        for (c_each(cit, CornerMap, district->corners)) {
            Corner *corner = cit.ref->second;

            if (
                !corner ||
                !corner->occlusionVisible ||
                (view == GAME_VIEW && !corner->occlusionQueryVisible) ||
                corner->translucentGpuMesh.indexCount == 0
            ) {
                continue;
            }

            vec3 position;

            getCornerWorldPosition(
                district,
                corner,
                position
            );

            if (!cornerInFrustum(renderCamera, position))
                continue;

            transformMesh(
                transform,
                position,
                rotation,
                scale
            );

            rendererDrawMeshTranslucent(
                &corner->translucentGpuMesh,
                basicProgram,
                view,
                transform,
                voxelAtlasGetTexture()
            );
        }
    }

    /* Fluids. */
    for (c_each(it, DistrictMap, theWorld.districts)) {
        District *district = it.ref->second;

        for (c_each(cit, CornerMap, district->corners)) {
            Corner *corner = cit.ref->second;

            if (
                !corner ||
                !corner->occlusionVisible ||
                (view == GAME_VIEW && !corner->occlusionQueryVisible) ||
                corner->fluidGpuMesh.indexCount == 0
            ) {
                continue;
            }

            vec3 position;

            getCornerWorldPosition(
                district,
                corner,
                position
            );

            if (!cornerInFrustum(renderCamera, position))
                continue;

            transformMesh(
                transform,
                position,
                rotation,
                scale
            );

            rendererDrawMeshTranslucent(
                &corner->fluidGpuMesh,
                basicProgram,
                view,
                transform,
                voxelAtlasGetTexture()
            );
        }
    }
}