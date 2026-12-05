#include "selection.h"
#include "voxel_geometry.h"

vec3 blockPalette[BLOCK_TYPE_COUNT] = {
    [BLOCK_AIR]   = {   0,   0,   0 },
    [BLOCK_GRASS] = {  80, 180,  60 },
    [BLOCK_DIRT]  = { 120,  80,  45 },
    [BLOCK_STONE] = { 130, 130, 135 },
    [BLOCK_SAND]  = { 220, 200, 130 },
    [BLOCK_WATER] = {  50, 110, 220 },
    [BLOCK_CLOUD] = { 255, 255, 255 },
};

#define OUTLINE_THICKNESS 0.025f
#define OUTLINE_EXPANSION 0.002f
#define FACE_OFFSET       0.003f
#define FLASH_INTERVAL    0.5f

static void appendQuad(
    Mesh *mesh,
    uint32_t *vertexOffset,
    uint32_t *indexOffset,
    const float p[4][3],
    const float normal[3],
    float r,
    float g,
    float b
) {
    const uint32_t base = *vertexOffset;

    for (int i = 0; i < 4; ++i) {
        Vertex3D *v = &mesh->vertices[base + i];

        v->x = p[i][0];
        v->y = p[i][1];
        v->z = p[i][2];

        v->nx = normal[0];
        v->ny = normal[1];
        v->nz = normal[2];

        v->u = (i == 1 || i == 2) ? 1.0f : 0.0f;
        v->v = (i >= 2) ? 1.0f : 0.0f;

        v->r = r;
        v->g = g;
        v->b = b;
        v->a = 1.0f;
    }

    const uint32_t indices[] = {
        base, base + 2, base + 1,
        base, base + 3, base + 2
    };

    memcpy(
        &mesh->indices[*indexOffset],
        indices,
        sizeof(indices)
    );

    *vertexOffset += 4;
    *indexOffset += 6;
}

static void appendSegmentBox(
    Mesh *mesh,
    uint32_t *vertexOffset,
    uint32_t *indexOffset,
    const float a[3],
    const float b[3],
    float radius,
    float r,
    float g,
    float blue
) {
    float axis[3] = {
        b[0] - a[0],
        b[1] - a[1],
        b[2] - a[2]
    };

    float length = sqrtf(
        axis[0] * axis[0] +
        axis[1] * axis[1] +
        axis[2] * axis[2]
    );

    if (length < 0.00001f)
        return;

    axis[0] /= length;
    axis[1] /= length;
    axis[2] /= length;

    float helper[3] = { 0.0f, 1.0f, 0.0f };

    if (fabsf(axis[1]) > 0.9f) {
        helper[0] = 1.0f;
        helper[1] = 0.0f;
        helper[2] = 0.0f;
    }

    float u[3] = {
        axis[1] * helper[2] - axis[2] * helper[1],
        axis[2] * helper[0] - axis[0] * helper[2],
        axis[0] * helper[1] - axis[1] * helper[0]
    };

    float uLength = sqrtf(
        u[0] * u[0] +
        u[1] * u[1] +
        u[2] * u[2]
    );

    if (uLength < 0.00001f)
        return;

    u[0] /= uLength;
    u[1] /= uLength;
    u[2] /= uLength;

    float v[3] = {
        axis[1] * u[2] - axis[2] * u[1],
        axis[2] * u[0] - axis[0] * u[2],
        axis[0] * u[1] - axis[1] * u[0]
    };

    float start[3] = {
        a[0] - axis[0] * OUTLINE_EXPANSION,
        a[1] - axis[1] * OUTLINE_EXPANSION,
        a[2] - axis[2] * OUTLINE_EXPANSION
    };

    float end[3] = {
        b[0] + axis[0] * OUTLINE_EXPANSION,
        b[1] + axis[1] * OUTLINE_EXPANSION,
        b[2] + axis[2] * OUTLINE_EXPANSION
    };

    float p[8][3];

    for (int i = 0; i < 2; ++i) {
        const float *center = i == 0 ? start : end;

        for (int j = 0; j < 4; ++j) {
            const float su = (j & 1) ? 1.0f : -1.0f;
            const float sv = (j & 2) ? 1.0f : -1.0f;

            p[i * 4 + j][0] =
                center[0] + radius * (u[0] * su + v[0] * sv);

            p[i * 4 + j][1] =
                center[1] + radius * (u[1] * su + v[1] * sv);

            p[i * 4 + j][2] =
                center[2] + radius * (u[2] * su + v[2] * sv);
        }
    }

    const float faces[6][4][3] = {
        {
            {p[0][0],p[0][1],p[0][2]},
            {p[0][0],p[0][1],p[0][2]},
            {p[0][0],p[0][1],p[0][2]},
            {p[0][0],p[0][1],p[0][2]}
        }
    };

    (void)faces;

    const int faceIndices[6][4] = {
        {0, 1, 3, 2},
        {4, 6, 7, 5},
        {0, 4, 5, 1},
        {2, 3, 7, 6},
        {0, 2, 6, 4},
        {1, 5, 7, 3}
    };

    for (int face = 0; face < 6; ++face) {
        float quad[4][3];

        for (int j = 0; j < 4; ++j) {
            const int index = faceIndices[face][j];

            memcpy(quad[j], p[index], sizeof(quad[j]));
        }

        float normal[3] = {
            axis[0],
            axis[1],
            axis[2]
        };

        appendQuad(
            mesh,
            vertexOffset,
            indexOffset,
            quad,
            normal,
            r,
            g,
            blue
        );
    }
}

