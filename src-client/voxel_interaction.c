#include "voxel_interaction.h"

#include "camera.h"
#include "player.h"
#include "physics.h"
#include "voxelWorld.h"
#include "assembly.h"
#include "voxel_geometry.h"
#include "terrain.h"

int selectedBlockType = 1;
int selectedBlockWidth = BLOCK_MAX_DIMENSION;
int selectedBlockHeight = BLOCK_MAX_DIMENSION;
int selectedBlockDepth = BLOCK_MAX_DIMENSION;
int selectedBlockShape = BLOCK_SHAPE_CUBE;

#define BLOCK_INTERACTION_RANGE 8.0f

static BlockRotation getPlacementRotation(
    const VoxelRayHit *hit
) {
    /*
     * Camera direction points away from the player.
     * Use the opposite direction to orient shapes toward them.
     */
    float towardPlayerX = -camera.direction[0];
    float towardPlayerZ = -camera.direction[2];

    BlockRotation rotation;

    /*
     * Choose the nearest horizontal cardinal direction.
     */
    if (fabsf(towardPlayerX) >= fabsf(towardPlayerZ)) {
        rotation = towardPlayerX >= 0.0f
            ? BLOCK_ROT_180
            : BLOCK_ROT_0;
    }
    else {
        rotation = towardPlayerZ >= 0.0f
            ? BLOCK_ROT_270
            : BLOCK_ROT_90;
    }

    if (hit && hit->hit && (
        selectedBlockShape == BLOCK_SHAPE_RAMP ||
        selectedBlockShape == BLOCK_SHAPE_CORNER_SLOPE) &&
        (hit->normalX != 0 || hit->normalZ != 0)
    ) {
        int highX = -hit->normalX;
        int highZ = -hit->normalZ;

        if (abs(highX) >= abs(highZ)) {
            rotation = highX >= 0
                ? BLOCK_ROT_0
                : BLOCK_ROT_180;
        }
        else {
            rotation = highZ >= 0
                ? BLOCK_ROT_90
                : BLOCK_ROT_270;
        }
    }

    return rotation;
}

static Block getSelectedBlock(const VoxelRayHit *hit) {
    Block block = voxelBlockCreate(
        (uint8_t)selectedBlockType
    );

    block.shape = (uint8_t)selectedBlockShape;

    block.width = (uint8_t)selectedBlockWidth;
    block.height = (uint8_t)selectedBlockHeight;
    block.depth = (uint8_t)selectedBlockDepth;

    if (block.shape != BLOCK_SHAPE_CUBE) {
        block.rotation = (uint8_t)getPlacementRotation(hit);
    }

    return block;
}

// --------------------------------------------------
// Voxel raycasting
// --------------------------------------------------

static bool rayTriangleIntersection(
    const vec3 origin,
    const vec3 direction,
    const vec3 a,
    const vec3 b,
    const vec3 c,
    float *outDistance
) {
    const float epsilon = 0.000001f;

    vec3 edge1, edge2;
    glm_vec3_sub(b, a, edge1);
    glm_vec3_sub(c, a, edge2);

    vec3 p;
    glm_vec3_cross(direction, edge2, p);

    const float determinant = glm_vec3_dot(edge1, p);

    if (fabsf(determinant) < epsilon)
        return false;

    const float inverseDeterminant = 1.0f / determinant;

    vec3 t;
    glm_vec3_sub(origin, a, t);

    const float u = glm_vec3_dot(t, p) * inverseDeterminant;

    if (u < 0.0f || u > 1.0f)
        return false;

    vec3 q;
    glm_vec3_cross(t, edge1, q);

    const float v = glm_vec3_dot(direction, q) * inverseDeterminant;

    if (v < 0.0f || u + v > 1.0f)
        return false;

    const float distance =
        glm_vec3_dot(edge2, q) * inverseDeterminant;

    if (distance < 0.0f)
        return false;

    *outDistance = distance;

    return true;
}

