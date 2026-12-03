#include "selection.h"

vec3 blockPalette[BLOCK_TYPE_COUNT] = {
    [BLOCK_AIR]   = {   0,   0,   0 },
    [BLOCK_GRASS] = {  80, 180,  60 },
    [BLOCK_DIRT]  = { 120,  80,  45 },
    [BLOCK_STONE] = { 130, 130, 135 },
    [BLOCK_SAND]  = { 220, 200, 130 },
    [BLOCK_WATER] = {  50, 110, 220 },
    [BLOCK_CLOUD] = { 255, 255, 255 },
};

#define OUTLINE_THICKNESS 0.035f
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

    memcpy(&mesh->indices[*indexOffset], indices, sizeof(indices));

    *vertexOffset += 4;
    *indexOffset += 6;
}

static void appendBox(
    Mesh *mesh,
    uint32_t *vertexOffset,
    uint32_t *indexOffset,
    float x0, float y0, float z0,
    float x1, float y1, float z1,
    float r, float g, float b
) {
    const float faces[6][4][3] = {
        { {x0,y0,z0}, {x0,y1,z0}, {x1,y1,z0}, {x1,y0,z0} },
        { {x1,y0,z1}, {x1,y1,z1}, {x0,y1,z1}, {x0,y0,z1} },
        { {x0,y0,z1}, {x0,y1,z1}, {x0,y1,z0}, {x0,y0,z0} },
        { {x1,y0,z0}, {x1,y1,z0}, {x1,y1,z1}, {x1,y0,z1} },
        { {x0,y1,z0}, {x0,y1,z1}, {x1,y1,z1}, {x1,y1,z0} },
        { {x0,y0,z1}, {x0,y0,z0}, {x1,y0,z0}, {x1,y0,z1} }
    };

    const float normals[6][3] = {
        { 0,  0, -1},
        { 0,  0,  1},
        {-1,  0,  0},
        { 1,  0,  0},
        { 0,  1,  0},
        { 0, -1,  0}
    };

    for (int i = 0; i < 6; ++i) {
        appendQuad(
            mesh,
            vertexOffset,
            indexOffset,
            faces[i],
            normals[i],
            r, g, b
        );
    }
}

static bool buildOutline(Mesh *mesh, float r, float g, float b) {
    const uint32_t boxCount = 12;

    mesh->vertexCount = boxCount * 24;
    mesh->indexCount = boxCount * 36;

    mesh->vertices = calloc(mesh->vertexCount, sizeof(Vertex3D));
    mesh->indices = calloc(mesh->indexCount, sizeof(uint32_t));

    if (!mesh->vertices || !mesh->indices) {
        free(mesh->vertices);
        free(mesh->indices);
        memset(mesh, 0, sizeof(*mesh));
        return false;
    }

    const float t = OUTLINE_THICKNESS;
    const float e = OUTLINE_EXPANSION;

    uint32_t v = 0;
    uint32_t i = 0;

    // Edges parallel to X.
    for (int y = 0; y <= 1; ++y) {
        for (int z = 0; z <= 1; ++z) {
            float cy = (float)y;
            float cz = (float)z;

            appendBox(
                mesh, &v, &i,
                -e, cy - t * 0.5f, cz - t * 0.5f,
                1.0f + e, cy + t * 0.5f, cz + t * 0.5f,
                r, g, b
            );
        }
    }

    // Edges parallel to Y.
    for (int x = 0; x <= 1; ++x) {
        for (int z = 0; z <= 1; ++z) {
            float cx = (float)x;
            float cz = (float)z;

            appendBox(
                mesh, &v, &i,
                cx - t * 0.5f, -e, cz - t * 0.5f,
                cx + t * 0.5f, 1.0f + e, cz + t * 0.5f,
                r, g, b
            );
        }
    }

    // Edges parallel to Z.
    for (int x = 0; x <= 1; ++x) {
        for (int y = 0; y <= 1; ++y) {
            float cx = (float)x;
            float cy = (float)y;

            appendBox(
                mesh, &v, &i,
                cx - t * 0.5f, cy - t * 0.5f, -e,
                cx + t * 0.5f, cy + t * 0.5f, 1.0f + e,
                r, g, b
            );
        }
    }

    return true;
}