static bool buildOutline(
    Mesh *mesh,
    const Block *block,
    float r,
    float g,
    float b
) {
    if (!mesh || !block)
        return false;

    VoxelGeometry geometry = {0};

    if (!voxelBuildBlockGeometry(*block, &geometry))
        return false;

    /*
     * Each triangle contributes three candidate edges.
     * Duplicate edges are harmless visually, and this also
     * outlines the actual triangulated shape rather than a cube.
     */
    const uint32_t maxEdges = geometry.indexCount;

    mesh->vertexCount = maxEdges * 24;
    mesh->indexCount = maxEdges * 36;

    mesh->vertices = calloc(mesh->vertexCount, sizeof(Vertex3D));
    mesh->indices = calloc(mesh->indexCount, sizeof(uint32_t));

    if (!mesh->vertices || !mesh->indices) {
        free(mesh->vertices);
        free(mesh->indices);
        memset(mesh, 0, sizeof(*mesh));

        voxelGeometryDestroy(&geometry);
        return false;
    }

    uint32_t vertexOffset = 0;
    uint32_t indexOffset = 0;

    for (uint32_t i = 0; i + 2 < geometry.indexCount; i += 3) {
        const uint32_t triangleIndices[3] = {
            geometry.indices[i],
            geometry.indices[i + 1],
            geometry.indices[i + 2]
        };

        for (int edge = 0; edge < 3; ++edge) {
            const Vertex3D *va =
                &geometry.vertices[triangleIndices[edge]];

            const Vertex3D *vb =
                &geometry.vertices[triangleIndices[(edge + 1) % 3]];

            const float a[3] = { va->x, va->y, va->z };
            const float c[3] = { vb->x, vb->y, vb->z };

            appendSegmentBox(
                mesh,
                &vertexOffset,
                &indexOffset,
                a,
                c,
                OUTLINE_THICKNESS * 0.5f,
                r,
                g,
                b
            );
        }
    }

    mesh->vertexCount = vertexOffset;
    mesh->indexCount = indexOffset;

    voxelGeometryDestroy(&geometry);

    return mesh->vertexCount > 0 && mesh->indexCount > 0;
}