static void setDominantNormal(VoxelRayHit *hit) {
    const float x = fabsf(hit->hitNormal[0]);
    const float y = fabsf(hit->hitNormal[1]);
    const float z = fabsf(hit->hitNormal[2]);

    hit->normalX = 0;
    hit->normalY = 0;
    hit->normalZ = 0;

    if (x >= y && x >= z) {
        hit->normalX = hit->hitNormal[0] >= 0.0f ? 1 : -1;
    }
    else if (y >= x && y >= z) {
        hit->normalY = hit->hitNormal[1] >= 0.0f ? 1 : -1;
    }
    else {
        hit->normalZ = hit->hitNormal[2] >= 0.0f ? 1 : -1;
    }
}

static bool raycastVoxelGrid(
    vec3 origin,
    vec3 direction,
    float maxDistance,
    Block (*getBlock)(
        int64_t,
        int64_t,
        int64_t,
        void *
    ),
    void *context,
    VoxelRayHit *outHit
) {
    if (!getBlock || !outHit)
        return false;

    int64_t x = (int64_t)floorf(origin[0]);
    int64_t y = (int64_t)floorf(origin[1]);
    int64_t z = (int64_t)floorf(origin[2]);

    const int stepX = direction[0] > 0.0f ? 1 : -1;
    const int stepY = direction[1] > 0.0f ? 1 : -1;
    const int stepZ = direction[2] > 0.0f ? 1 : -1;

    const float infinity = INFINITY;

    const float deltaX = direction[0] != 0.0f
        ? fabsf(1.0f / direction[0])
        : infinity;

    const float deltaY = direction[1] != 0.0f
        ? fabsf(1.0f / direction[1])
        : infinity;

    const float deltaZ = direction[2] != 0.0f
        ? fabsf(1.0f / direction[2])
        : infinity;

    float maxX = direction[0] > 0.0f
        ? ((float)x + 1.0f - origin[0]) * deltaX
        : direction[0] < 0.0f
            ? (origin[0] - (float)x) * deltaX
            : infinity;

    float maxY = direction[1] > 0.0f
        ? ((float)y + 1.0f - origin[1]) * deltaY
        : direction[1] < 0.0f
            ? (origin[1] - (float)y) * deltaY
            : infinity;

    float maxZ = direction[2] > 0.0f
        ? ((float)z + 1.0f - origin[2]) * deltaZ
        : direction[2] < 0.0f
            ? (origin[2] - (float)z) * deltaZ
            : infinity;

    float cellEntryDistance = 0.0f;

    while (cellEntryDistance <= maxDistance) {
        const Block block = getBlock(x, y, z, context);

        if (block.type != BLOCK_AIR) {
            VoxelGeometry geometry = {0};

            if (voxelBuildBlockGeometry(block, &geometry)) {
                float closestDistance = INFINITY;
                uint32_t closestTriangle = UINT32_MAX;

                vec3 localOrigin = {
                    origin[0] - (float)x,
                    origin[1] - (float)y,
                    origin[2] - (float)z
                };

                for (
                    uint32_t i = 0;
                    i + 2 < geometry.indexCount;
                    i += 3
                ) {
                    const uint32_t ia = geometry.indices[i];
                    const uint32_t ib = geometry.indices[i + 1];
                    const uint32_t ic = geometry.indices[i + 2];

                    const Vertex3D *va = &geometry.vertices[ia];
                    const Vertex3D *vb = &geometry.vertices[ib];
                    const Vertex3D *vc = &geometry.vertices[ic];

                    const vec3 a = { va->x, va->y, va->z };
                    const vec3 b = { vb->x, vb->y, vb->z };
                    const vec3 c = { vc->x, vc->y, vc->z };

                    float triangleDistance;

                    if (!rayTriangleIntersection(
                        localOrigin,
                        direction,
                        a,
                        b,
                        c,
                        &triangleDistance
                    )) {
                        continue;
                    }

                    /*
                     * Ignore intersections behind the current DDA cell.
                     * A small tolerance avoids rejecting shared boundaries.
                     */
                    if (
                        triangleDistance + 0.0001f <
                        cellEntryDistance
                    ) {
                        continue;
                    }

                    if (
                        triangleDistance > maxDistance ||
                        triangleDistance >= closestDistance
                    ) {
                        continue;
                    }

                    closestDistance = triangleDistance;
                    closestTriangle = i;
                }

                if (closestTriangle != UINT32_MAX) {
                    const uint32_t ia = geometry.indices[closestTriangle];
                    const uint32_t ib = geometry.indices[closestTriangle + 1];
                    const uint32_t ic = geometry.indices[closestTriangle + 2];

                    const Vertex3D *va = &geometry.vertices[ia];
                    const Vertex3D *vb = &geometry.vertices[ib];
                    const Vertex3D *vc = &geometry.vertices[ic];

                    const vec3 a = { va->x, va->y, va->z };
                    const vec3 b = { vb->x, vb->y, vb->z };
                    const vec3 c = { vc->x, vc->y, vc->z };

                    outHit->hit = true;
                    outHit->block = block;
                    outHit->blockType = (BlockType)block.type;

                    outHit->x = x;
                    outHit->y = y;
                    outHit->z = z;

                    outHit->distance = closestDistance;

                    outHit->hitPosition[0] =
                        localOrigin[0] + direction[0] * closestDistance;

                    outHit->hitPosition[1] =
                        localOrigin[1] + direction[1] * closestDistance;

                    outHit->hitPosition[2] =
                        localOrigin[2] + direction[2] * closestDistance;

                    outHit->hitTriangle[0][0] = va->x;
                    outHit->hitTriangle[0][1] = va->y;
                    outHit->hitTriangle[0][2] = va->z;

                    outHit->hitTriangle[1][0] = vb->x;
                    outHit->hitTriangle[1][1] = vb->y;
                    outHit->hitTriangle[1][2] = vb->z;

                    outHit->hitTriangle[2][0] = vc->x;
                    outHit->hitTriangle[2][1] = vc->y;
                    outHit->hitTriangle[2][2] = vc->z;

                    outHit->hitNormal[0] = va->nx + vb->nx + vc->nx;
                    outHit->hitNormal[1] = va->ny + vb->ny + vc->ny;
                    outHit->hitNormal[2] = va->nz + vb->nz + vc->nz;

                    if (glm_vec3_norm(outHit->hitNormal) < 0.00001f) {
                        vec3 edge1, edge2;

                        glm_vec3_sub(b, a, edge1);
                        glm_vec3_sub(c, a, edge2);

                        glm_vec3_cross(edge1, edge2, outHit->hitNormal);
                    }

                    glm_vec3_normalize(outHit->hitNormal);

                    setDominantNormal(outHit);

                    voxelGeometryDestroy(&geometry);
                    return true;
                }

                voxelGeometryDestroy(&geometry);
            }
        }

        if (maxX < maxY && maxX < maxZ) {
            cellEntryDistance = maxX;
            maxX += deltaX;
            x += stepX;
        }
        else if (maxY < maxZ) {
            cellEntryDistance = maxY;
            maxY += deltaY;
            y += stepY;
        }
        else {
            cellEntryDistance = maxZ;
            maxZ += deltaZ;
            z += stepZ;
        }
    }

    return false;
}

