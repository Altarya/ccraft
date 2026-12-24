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
    for (c_each(it, DistrictMap, theWorld.districts)) {
        District *district = it.ref->second;

        for (c_each(cit, CornerMap, district->corners)) {
            Corner *corner = cit.ref->second;

            if (!corner || corner->opaqueGpuMesh.indexCount == 0)
                continue;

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

            rendererDrawMesh(
                &corner->opaqueGpuMesh,
                basicProgram,
                view,
                transform,
                voxelAtlasGetTexture()
            );
        }
    }

    /* Translucent geometry. */
    for (c_each(it, DistrictMap, theWorld.districts)) {
        District *district = it.ref->second;

        for (c_each(cit, CornerMap, district->corners)) {
            Corner *corner = cit.ref->second;

            if (!corner || corner->translucentGpuMesh.indexCount == 0)
                continue;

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

            if (!corner || corner->fluidGpuMesh.indexCount == 0)
                continue;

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