static bool buildFace(
    Mesh *mesh,
    const VoxelRayHit *hit,
    float brightness,
    float r,
    float g,
    float b
) {
    if (!mesh || !hit)
        return false;

    mesh->vertexCount = 3;
    mesh->indexCount = 3;

    mesh->vertices = calloc(3, sizeof(Vertex3D));
    mesh->indices = calloc(3, sizeof(uint32_t));

    if (!mesh->vertices || !mesh->indices) {
        free(mesh->vertices);
        free(mesh->indices);
        memset(mesh, 0, sizeof(*mesh));
        return false;
    }

    r = fminf(1.0f, r * brightness + 0.2f * brightness);
    g = fminf(1.0f, g * brightness + 0.2f * brightness);
    b = fminf(1.0f, b * brightness + 0.2f * brightness);

    for (int i = 0; i < 3; ++i) {
        Vertex3D *v = &mesh->vertices[i];

        v->x = hit->hitTriangle[i][0] +
               hit->hitNormal[0] * FACE_OFFSET;

        v->y = hit->hitTriangle[i][1] +
               hit->hitNormal[1] * FACE_OFFSET;

        v->z = hit->hitTriangle[i][2] +
               hit->hitNormal[2] * FACE_OFFSET;

        v->nx = hit->hitNormal[0];
        v->ny = hit->hitNormal[1];
        v->nz = hit->hitNormal[2];

        v->u = (i == 1) ? 1.0f : 0.0f;
        v->v = (i == 2) ? 1.0f : 0.0f;

        v->r = r;
        v->g = g;
        v->b = b;
        v->a = 1.0f;

        mesh->indices[i] = (uint32_t)i;
    }

    return true;
}

static void getHighlightColour(
    BlockType type,
    float *r,
    float *g,
    float *b
) {
    if (type >= BLOCK_TYPE_COUNT)
        type = BLOCK_AIR;

    const float cr = blockPalette[type][0] / 255.0f;
    const float cg = blockPalette[type][1] / 255.0f;
    const float cb = blockPalette[type][2] / 255.0f;

    const float luminance =
        0.2126f * cr +
        0.7152f * cg +
        0.0722f * cb;

    const float inverse = 1.0f - luminance;

    *r = inverse;
    *g = inverse;
    *b = inverse;
}

bool selectionInit(VoxelSelection *selection) {
    if (!selection)
        return false;

    memset(selection, 0, sizeof(*selection));

    selection->outline.vertexBuffer.idx = UINT16_MAX;
    selection->outline.indexBuffer.idx = UINT16_MAX;
    selection->face.vertexBuffer.idx = UINT16_MAX;
    selection->face.indexBuffer.idx = UINT16_MAX;

    selection->initialized = true;

    return true;
}

void selectionDestroy(VoxelSelection *selection) {
    if (!selection || !selection->initialized)
        return;

    rendererDestroyMesh(&selection->outline);
    rendererDestroyMesh(&selection->face);

    selection->initialized = false;
    selection->hasHit = false;
}

static bool sameBlock(const Block *a, const Block *b) {
    return
        a->type == b->type &&
        a->shape == b->shape &&
        a->width == b->width &&
        a->height == b->height &&
        a->depth == b->depth &&
        a->rise == b->rise &&
        a->rotation == b->rotation &&
        a->inverted == b->inverted;
}

static bool sameSelection(const VoxelRayHit *a, const VoxelRayHit *b) {
    return
        a->hit &&
        b->hit &&
        a->source == b->source &&
        a->x == b->x &&
        a->y == b->y &&
        a->z == b->z &&
        a->assemblyId == b->assemblyId &&
        sameBlock(&a->block, &b->block);
}

static bool sameHitTriangle(
    const VoxelRayHit *a,
    const VoxelRayHit *b
) {
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            if (fabsf(
                a->hitTriangle[i][j] -
                b->hitTriangle[i][j]
            ) > 0.0001f) {
                return false;
            }
        }
    }

    return true;
}

static bool rebuildSelectionMeshes(VoxelSelection *selection) {
    float r, g, b;

    getHighlightColour(
        selection->hit.blockType,
        &r,
        &g,
        &b
    );

    Mesh outline = {0};

    if (!buildOutline(
        &outline,
        &selection->hit.block,
        r,
        g,
        b
    )) {
        return false;
    }

    rendererDestroyMesh(&selection->outline);

    const bool uploaded = rendererUploadMesh(
        &selection->outline,
        &outline
    );

    free(outline.vertices);
    free(outline.indices);

    if (!uploaded)
        return false;

    selection->lastBrightness = -1.0f;

    return true;
}