// --------------------------------------------------
// Raycast callbacks
// --------------------------------------------------

static Block terrainGetBlockCallback(
    int64_t x,
    int64_t y,
    int64_t z,
    void *context
) {
    (void)context;
    return terrainGetBlock(x, y, z);
}

static Block getAssemblyBlockCallback(
    int64_t x,
    int64_t y,
    int64_t z,
    void *context
) {
    const VoxelAssembly *assembly = context;

    return voxelAssemblyGetBlock(
        assembly,
        x,
        y,
        z
    );
}

// --------------------------------------------------
// World raycast
// --------------------------------------------------

bool voxelInteractionRaycast(VoxelRayHit *outHit) {
    if (!outHit)
        return false;

    memset(outHit, 0, sizeof(*outHit));

    outHit->distance = BLOCK_INTERACTION_RANGE;

    vec3 worldOrigin = {
        camera.position[0],
        camera.position[1],
        camera.position[2]
    };

    vec3 worldDirection = {
        camera.direction[0],
        camera.direction[1],
        camera.direction[2]
    };

    if (glm_vec3_norm(worldDirection) < 0.0001f)
        return false;

    glm_vec3_normalize(worldDirection);

    VoxelRayHit terrainHit = {0};

    if (raycastVoxelGrid(
        worldOrigin,
        worldDirection,
        BLOCK_INTERACTION_RANGE,
        terrainGetBlockCallback,
        NULL,
        &terrainHit
    )) {
        terrainHit.source = VOXEL_SOURCE_TERRAIN;
        *outHit = terrainHit;
    }

    for (c_each(it, AssemblyMap, theWorld.assemblies)) {
        VoxelAssembly *assembly = it.ref->second;

        if (!assembly || !b3Body_IsValid(assembly->physicsBody))
            continue;

        b3WorldTransform bodyTransform;

        if (!physicsGetBodyTransform(
            assembly->physicsBody,
            &bodyTransform
        )) {
            continue;
        }

        versor inverseRotation = {
            -bodyTransform.q.v.x,
            -bodyTransform.q.v.y,
            -bodyTransform.q.v.z,
             bodyTransform.q.s
        };

        vec3 relativeOrigin = {
            worldOrigin[0] - (float)bodyTransform.p.x,
            worldOrigin[1] - (float)bodyTransform.p.y,
            worldOrigin[2] - (float)bodyTransform.p.z
        };

        vec3 localOrigin;
        vec3 localDirection;

        glm_quat_rotatev(
            inverseRotation,
            relativeOrigin,
            localOrigin
        );

        glm_quat_rotatev(
            inverseRotation,
            worldDirection,
            localDirection
        );

        VoxelRayHit assemblyHit = {0};

        if (!raycastVoxelGrid(
            localOrigin,
            localDirection,
            BLOCK_INTERACTION_RANGE,
            getAssemblyBlockCallback,
            assembly,
            &assemblyHit
        )) {
            continue;
        }

        if (!outHit->hit ||
            assemblyHit.distance < outHit->distance) {
            assemblyHit.source = VOXEL_SOURCE_ASSEMBLY;
            assemblyHit.assemblyId = assembly->id;

            *outHit = assemblyHit;
        }
    }

    return outHit->hit;
}