static bool buildFace(
    Mesh *mesh,
    const VoxelRayHit *hit,
    float brightness,
    float r,
    float g,
    float b
) {
    mesh->vertexCount = 4;
    mesh->indexCount = 6;

    mesh->vertices = calloc(4, sizeof(Vertex3D));
    mesh->indices = calloc(6, sizeof(uint32_t));

    if (!mesh->vertices || !mesh->indices) {
        free(mesh->vertices);
        free(mesh->indices);
        memset(mesh, 0, sizeof(*mesh));
        return false;
    }

    float p[4][3];
    float normal[3] = {
        (float)hit->normalX,
        (float)hit->normalY,
        (float)hit->normalZ
    };

    const float o = FACE_OFFSET;
    const float c = brightness;

    const float pulse = 0.2f * brightness;

    r = fminf(1.0f, r * brightness + pulse);
    g = fminf(1.0f, g * brightness + pulse);
    b = fminf(1.0f, b * brightness + pulse);

    if (hit->normalX == 1) {
        float x = 1.0f + o;
        float tmp[4][3] = {
            {x, 0, 0}, {x, 1, 0}, {x, 1, 1}, {x, 0, 1}
        };
        memcpy(p, tmp, sizeof(p));
    } else if (hit->normalX == -1) {
        float x = -o;
        float tmp[4][3] = {
            {x, 0, 1}, {x, 1, 1}, {x, 1, 0}, {x, 0, 0}
        };
        memcpy(p, tmp, sizeof(p));
    } else if (hit->normalY == 1) {
        float y = 1.0f + o;
        float tmp[4][3] = {
            {0, y, 0}, {0, y, 1}, {1, y, 1}, {1, y, 0}
        };
        memcpy(p, tmp, sizeof(p));
    } else if (hit->normalY == -1) {
        float y = -o;
        float tmp[4][3] = {
            {0, y, 1}, {0, y, 0}, {1, y, 0}, {1, y, 1}
        };
        memcpy(p, tmp, sizeof(p));
    } else if (hit->normalZ == 1) {
        float z = 1.0f + o;
        float tmp[4][3] = {
            {1, 0, z}, {1, 1, z}, {0, 1, z}, {0, 0, z}
        };
        memcpy(p, tmp, sizeof(p));
    } else if (hit->normalZ == -1) {
        float z = -o;
        float tmp[4][3] = {
            {0, 0, z}, {0, 1, z}, {1, 1, z}, {1, 0, z}
        };
        memcpy(p, tmp, sizeof(p));
    } else {
        free(mesh->vertices);
        free(mesh->indices);
        memset(mesh, 0, sizeof(*mesh));
        return false;
    }

    uint32_t v = 0;
    uint32_t i = 0;

    appendQuad(mesh, &v, &i, p, normal, r, g, b);

    return true;
}

static void getHighlightColour(
    BlockType type,
    float *r,
    float *g,
    float *b
) {
    vec3 colour;
    glm_vec3_copy(blockPalette[type], colour);

    float cr = (float)colour[0] / 255.0f;
    float cg = (float)colour[1] / 255.0f;
    float cb = (float)colour[2] / 255.0f;

    float luminance =
        0.2126f * cr +
        0.7152f * cg +
        0.0722f * cb;

    float inverse = 1.0f - luminance;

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

static bool sameSelection(const VoxelRayHit *a, const VoxelRayHit *b) {
    return a->hit &&
           b->hit &&
           a->source == b->source &&
           a->blockType == b->blockType &&
           a->x == b->x &&
           a->y == b->y &&
           a->z == b->z &&
           a->normalX == b->normalX &&
           a->normalY == b->normalY &&
           a->normalZ == b->normalZ &&
           a->assemblyId == b->assemblyId;
}

static bool rebuildSelectionMeshes(VoxelSelection *selection) {
    float r, g, b;
    getHighlightColour(selection->hit.blockType, &r, &g, &b);

    Mesh outline = {0};

    if (!buildOutline(&outline, r, g, b))
        return false;

    rendererDestroyMesh(&selection->outline);

    bool uploaded = rendererUploadMesh(&selection->outline, &outline);

    free(outline.vertices);
    free(outline.indices);

    if (!uploaded)
        return false;

    selection->lastBrightness = -1.0f;

    return true;
}

static bool rebuildFaceMesh(VoxelSelection *selection, float brightness) {
    float r, g, b;
    getHighlightColour(selection->hit.blockType, &r, &g, &b);

    Mesh face = {0};

    if (!buildFace(&face, &selection->hit, brightness, r, g, b))
        return false;

    rendererDestroyMesh(&selection->face);

    bool uploaded = rendererUploadMesh(&selection->face, &face);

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

    bool changed = !selection->hasHit ||
                   !sameSelection(&selection->hit, hit);

    selection->hit = *hit;
    selection->hasHit = true;

    if (changed) {
        selection->flashTimer = 0.0f;
        selection->flashBrightness = 1.0f;

        if (!rebuildSelectionMeshes(selection))
            return;

        rebuildFaceMesh(selection, 1.0f);
    }

    selection->flashTimer += deltaTime;

    if (selection->flashTimer >= FLASH_INTERVAL) {
        selection->flashTimer = 0.0f;

        // Alternate between full brightness and a dimmer face.
        selection->flashBrightness =
            selection->flashBrightness > 0.75f ? 0.35f : 1.0f;

        rebuildFaceMesh(selection, selection->flashBrightness);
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

        // Transform the voxel's local position by the assembly's
        // current world transform.
        glm_mat4_mul(bodyMatrix, voxelTransform, transform);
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