static bool rebuildFaceMesh(
    VoxelSelection *selection,
    float brightness
) {
    float r, g, b;

    getHighlightColour(
        selection->hit.blockType,
        &r,
        &g,
        &b
    );

    Mesh face = {0};

    if (!buildFace(
        &face,
        &selection->hit,
        brightness,
        r,
        g,
        b
    )) {
        return false;
    }

    rendererDestroyMesh(&selection->face);

    const bool uploaded = rendererUploadMesh(
        &selection->face,
        &face
    );

    free(face.vertices);
    free(face.indices);

    if (uploaded)
        selection->lastBrightness = brightness;

    return uploaded;
}

void selectionUpdate(
    VoxelSelection *selection,
    const VoxelRayHit *hit,
    float deltaTime
) {
    if (!selection || !selection->initialized)
        return;

    if (!hit || !hit->hit) {
        selection->hasHit = false;
        return;
    }

    const bool selectionChanged =
        !selection->hasHit ||
        !sameSelection(&selection->hit, hit);

    const bool faceChanged =
        !selection->hasHit ||
        !sameHitTriangle(&selection->hit, hit);

    selection->hit = *hit;
    selection->hasHit = true;

    if (selectionChanged) {
        selection->flashTimer = 0.0f;
        selection->flashBrightness = 1.0f;

        if (!rebuildSelectionMeshes(selection))
            return;

        rebuildFaceMesh(selection, 1.0f);
    }
    else if (faceChanged) {
        rebuildFaceMesh(
            selection,
            selection->flashBrightness
        );
    }

    selection->flashTimer += deltaTime;

    if (selection->flashTimer >= FLASH_INTERVAL) {
        selection->flashTimer = 0.0f;

        selection->flashBrightness =
            selection->flashBrightness > 0.75f
                ? 0.35f
                : 1.0f;

        rebuildFaceMesh(
            selection,
            selection->flashBrightness
        );
    }
}

void selectionRender(const VoxelSelection *selection) {
    if (!selection || !selection->initialized || !selection->hasHit)
        return;

    mat4 voxelTransform;
    glm_mat4_identity(voxelTransform);

    voxelTransform[3][0] = (float)selection->hit.x;
    voxelTransform[3][1] = (float)selection->hit.y;
    voxelTransform[3][2] = (float)selection->hit.z;

    mat4 transform;

    if (selection->hit.source == VOXEL_SOURCE_TERRAIN) {
        glm_mat4_copy(voxelTransform, transform);
    }
    else if (selection->hit.source == VOXEL_SOURCE_ASSEMBLY) {
        VoxelAssembly *assembly = voxelWorldFindAssembly(
            &theWorld,
            selection->hit.assemblyId
        );

        if (!assembly || !b3Body_IsValid(assembly->physicsBody))
            return;

        b3WorldTransform bodyTransform;

        if (!physicsGetBodyTransform(
            assembly->physicsBody,
            &bodyTransform
        )) {
            return;
        }

        versor rotation = {
            bodyTransform.q.v.x,
            bodyTransform.q.v.y,
            bodyTransform.q.v.z,
            bodyTransform.q.s
        };

        mat4 bodyMatrix;
        glm_quat_mat4(rotation, bodyMatrix);

        bodyMatrix[3][0] = (float)bodyTransform.p.x;
        bodyMatrix[3][1] = (float)bodyTransform.p.y;
        bodyMatrix[3][2] = (float)bodyTransform.p.z;

        glm_mat4_mul(
            bodyMatrix,
            voxelTransform,
            transform
        );
    }
    else {
        return;
    }

    rendererDrawMesh(
        &selection->outline,
        basicProgram,
        0,
        transform,
        NULL
    );

    rendererDrawMesh(
        &selection->face,
        basicProgram,
        0,
        transform,
        NULL
    );
}