// --------------------------------------------------
// Block breaking
// --------------------------------------------------

bool voxelInteractionBreak(const VoxelRayHit *hit) {
    if (!hit || !hit->hit)
        return false;

    if (hit->source == VOXEL_SOURCE_TERRAIN) {
        return terrainSetBlock(
            hit->x,
            hit->y,
            hit->z,
            voxelBlockCreate(BLOCK_AIR)
        );
    }

    if (hit->source == VOXEL_SOURCE_ASSEMBLY) {
        VoxelAssembly *assembly = voxelWorldFindAssembly(
            &theWorld,
            hit->assemblyId
        );

        if (!assembly)
            return false;

        if (!voxelAssemblyRemoveBlock(
            assembly,
            hit->x,
            hit->y,
            hit->z
        )) {
            return false;
        }

        if (AssemblyBlockMap_size(&assembly->blocks) == 0) {
            uint64_t id = assembly->id;

            //terrainRemoveIslandAssembly(id);

            return voxelWorldRemoveAssembly(
                &theWorld,
                id
            );
        }

        return voxelWorldRebuildDirtyAssemblies(&theWorld);
    }

    return false;
}

// --------------------------------------------------
// Block placement
// --------------------------------------------------

bool voxelInteractionPlace(
    const VoxelRayHit *hit,
    bool createAssembly
) {
    if (!hit || !hit->hit)
        return false;

    const size_t blockCount =
        voxelContentDefinitions.blockCount;

    if (
        selectedBlockType <= 0 ||
        (size_t)selectedBlockType >=
            blockCount + voxelContentDefinitions.fluidCount
    ) {
        return false;
    }

    if ((size_t)selectedBlockType >= blockCount) {
        if (createAssembly)
            return false;

        if (hit->source != VOXEL_SOURCE_TERRAIN)
            return false;

        uint8_t selectedFluid = (uint8_t)(
            (size_t)selectedBlockType - blockCount + 1
        );

        int64_t targetX = hit->x + hit->normalX;
        int64_t targetY = hit->y + hit->normalY;
        int64_t targetZ = hit->z + hit->normalZ;

        int64_t playerX = (int64_t)round(player.position.x);
        int64_t playerY = (int64_t)round(player.position.y);
        int64_t playerZ = (int64_t)round(player.position.z);

        if (
            playerX == targetX &&
            playerY == targetY &&
            playerZ == targetZ
        ) {
            return true;
        }

        return terrainSetFluid(
            targetX,
            targetY,
            targetZ,
            selectedFluid
        );
    }

    Block selectedBlock = getSelectedBlock(hit);

    int64_t targetX = hit->x + hit->normalX;
    int64_t targetY = hit->y + hit->normalY;
    int64_t targetZ = hit->z + hit->normalZ;

    int64_t playerX = (int64_t)round(player.position.x);
    int64_t playerY = (int64_t)round(player.position.y);
    int64_t playerZ = (int64_t)round(player.position.z);


    if (playerX == targetX
        && playerY == targetY
        && playerZ == targetZ
    ) {
        return true;
    }

    if (createAssembly) {
        vec3 assemblyPosition = {
            (float)targetX,
            (float)targetY,
            (float)targetZ
        };

        if (hit->source == VOXEL_SOURCE_ASSEMBLY) {
            VoxelAssembly *source = voxelWorldFindAssembly(
                &theWorld,
                hit->assemblyId
            );

            if (!source ||
                !b3Body_IsValid(source->physicsBody)) {
                return false;
            }

            b3WorldTransform bodyTransform;

            if (!physicsGetBodyTransform(
                source->physicsBody,
                &bodyTransform
            )) {
                return false;
            }

            versor rotation = {
                bodyTransform.q.v.x,
                bodyTransform.q.v.y,
                bodyTransform.q.v.z,
                bodyTransform.q.s
            };

            vec3 localCenter = {
                (float)targetX + 0.5f,
                (float)targetY + 0.5f,
                (float)targetZ + 0.5f
            };

            vec3 worldCenter;

            glm_quat_rotatev(
                rotation,
                localCenter,
                worldCenter
            );

            worldCenter[0] += (float)bodyTransform.p.x;
            worldCenter[1] += (float)bodyTransform.p.y;
            worldCenter[2] += (float)bodyTransform.p.z;

            assemblyPosition[0] = worldCenter[0] - 0.5f;
            assemblyPosition[1] = worldCenter[1] - 0.5f;
            assemblyPosition[2] = worldCenter[2] - 0.5f;
        }

        VoxelAssembly *assembly =
            voxelWorldCreateAssembly(&theWorld);

        if (!assembly)
            return false;

        assembly->position = (b3Pos) {
            assemblyPosition[0],
            assemblyPosition[1],
            assemblyPosition[2]
        };

        if (!voxelAssemblySetBlockShape(
            assembly,
            0,
            0,
            0,
            selectedBlock
        )) {
            voxelWorldRemoveAssembly(
                &theWorld,
                assembly->id
            );

            return false;
        }

        if (!voxelWorldRebuildDirtyAssemblies(&theWorld)) {
            voxelWorldRemoveAssembly(
                &theWorld,
                assembly->id
            );

            return false;
        }

        return true;
    }

    if (hit->source == VOXEL_SOURCE_TERRAIN) {
        return terrainSetBlock(
            targetX,
            targetY,
            targetZ,
            selectedBlock
        );
    }

    if (hit->source == VOXEL_SOURCE_ASSEMBLY) {
        VoxelAssembly *assembly = voxelWorldFindAssembly(
            &theWorld,
            hit->assemblyId
        );

        if (!assembly)
            return false;

        if (!voxelAssemblySetBlockShape(
            assembly,
            targetX,
            targetY,
            targetZ,
            selectedBlock
        )) {
            return false;
        }

        return voxelWorldRebuildDirtyAssemblies(&theWorld);
    }

    return false;
}