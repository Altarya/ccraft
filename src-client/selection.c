#include "selection.h"
#include "voxel_geometry.h"
#include "camera.h"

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
#define FACE_OFFSET       0.006f
#define FLASH_PERIOD      1.0f
#define MAX_FACE_OPACITY  0.75f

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
        base, base + 1, base + 2,
        base, base + 2, base + 3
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

    const int faceIndices[6][4] = {
        {0, 1, 3, 2},
        {4, 6, 7, 5},
        {0, 4, 5, 1},
        {2, 3, 7, 6},
        {0, 2, 6, 4},
        {1, 5, 7, 3}
    };

    const float segmentCenter[3] = {
        (start[0] + end[0]) * 0.5f,
        (start[1] + end[1]) * 0.5f,
        (start[2] + end[2]) * 0.5f
    };

    for (int face = 0; face < 6; ++face) {
        float quad[4][3];

        for (int j = 0; j < 4; ++j) {
            const int index = faceIndices[face][j];
            memcpy(quad[j], p[index], sizeof(quad[j]));
        }

        /*
         * appendQuad renders triangles using:
         *
         *     0, 2, 1
         *     0, 3, 2
         *
         * Therefore its normal is cross(p2 - p0, p1 - p0).
         */
        float e1[3] = {
            quad[2][0] - quad[0][0],
            quad[2][1] - quad[0][1],
            quad[2][2] - quad[0][2]
        };

        float e2[3] = {
            quad[1][0] - quad[0][0],
            quad[1][1] - quad[0][1],
            quad[1][2] - quad[0][2]
        };

        float normal[3] = {
            e1[1] * e2[2] - e1[2] * e2[1],
            e1[2] * e2[0] - e1[0] * e2[2],
            e1[0] * e2[1] - e1[1] * e2[0]
        };

        float faceCenter[3] = {
            (quad[0][0] + quad[1][0] + quad[2][0] + quad[3][0]) * 0.25f,
            (quad[0][1] + quad[1][1] + quad[2][1] + quad[3][1]) * 0.25f,
            (quad[0][2] + quad[1][2] + quad[2][2] + quad[3][2]) * 0.25f
        };

        float outward[3] = {
            faceCenter[0] - segmentCenter[0],
            faceCenter[1] - segmentCenter[1],
            faceCenter[2] - segmentCenter[2]
        };

        const float dot =
            normal[0] * outward[0] +
            normal[1] * outward[1] +
            normal[2] * outward[2];

        if (dot < 0.0f) {
            float temp[3];

            memcpy(temp, quad[1], sizeof(temp));
            memcpy(quad[1], quad[3], sizeof(temp));
            memcpy(quad[3], temp, sizeof(temp));

            e1[0] = quad[2][0] - quad[0][0];
            e1[1] = quad[2][1] - quad[0][1];
            e1[2] = quad[2][2] - quad[0][2];

            e2[0] = quad[1][0] - quad[0][0];
            e2[1] = quad[1][1] - quad[0][1];
            e2[2] = quad[1][2] - quad[0][2];

            normal[0] = e1[1] * e2[2] - e1[2] * e2[1];
            normal[1] = e1[2] * e2[0] - e1[0] * e2[2];
            normal[2] = e1[0] * e2[1] - e1[1] * e2[0];
        }

        const float normalLength = sqrtf(
            normal[0] * normal[0] +
            normal[1] * normal[1] +
            normal[2] * normal[2]
        );

        if (normalLength < 0.00001f)
            continue;

        normal[0] /= normalLength;
        normal[1] /= normalLength;
        normal[2] /= normalLength;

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

static bool samePosition(
    const Vertex3D *a,
    const Vertex3D *b
) {
    return
        fabsf(a->x - b->x) < 0.0001f &&
        fabsf(a->y - b->y) < 0.0001f &&
        fabsf(a->z - b->z) < 0.0001f;
}

static bool trianglesShareEdge(
    const Vertex3D *a0,
    const Vertex3D *a1,
    const Vertex3D *b0,
    const Vertex3D *b1
) {
    return
        (samePosition(a0, b0) && samePosition(a1, b1)) ||
        (samePosition(a0, b1) && samePosition(a1, b0));
}

static bool trianglesAreCoplanar(
    const Vertex3D *a,
    const Vertex3D *b
) {
    const float normalDot =
        a->nx * b->nx +
        a->ny * b->ny +
        a->nz * b->nz;

    return normalDot > 0.9999f;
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

    const uint32_t triangleCount = geometry.indexCount / 3;

    if (triangleCount == 0) {
        voxelGeometryDestroy(&geometry);
        return false;
    }

    /*
     * At most three edges per triangle, with each edge box
     * using 24 vertices and 36 indices.
     */
    const uint32_t maxEdges = triangleCount * 3;

    mesh->vertices = calloc(
        maxEdges * 24,
        sizeof(Vertex3D)
    );

    mesh->indices = calloc(
        maxEdges * 36,
        sizeof(uint32_t)
    );

    if (!mesh->vertices || !mesh->indices) {
        free(mesh->vertices);
        free(mesh->indices);
        memset(mesh, 0, sizeof(*mesh));

        voxelGeometryDestroy(&geometry);
        return false;
    }

    uint32_t vertexOffset = 0;
    uint32_t indexOffset = 0;

    for (uint32_t t = 0; t < triangleCount; ++t) {
        const uint32_t ia[3] = {
            geometry.indices[t * 3],
            geometry.indices[t * 3 + 1],
            geometry.indices[t * 3 + 2]
        };

        const Vertex3D *a[3] = {
            &geometry.vertices[ia[0]],
            &geometry.vertices[ia[1]],
            &geometry.vertices[ia[2]]
        };

        for (int edge = 0; edge < 3; ++edge) {
            const int next = (edge + 1) % 3;

            bool internalQuadEdge = false;

            /*
             * Search every other triangle for a shared,
             * coplanar edge. Such an edge is the diagonal
             * between the two triangles of a quad.
             */
            for (uint32_t other = 0; other < triangleCount; ++other) {
                if (other == t)
                    continue;

                const uint32_t ib[3] = {
                    geometry.indices[other * 3],
                    geometry.indices[other * 3 + 1],
                    geometry.indices[other * 3 + 2]
                };

                const Vertex3D *b0 = &geometry.vertices[ib[0]];
                const Vertex3D *b1 = &geometry.vertices[ib[1]];
                const Vertex3D *b2 = &geometry.vertices[ib[2]];

                if (!trianglesAreCoplanar(a[0], b0))
                    continue;

                if (
                    trianglesShareEdge(a[edge], a[next], b0, b1) ||
                    trianglesShareEdge(a[edge], a[next], b1, b2) ||
                    trianglesShareEdge(a[edge], a[next], b2, b0)
                ) {
                    internalQuadEdge = true;
                    break;
                }
            }

            if (internalQuadEdge)
                continue;

            const float start[3] = {
                a[edge]->x,
                a[edge]->y,
                a[edge]->z
            };

            const float end[3] = {
                a[next]->x,
                a[next]->y,
                a[next]->z
            };

            appendSegmentBox(
                mesh,
                &vertexOffset,
                &indexOffset,
                start,
                end,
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

    selection->lastOpacity = -1.0f;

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

static bool sameVertexPosition(
    const Vertex3D *a,
    const Vertex3D *b
) {
    return
        fabsf(a->x - b->x) < 0.0001f &&
        fabsf(a->y - b->y) < 0.0001f &&
        fabsf(a->z - b->z) < 0.0001f;
}

static bool matchesHitTriangle(
    const Vertex3D *a,
    const Vertex3D *b,
    const Vertex3D *c,
    const VoxelRayHit *hit
) {
    const Vertex3D *vertices[3] = { a, b, c };

    for (int i = 0; i < 3; ++i) {
        if (
            fabsf(vertices[i]->x - hit->hitTriangle[i][0]) > 0.0001f ||
            fabsf(vertices[i]->y - hit->hitTriangle[i][1]) > 0.0001f ||
            fabsf(vertices[i]->z - hit->hitTriangle[i][2]) > 0.0001f
        ) {
            return false;
        }
    }

    return true;
}

static bool buildFace(
    Mesh *mesh,
    const VoxelRayHit *hit,
    float opacity,
    float r,
    float g,
    float b
) {
    if (!mesh || !hit)
        return false;

    VoxelGeometry geometry = {0};

    if (!voxelBuildBlockGeometry(hit->block, &geometry))
        return false;

    Vertex3D faceVertices[6] = {0};

    bool foundTriangle = false;
    bool foundQuad = false;

    const Vertex3D *selected[3] = {0};

    /*
     * Find the exact triangle returned by the raycast.
     */
    for (
        uint32_t i = 0;
        i + 2 < geometry.indexCount;
        i += 3
    ) {
        const Vertex3D *a =
            &geometry.vertices[geometry.indices[i]];

        const Vertex3D *bb =
            &geometry.vertices[geometry.indices[i + 1]];

        const Vertex3D *c =
            &geometry.vertices[geometry.indices[i + 2]];

        if (!matchesHitTriangle(a, bb, c, hit))
            continue;

        selected[0] = a;
        selected[1] = bb;
        selected[2] = c;

        foundTriangle = true;
        break;
    }

    if (foundTriangle) {
        /*
         * Start with the selected triangle as the fallback.
         */
        memcpy(&faceVertices[0], selected[0], sizeof(Vertex3D));
        memcpy(&faceVertices[1], selected[1], sizeof(Vertex3D));
        memcpy(&faceVertices[2], selected[2], sizeof(Vertex3D));

        /*
         * Search for the other triangle forming the same quad.
         */
        for (
            uint32_t i = 0;
            i + 2 < geometry.indexCount;
            i += 3
        ) {
            const Vertex3D *candidate[3] = {
                &geometry.vertices[geometry.indices[i]],
                &geometry.vertices[geometry.indices[i + 1]],
                &geometry.vertices[geometry.indices[i + 2]]
            };

            if (
                matchesHitTriangle(
                    candidate[0],
                    candidate[1],
                    candidate[2],
                    hit
                )
            ) {
                continue;
            }

            int sharedSelected[2] = { -1, -1 };
            int sharedCandidate[2] = { -1, -1 };

            int sharedCount = 0;

            for (int s = 0; s < 3; ++s) {
                for (int c = 0; c < 3; ++c) {
                    if (!sameVertexPosition(selected[s], candidate[c]))
                        continue;

                    if (sharedCount < 2) {
                        sharedSelected[sharedCount] = s;
                        sharedCandidate[sharedCount] = c;
                    }

                    ++sharedCount;
                }
            }

            if (sharedCount != 2)
                continue;

            /*
             * Find the candidate's unique vertex.
             */
            int candidateUnique = -1;

            for (int c = 0; c < 3; ++c) {
                if (
                    c != sharedCandidate[0] &&
                    c != sharedCandidate[1]
                ) {
                    candidateUnique = c;
                    break;
                }
            }

            if (candidateUnique < 0)
                continue;

            const Vertex3D *unique = candidate[candidateUnique];

            /*
             * The candidate triangle must face the same direction.
             */
            float candidateNormal[3] = {
                candidate[0]->nx +
                    candidate[1]->nx +
                    candidate[2]->nx,

                candidate[0]->ny +
                    candidate[1]->ny +
                    candidate[2]->ny,

                candidate[0]->nz +
                    candidate[1]->nz +
                    candidate[2]->nz
            };

            const float normalLength = sqrtf(
                candidateNormal[0] * candidateNormal[0] +
                candidateNormal[1] * candidateNormal[1] +
                candidateNormal[2] * candidateNormal[2]
            );

            if (normalLength < 0.00001f)
                continue;

            candidateNormal[0] /= normalLength;
            candidateNormal[1] /= normalLength;
            candidateNormal[2] /= normalLength;

            const float normalDot =
                candidateNormal[0] * hit->hitNormal[0] +
                candidateNormal[1] * hit->hitNormal[1] +
                candidateNormal[2] * hit->hitNormal[2];

            if (normalDot < 0.999f)
                continue;

            /*
             * The fourth vertex must lie on the selected triangle's
             * plane. This prevents combining triangles from different
             * faces of the block.
             */
            const Vertex3D *planePoint = selected[0];

            const float planeDistance =
                (unique->x - planePoint->x) * hit->hitNormal[0] +
                (unique->y - planePoint->y) * hit->hitNormal[1] +
                (unique->z - planePoint->z) * hit->hitNormal[2];

            if (fabsf(planeDistance) > 0.0001f)
                continue;

            /*
             * Preserve the original winding of both triangles.
             * This is important because the geometry builder reverses
             * the triangle indices when generating its mesh.
             */
            memcpy(&faceVertices[0], selected[0], sizeof(Vertex3D));
            memcpy(&faceVertices[1], selected[1], sizeof(Vertex3D));
            memcpy(&faceVertices[2], selected[2], sizeof(Vertex3D));

            memcpy(&faceVertices[3], candidate[0], sizeof(Vertex3D));
            memcpy(&faceVertices[4], candidate[1], sizeof(Vertex3D));
            memcpy(&faceVertices[5], candidate[2], sizeof(Vertex3D));

            foundQuad = true;
            break;
        }
    }

    /*
     * All geometry data needed by the selection mesh has now been
     * copied, so it is safe to destroy the temporary geometry.
     */
    voxelGeometryDestroy(&geometry);

    if (!foundTriangle)
        return false;

    const uint32_t vertexCount = foundQuad ? 6 : 3;
    const uint32_t indexCount = vertexCount;

    mesh->vertexCount = vertexCount;
    mesh->indexCount = indexCount;

    mesh->vertices = calloc(vertexCount, sizeof(Vertex3D));
    mesh->indices = calloc(indexCount, sizeof(uint32_t));

    if (!mesh->vertices || !mesh->indices) {
        free(mesh->vertices);
        free(mesh->indices);

        memset(mesh, 0, sizeof(*mesh));
        return false;
    }

    for (uint32_t i = 0; i < vertexCount; ++i) {
        Vertex3D *v = &mesh->vertices[i];

        const float px = foundQuad
            ? faceVertices[i].x
            : hit->hitTriangle[i][0];

        const float py = foundQuad
            ? faceVertices[i].y
            : hit->hitTriangle[i][1];

        const float pz = foundQuad
            ? faceVertices[i].z
            : hit->hitTriangle[i][2];

        v->x = px + hit->hitNormal[0] * FACE_OFFSET;
        v->y = py + hit->hitNormal[1] * FACE_OFFSET;
        v->z = pz + hit->hitNormal[2] * FACE_OFFSET;

        v->nx = hit->hitNormal[0];
        v->ny = hit->hitNormal[1];
        v->nz = hit->hitNormal[2];

        v->r = r;
        v->g = g;
        v->b = b;
        v->a = opacity;

        v->u = (i == 1 || i == 2 || i == 4 || i == 5)
            ? 1.0f
            : 0.0f;

        v->v = (i == 2 || i == 5)
            ? 1.0f
            : 0.0f;

        mesh->indices[i] = i;
    }

    return true;
}

static bool sameBlock(const Block *a, const Block *b) {
    return
        a->type == b->type &&
        a->shape == b->shape &&
        a->width == b->width &&
        a->height == b->height &&
        a->depth == b->depth &&
        a->rotation == b->rotation;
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

    return true;
}

static bool rebuildFaceMesh(
    VoxelSelection *selection,
    float opacity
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
        opacity,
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
        selection->lastOpacity = opacity;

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
        selection->flashOpacity = 0.0f;
        selection->lastOpacity = -1.0f;

        if (!rebuildSelectionMeshes(selection))
            return;

        rebuildFaceMesh(selection, 0.0f);
    }

    else if (faceChanged) {
        selection->lastOpacity = -1.0f;
    }

    if (deltaTime > 0.0f) {
        selection->flashTimer += deltaTime;

        if (selection->flashTimer >= FLASH_PERIOD) {
            selection->flashTimer = fmodf(
                selection->flashTimer,
                FLASH_PERIOD
            );
        }
    }

    // Smoothly interpolate from transparent to 75% opacity
    // and back to transparent.
    const float phase =
        selection->flashTimer / FLASH_PERIOD;

    selection->flashOpacity =
        MAX_FACE_OPACITY *
        0.5f *
        (1.0f - cosf(TAU * phase));

    // Only rebuild when the opacity actually changes.
    if (
        fabsf(selection->flashOpacity - selection->lastOpacity)
        > 0.001f
    ) {
        rebuildFaceMesh(
            selection,
            selection->flashOpacity
        );
    }
}

void selectionRender(const VoxelSelection *selection) {
    if (!selection || !selection->initialized || !selection->hasHit)
        return;

    vec3 cameraEye;

    glm_vec3_copy(camera.position, cameraEye);

    cameraEye[1] +=
        camera.bobVertical +
        camera.landOffset +
        camera.traversalOffset;

    cameraEye[0] += camera.right[0] * camera.bobLateral;
    cameraEye[2] += camera.right[2] * camera.bobLateral;

    mat4 relativeView;

    glm_mat4_copy(camera.view, relativeView);

    relativeView[3][0] = 0.0f;
    relativeView[3][1] = 0.0f;
    relativeView[3][2] = 0.0f;

    bgfx_set_view_transform(GAME_EFFECTS_VIEW, &relativeView[0][0], &camera.proj[0][0]);

    mat4 transform;

    if (selection->hit.source == VOXEL_SOURCE_TERRAIN) {
        glm_mat4_identity(transform);

        transform[3][0] = (float)(
            (double)selection->hit.x - (double)cameraEye[0]
        );

        transform[3][1] = (float)(
            (double)selection->hit.y - (double)cameraEye[1]
        );

        transform[3][2] = (float)(
            (double)selection->hit.z - (double)cameraEye[2]
        );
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

        bodyMatrix[3][0] = (float)(
            bodyTransform.p.x - (double)cameraEye[0]
        );

        bodyMatrix[3][1] = (float)(
            bodyTransform.p.y - (double)cameraEye[1]
        );

        bodyMatrix[3][2] = (float)(
            bodyTransform.p.z - (double)cameraEye[2]
        );

        mat4 voxelTransform;

        glm_mat4_identity(voxelTransform);

        voxelTransform[3][0] = (float)selection->hit.x;
        voxelTransform[3][1] = (float)selection->hit.y;
        voxelTransform[3][2] = (float)selection->hit.z;

        glm_mat4_mul(
            bodyMatrix,
            voxelTransform,
            transform
        );
    }
    else {
        return;
    }

    rendererDrawMesh(&selection->outline, basicProgram, GAME_EFFECTS_VIEW, transform, NULL);
    rendererDrawMeshTranslucent(&selection->face, basicProgram, GAME_EFFECTS_VIEW, transform, NULL);
}