#include "voxel_geometry.h"

typedef struct {
    float x, y, z;
} GeometryPoint;

typedef struct FluidQuadList FluidQuadList;

typedef struct {
    GeometryPoint a, b, c, d, inside;
    VoxelAtlasRect texture;

    float r, g, blue, alpha;

    int32_t plane;
    int32_t u0, u1;
    int32_t v0, v1;

    uint8_t axis;
    int8_t side;

    bool mergeable;
    bool consumed;
} FluidQuad;

struct FluidQuadList {
    FluidQuad *items;
    uint32_t count;
    uint32_t capacity;
};

typedef struct {
    Mesh mesh;
    uint32_t vertexCapacity;
    uint32_t indexCapacity;
    float alpha;
    bool failed;

    FluidQuadList *fluidQuads;
} GeometryBuilder;

enum {
    BOX_FACE_BOTTOM = 1u << 0,
    BOX_FACE_TOP    = 1u << 1,
    BOX_FACE_NEG_X  = 1u << 2,
    BOX_FACE_POS_X  = 1u << 3,
    BOX_FACE_NEG_Z  = 1u << 4,
    BOX_FACE_POS_Z  = 1u << 5,
    BOX_FACE_ALL    = (1u << 6) - 1u
};

bool isRegisteredBlockType(uint8_t type)
{
    return type != 0 &&
        definitionGetBlock(
            &voxelContentDefinitions,
            type
        ) != NULL;
}

static bool isRegisteredFluidType(uint8_t type)
{
    return type != 0 &&
        voxelFluidGetDefinition(type) != NULL;
}

static float pointDistance(GeometryPoint a, GeometryPoint b)
{
    float dx = b.x - a.x;
    float dy = b.y - a.y;
    float dz = b.z - a.z;

    return sqrtf(dx * dx + dy * dy + dz * dz);
}

static GeometryPoint point(float x, float y, float z)
{
    return (GeometryPoint){ x, y, z };
}

static GeometryPoint subtractPoint(GeometryPoint a, GeometryPoint b)
{
    return point(a.x - b.x, a.y - b.y, a.z - b.z);
}

static GeometryPoint crossPoint(GeometryPoint a, GeometryPoint b)
{
    return point(
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    );
}

static float dotPoint(GeometryPoint a, GeometryPoint b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

static GeometryPoint normalizePoint(GeometryPoint p)
{
    float length = sqrtf(dotPoint(p, p));

    if (length < 0.000001f)
        return point(0.0f, 1.0f, 0.0f);

    return point(p.x / length, p.y / length, p.z / length);
}

static VoxelAtlasRect getFaceAtlasRect(
    const VoxelMaterial *material,
    VoxelFace face
) {
    if (!material || face < 0 || face >= VOXEL_FACE_COUNT) {
        return (VoxelAtlasRect){
            .u = 0.0f,
            .v = 0.0f,
            .width = 1.0f / 16.0f,
            .height = 1.0f / 16.0f
        };
    }

    return material->textures[face];
}

static VoxelFace getFaceFromNormal(GeometryPoint normal)
{
    float ax = fabsf(normal.x);
    float ay = fabsf(normal.y);
    float az = fabsf(normal.z);

    if (ax >= ay && ax >= az)
        return normal.x < 0.0f
            ? VOXEL_FACE_NEG_X
            : VOXEL_FACE_POS_X;

    if (ay >= ax && ay >= az)
        return normal.y < 0.0f
            ? VOXEL_FACE_NEG_Y
            : VOXEL_FACE_POS_Y;

    return normal.z < 0.0f
        ? VOXEL_FACE_NEG_Z
        : VOXEL_FACE_POS_Z;
}

static void getBlockColor(uint8_t type, float *r, float *g, float *b)
{
    /*switch (type) {
        case BLOCK_GRASS:
            *r = 0.31f; *g = 0.70f; *b = 0.23f;
            break;

        case BLOCK_DIRT:
            *r = 0.47f; *g = 0.31f; *b = 0.18f;
            break;

        case BLOCK_STONE:
            *r = 0.51f; *g = 0.51f; *b = 0.53f;
            break;

        case BLOCK_SAND:
            *r = 0.86f; *g = 0.78f; *b = 0.51f;
            break;

        case BLOCK_CLOUD:
            *r = 0.90f; *g = 0.93f; *b = 0.98f;
            break;

        default:
            *r = 1.0f; *g = 1.0f; *b = 1.0f;
            break;
    }*/
    *r = 1.0f; *g = 1.0f; *b = 1.0f;
}

static bool reserveGeometry(GeometryBuilder *builder, uint32_t additional)
{
    if (builder->failed)
        return false;

    if (additional > UINT32_MAX - builder->mesh.vertexCount) {
        builder->failed = true;
        return false;
    }

    uint32_t required = builder->mesh.vertexCount + additional;

    if (required <= builder->vertexCapacity)
        return true;

    uint32_t capacity = builder->vertexCapacity ?
        builder->vertexCapacity : 64;

    while (capacity < required) {
        if (capacity > UINT32_MAX / 2) {
            capacity = required;
            break;
        }

        capacity *= 2;
    }

    Vertex3D *vertices = realloc(
        builder->mesh.vertices,
        (size_t)capacity * sizeof(Vertex3D)
    );

    if (!vertices) {
        builder->failed = true;
        return false;
    }

    builder->mesh.vertices = vertices;
    builder->vertexCapacity = capacity;

    return true;
}

static bool reserveIndices(GeometryBuilder *builder, uint32_t additional)
{
    if (builder->failed)
        return false;

    if (additional > UINT32_MAX - builder->mesh.indexCount) {
        builder->failed = true;
        return false;
    }

    uint32_t required = builder->mesh.indexCount + additional;

    if (required <= builder->indexCapacity)
        return true;

    uint32_t capacity = builder->indexCapacity ?
        builder->indexCapacity : 96;

    while (capacity < required) {
        if (capacity > UINT32_MAX / 2) {
            capacity = required;
            break;
        }

        capacity *= 2;
    }

    uint32_t *indices = realloc(
        builder->mesh.indices,
        (size_t)capacity * sizeof(uint32_t)
    );

    if (!indices) {
        builder->failed = true;
        return false;
    }

    builder->mesh.indices = indices;
    builder->indexCapacity = capacity;

    return true;
}

static void getFaceUV(
    GeometryPoint p,
    GeometryPoint normal,
    float *u,
    float *v
) {
    if (normal.x < -0.5f) {
        // -X
        *u = -p.z;
        *v = -p.y;
    }
    else if (normal.x > 0.5f) {
        // +X
        *u = p.z;
        *v = -p.y;
    }
    else if (normal.y < -0.5f) {
        // -Y
        *u = p.x;
        *v = -p.z;
    }
    else if (normal.y > 0.5f) {
        // +Y
        *u = p.x;
        *v = p.z;
    }
    else if (normal.z < -0.5f) {
        // -Z
        *u = p.x;
        *v = -p.y;
    }
    else {
        // +Z
        *u = -p.x;
        *v = -p.y;
    }
}

static uint32_t hashTexturePosition(
    int x,
    int y,
    int z,
    VoxelFace face
) {
    uint32_t h =
        (uint32_t)x * 0x8DA6B343u ^
        (uint32_t)y * 0xD8163841u ^
        (uint32_t)z * 0xCB1AB31Fu ^
        (uint32_t)face * 0x165667B1u;

    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;

    return h;
}

static uint8_t getMaterialTextureRotation(
    const VoxelMaterial *material,
    VoxelFace face,
    int x,
    int y,
    int z
) {
    if (!material || face < 0 || face >= VOXEL_FACE_COUNT)
        return 0;

    uint8_t rotation = material->textureRotation[face] & 3u;

    if (material->randomTextureRotationMask & (1u << face)) {
        rotation += (uint8_t)(
            hashTexturePosition(x, y, z, face) & 3u
        );
    }

    return rotation & 3u;
}

static uint8_t getMaterialTextureMode(
    const VoxelMaterial *material,
    VoxelFace face
) {
    if (!material || face < 0 || face >= VOXEL_FACE_COUNT)
        return 0;

    uint8_t mode = material->textureRotation[face] & 3u;

    if (material->randomTextureRotationMask & (1u << face))
        mode |= 4u;

    return mode;
}

static bool atlasRectsEqual(
    VoxelAtlasRect a,
    VoxelAtlasRect b
) {
    return
        a.u == b.u &&
        a.v == b.v &&
        a.width == b.width &&
        a.height == b.height;
}

static bool materialsShareGreedyFace(
    const VoxelMaterial *a,
    const VoxelMaterial *b,
    VoxelFace face
) {
    if (!a || !b)
        return false;

    if (
        a->translucent != b->translucent ||
        a->opacity != b->opacity
    ) {
        return false;
    }

    if (
        getMaterialTextureMode(a, face) !=
        getMaterialTextureMode(b, face)
    ) {
        return false;
    }

    return atlasRectsEqual(
        getFaceAtlasRect(a, face),
        getFaceAtlasRect(b, face)
    );
}

static void buildGreedyMaterialKeys(
    uint8_t keys[UINT8_MAX + 1u][VOXEL_FACE_COUNT],
    bool collidableOnly
) {
    const size_t blockCount =
        voxelContentDefinitions.blockCount;

    memset(
        keys,
        0,
        (UINT8_MAX + 1u) * VOXEL_FACE_COUNT
    );

    for (
        uint16_t type = 1;
        type < blockCount;
        ++type
    ) {
        const VoxelMaterial *material =
            voxelGetMaterial((uint8_t)type);

        if (!material)
            continue;

        for (int face = 0; face < VOXEL_FACE_COUNT; ++face) {
            keys[type][face] = (uint8_t)type;

            if (collidableOnly)
                continue;

            for (
                uint16_t candidate = 1;
                candidate < type;
                ++candidate
            ) {
                const VoxelMaterial *other =
                    voxelGetMaterial((uint8_t)candidate);

                if (!other)
                    continue;

                if (materialsShareGreedyFace(
                    material,
                    other,
                    (VoxelFace)face
                )) {
                    keys[type][face] =
                        keys[candidate][face];

                    break;
                }
            }
        }
    }
}

static void rotateTextureUV(Vertex3D *vertex, uint8_t rotation)
{
    if (!vertex)
        return;

    float u = vertex->u;
    float v = vertex->v;

    switch (rotation & 3u) {
        case 1:
            vertex->u = v;
            vertex->v = -u;
            break;

        case 2:
            vertex->u = -u;
            vertex->v = -v;
            break;

        case 3:
            vertex->u = -v;
            vertex->v = u;
            break;

        default:
            break;
    }
}

static void addTriangle(
    GeometryBuilder *builder,
    GeometryPoint a,
    GeometryPoint b,
    GeometryPoint c,
    float r,
    float g,
    float blue
) {
    if (builder->failed)
        return;

    /*
     * Calculate the outward normal using the original vertex order.
     * The indices below deliberately reverse that winding.
     */
    GeometryPoint ab = subtractPoint(b, a);
    GeometryPoint ac = subtractPoint(c, a);
    GeometryPoint normal = normalizePoint(crossPoint(ab, ac));

    if (!reserveGeometry(builder, 3) ||
        !reserveIndices(builder, 3))
        return;

    uint32_t base = builder->mesh.vertexCount;

    GeometryPoint points[3] = { a, b, c };

    for (int i = 0; i < 3; ++i) {
        float u, v;

        getFaceUV(points[i], normal, &u, &v);

        Vertex3D *vertex = &builder->mesh.vertices[base + i];

        *vertex = (Vertex3D){
            .x = points[i].x,
            .y = points[i].y,
            .z = points[i].z,

            .nx = normal.x,
            .ny = normal.y,
            .nz = normal.z,

            .u = u,
            .v = v,

            .r = r,
            .g = g,
            .b = blue,
            .a = builder->alpha
        };
    }

    /* Reverse winding to match the full-cube rendering path. */
    builder->mesh.indices[builder->mesh.indexCount++] = base;
    builder->mesh.indices[builder->mesh.indexCount++] = base + 2;
    builder->mesh.indices[builder->mesh.indexCount++] = base + 1;

    builder->mesh.vertexCount += 3;
}

static void addOrientedTriangle(
    GeometryBuilder *builder,
    GeometryPoint a,
    GeometryPoint b,
    GeometryPoint c,
    GeometryPoint inside,
    float r, float g, float blue
) {
    /*
     * Calculate the normal using the original vertex order.
     * This is the normal addTriangle() will assign to the vertices.
     */
    GeometryPoint ab = subtractPoint(b, a);
    GeometryPoint ac = subtractPoint(c, a);
    GeometryPoint normal = crossPoint(ab, ac);

    GeometryPoint center = point(
        (a.x + b.x + c.x) / 3.0f,
        (a.y + b.y + c.y) / 3.0f,
        (a.z + b.z + c.z) / 3.0f
    );

    GeometryPoint towardInside = subtractPoint(inside, center);

    /*
     * The normal must point away from the interior.
     * Swap vertices if it points inward.
     */
    if (dotPoint(normal, towardInside) > 0.0f) {
        GeometryPoint temp = b;
        b = c;
        c = temp;
    }

    addTriangle(builder, a, b, c, r, g, blue);
}

static void addOrientedQuad(
    GeometryBuilder *builder,
    GeometryPoint a,
    GeometryPoint b,
    GeometryPoint c,
    GeometryPoint d,
    GeometryPoint inside,
    float r, float g, float blue
) {
    addOrientedTriangle(builder, a, b, c, inside, r, g, blue);
    addOrientedTriangle(builder, a, c, d, inside, r, g, blue);
}

static void addQuad(
    GeometryBuilder *builder,
    GeometryPoint a,
    GeometryPoint b,
    GeometryPoint c,
    GeometryPoint d,
    float r,
    float g,
    float blue
) {
    addTriangle(builder, a, b, c, r, g, blue);
    addTriangle(builder, a, c, d, r, g, blue);
}

static void addDoubleSidedQuad(
    GeometryBuilder *builder,
    GeometryPoint a,
    GeometryPoint b,
    GeometryPoint c,
    GeometryPoint d,
    float r,
    float g,
    float blue
) {
    addQuad(builder, a, b, c, d, r, g, blue);
    addQuad(builder, d, c, b, a, r, g, blue);
}

static GeometryPoint rotateDirection(
    GeometryPoint p,
    BlockRotation rotation
) {
    switch (rotation) {
        case BLOCK_ROT_90:
            return point(-p.z, p.y, p.x);

        case BLOCK_ROT_180:
            return point(-p.x, p.y, -p.z);

        case BLOCK_ROT_270:
            return point(p.z, p.y, -p.x);

        default:
            return p;
    }
}

/*
 * Rotate around the center of the voxel cell.
 * This keeps rectangular shapes inside the cell while rotating their
 * footprint and orientation.
 */
static GeometryPoint rotatePoint(
    GeometryPoint p,
    BlockRotation rotation
) {
    float x = p.x - 0.5f;
    float z = p.z - 0.5f;

    switch (rotation) {
        case BLOCK_ROT_90: {
            float oldX = x;
            x = -z;
            z = oldX;
            break;
        }

        case BLOCK_ROT_180:
            x = -x;
            z = -z;
            break;

        case BLOCK_ROT_270: {
            float oldX = x;
            x = z;
            z = -oldX;
            break;
        }

        default:
            break;
    }

    p.x = x + 0.5f;
    p.z = z + 0.5f;

    return p;
}

static GeometryPoint transformPoint(
    GeometryPoint p,
    BlockRotation rotation
) {
    return rotatePoint(p, rotation);
}

static void addBoxMasked(
    GeometryBuilder *builder,
    float x0, float y0, float z0,
    float x1, float y1, float z1,
    float r, float g, float blue,
    uint8_t faceMask
) {
    GeometryPoint p000 = point(x0, y0, z0);
    GeometryPoint p001 = point(x0, y0, z1);
    GeometryPoint p010 = point(x0, y1, z0);
    GeometryPoint p011 = point(x0, y1, z1);
    GeometryPoint p100 = point(x1, y0, z0);
    GeometryPoint p101 = point(x1, y0, z1);
    GeometryPoint p110 = point(x1, y1, z0);
    GeometryPoint p111 = point(x1, y1, z1);

    GeometryPoint inside = point(
        (x0 + x1) * 0.5f,
        (y0 + y1) * 0.5f,
        (z0 + z1) * 0.5f
    );

    if (faceMask & BOX_FACE_BOTTOM) {
        addOrientedQuad(
            builder, p000, p100, p101, p001,
            inside, r, g, blue
        );
    }

    if (faceMask & BOX_FACE_TOP) {
        addOrientedQuad(
            builder, p010, p011, p111, p110,
            inside, r, g, blue
        );
    }

    if (faceMask & BOX_FACE_NEG_X) {
        addOrientedQuad(
            builder, p000, p001, p011, p010,
            inside, r, g, blue
        );
    }

    if (faceMask & BOX_FACE_POS_X) {
        addOrientedQuad(
            builder, p100, p110, p111, p101,
            inside, r, g, blue
        );
    }

    if (faceMask & BOX_FACE_NEG_Z) {
        addOrientedQuad(
            builder, p000, p010, p110, p100,
            inside, r, g, blue
        );
    }

    if (faceMask & BOX_FACE_POS_Z) {
        addOrientedQuad(
            builder, p001, p101, p111, p011,
            inside, r, g, blue
        );
    }
}

static void addBox(
    GeometryBuilder *builder,
    float x0, float y0, float z0,
    float x1, float y1, float z1,
    float r, float g, float blue
) {
    addBoxMasked(
        builder,
        x0, y0, z0,
        x1, y1, z1,
        r, g, blue,
        BOX_FACE_ALL
    );
}

static void buildRamp(
    GeometryBuilder *builder,
    float x0, float z0,
    float x1, float z1,
    float rise,
    float r, float g, float blue
) {
    GeometryPoint a = point(x0, 0.0f, z0);
    GeometryPoint b = point(x1, 0.0f, z0);
    GeometryPoint c = point(x1, rise, z0);

    GeometryPoint d = point(x0, 0.0f, z1);
    GeometryPoint e = point(x1, 0.0f, z1);
    GeometryPoint f = point(x1, rise, z1);

    /*
     * Interior point of the triangular-prism ramp.
     */
    GeometryPoint inside = point(
        (x0 + x1) * 0.5f,
        rise / 3.0f,
        (z0 + z1) * 0.5f
    );

    /* Bottom */
    addOrientedQuad(
        builder, a, d, e, b,
        inside, r, g, blue
    );

    /* Vertical end */
    addOrientedQuad(
        builder, b, e, f, c,
        inside, r, g, blue
    );

    /* Sloping surface */
    addOrientedQuad(
        builder, a, c, f, d,
        inside, r, g, blue
    );

    /* Triangular ends */
    addOrientedTriangle(
        builder, a, b, c,
        inside, r, g, blue
    );

    addOrientedTriangle(
        builder, d, f, e,
        inside, r, g, blue
    );
}

/*
 * A tetrahedral corner slope:
 * three corners form the lower triangular base, and the fourth corner
 * is the raised peak.
 */
static void buildCornerSlope(
    GeometryBuilder *builder,
    float x0, float z0,
    float x1, float z1,
    float rise,
    float r, float g, float blue
) {
    GeometryPoint a = point(x0, 0.0f, z0);
    GeometryPoint b = point(x1, 0.0f, z0);
    GeometryPoint c = point(x0, 0.0f, z1);
    GeometryPoint d = point(x1, 0.0f, z1);

    GeometryPoint peak = point(x1, rise, z1);

    GeometryPoint inside = point(
        (x0 + x1) * 0.5f,
        rise * 0.2f,
        (z0 + z1) * 0.5f
    );

    /* Full square bottom. */
    addOrientedQuad(
        builder, a, c, d, b,
        inside, r, g, blue
    );

    /* Two vertical back faces. */
    addOrientedQuad(
        builder, a, b, peak, c,
        inside, r, g, blue
    );

    /* Sloped surfaces. */
    addOrientedTriangle(
        builder, a, b, peak,
        inside, r, g, blue
    );

    addOrientedTriangle(
        builder, b, d, peak,
        inside, r, g, blue
    );

    addOrientedTriangle(
        builder, d, c, peak,
        inside, r, g, blue
    );

    addOrientedTriangle(
        builder, c, a, peak,
        inside, r, g, blue
    );
}

/*
 * A square/rectangular pyramid with its peak centered over the base.
 */
static void buildPyramidSlope(
    GeometryBuilder *builder,
    float x0, float z0,
    float x1, float z1,
    float rise,
    float r, float g, float blue
) {
    GeometryPoint a = point(x0, 0.0f, z0);
    GeometryPoint b = point(x1, 0.0f, z0);
    GeometryPoint c = point(x1, 0.0f, z1);
    GeometryPoint d = point(x0, 0.0f, z1);

    GeometryPoint peak = point(
        (x0 + x1) * 0.5f,
        rise,
        (z0 + z1) * 0.5f
    );

    GeometryPoint inside = point(
        (x0 + x1) * 0.5f,
        rise * 0.25f,
        (z0 + z1) * 0.5f
    );

    /* Full square bottom. */
    addOrientedQuad(
        builder, a, d, c, b,
        inside, r, g, blue
    );

    /* Four sloped faces. */
    addOrientedTriangle(builder, a, b, peak, inside, r, g, blue);
    addOrientedTriangle(builder, b, c, peak, inside, r, g, blue);
    addOrientedTriangle(builder, c, d, peak, inside, r, g, blue);
    addOrientedTriangle(builder, d, a, peak, inside, r, g, blue);
}

static void buildCross(
    GeometryBuilder *builder,
    float x0, float z0,
    float x1, float z1,
    float y0, float y1,
    float r, float g, float blue
) {
    GeometryPoint a = point(x0, y0, z0);
    GeometryPoint b = point(x1, y0, z1);
    GeometryPoint c = point(x1, y1, z1);
    GeometryPoint d = point(x0, y1, z0);

    GeometryPoint e = point(x1, y0, z0);
    GeometryPoint f = point(x0, y0, z1);
    GeometryPoint topF = point(x0, y1, z1);
    GeometryPoint topE = point(x1, y1, z0);

    addDoubleSidedQuad(builder, a, b, c, d, r, g, blue);
    addDoubleSidedQuad(builder, e, f, topF, topE, r, g, blue);
}

void voxelMeshDestroy(VoxelMesh *mesh)
{
    if (!mesh)
        return;

    primitiveDestroy(&mesh->opaque);
    primitiveDestroy(&mesh->translucent);
    primitiveDestroy(&mesh->collision);

    memset(mesh, 0, sizeof(*mesh));
}

void voxelGeometryDestroy(VoxelGeometry *geometry)
{
    if (!geometry)
        return;

    SDL_free(geometry->vertices);
    SDL_free(geometry->indices);
    SDL_free(geometry->physicsIndices);

    memset(geometry, 0, sizeof(*geometry));
}

static bool voxelBuildBlockGeometryInternal(Block block, VoxelGeometry *out, uint8_t slabFaceMask) {
    if (!out)
        return false;

    memset(out, 0, sizeof(*out));

    if (!isRegisteredBlockType(block.type))
        return true;

    if (block.shape >= BLOCK_SHAPE_COUNT ||
        block.rotation >= BLOCK_ROT_COUNT ||
        block.width > BLOCK_MAX_DIMENSION ||
        block.height > BLOCK_MAX_DIMENSION ||
        block.depth > BLOCK_MAX_DIMENSION)
        return false;

    if (block.width == 0 || block.depth == 0)
        return true;

    GeometryBuilder builder = {0};

    const VoxelMaterial *material =
        voxelGetMaterial(block.type);

    builder.alpha = material->opacity;

    float r, g, blue;
    getBlockColor(block.type, &r, &g, &blue);

    float width = (float)block.width / BLOCK_UNITS_PER_VOXEL;
    float height = (float)block.height / BLOCK_UNITS_PER_VOXEL;
    float depth = (float)block.depth / BLOCK_UNITS_PER_VOXEL;
    float rise = height;

    float x0 = 0.0f;
    float x1 = width;

    float z0 = 0.0f;
    float z1 = depth;

    //Ramps and corner slopes are anchored at their raised end.
    if (
        block.shape == BLOCK_SHAPE_RAMP ||
        block.shape == BLOCK_SHAPE_CORNER_SLOPE
    ) {
        x0 = 1.0f - width;
        x1 = 1.0f;

        z0 = 1.0f - depth;
        z1 = 1.0f;
    }

    //Pyramids have a centred footprint.
    else if (block.shape == BLOCK_SHAPE_PYRAMID_SLOPE) {
        x0 = (1.0f - width) * 0.5f;
        x1 = x0 + width;

        z0 = (1.0f - depth) * 0.5f;
        z1 = z0 + depth;
    }

    switch ((BlockShape)block.shape) {
        case BLOCK_SHAPE_CUBE:
            if (height > 0.0f) {
                addBox(
                    &builder,
                    x0, 0.0f, z0,
                    x1, height, z1,
                    r, g, blue
                );
            }
            break;
        case BLOCK_SHAPE_SLAB: {
            if (height <= 0.0f)
                break;

            addBoxMasked(
                &builder,
                x0, 0.0f, z0,
                x1, height, z1,
                r, g, blue,
                slabFaceMask
            );
            break;
        }
        case BLOCK_SHAPE_RAMP:
            if (rise > 0.0f) {
                buildRamp(
                    &builder,
                    x0, z0,
                    x1, z1,
                    rise,
                    r, g, blue
                );
            }
            break;
        case BLOCK_SHAPE_CROSS:
            if (height > 0.0f) {
                buildCross(
                    &builder,
                    x0, z0,
                    x1, z1,
                    0.0f, height,
                    r, g, blue
                );
            }
            break;
        case BLOCK_SHAPE_CORNER_SLOPE:
            if (rise > 0.0f) {
                buildCornerSlope(
                    &builder,
                    x0, z0,
                    x1, z1,
                    rise,
                    r, g, blue
                );
            }
            break;
        case BLOCK_SHAPE_PYRAMID_SLOPE:
            if (rise > 0.0f) {
                buildPyramidSlope(
                    &builder,
                    x0, z0,
                    x1, z1,
                    rise,
                    r, g, blue
                );
            }
            break;
        default:
            builder.failed = true;
            break;
    }

    if (builder.failed) {
        voxelGeometryDestroy(&builder.mesh);
        return false;
    }

    bool flipped = blockIsFlipped(block);

    bool directionalFlip =
        flipped &&
        (
            block.shape == BLOCK_SHAPE_RAMP ||
            block.shape == BLOCK_SHAPE_CORNER_SLOPE
        );

    bool verticalFlip = flipped && !directionalFlip;

    BlockRotation yaw = blockYawRotation(block);

    for (uint32_t i = 0; i < builder.mesh.vertexCount; ++i) {
        Vertex3D *v = &builder.mesh.vertices[i];

        GeometryPoint position = point(
            directionalFlip ? 1.0f - v->x : v->x,
            verticalFlip ? 1.0f - v->y : v->y,
            v->z
        );

        GeometryPoint rotated = transformPoint(position, yaw);

        v->x = rotated.x;
        v->y = rotated.y;
        v->z = rotated.z;

        GeometryPoint normal = point(
            directionalFlip ? -v->nx : v->nx,
            verticalFlip ? -v->ny : v->ny,
            v->nz
        );

        normal = rotateDirection(normal, yaw);

        v->nx = normal.x;
        v->ny = normal.y;
        v->nz = normal.z;

        
        VoxelFace face = getFaceFromNormal(normal);

        getFaceUV(
            point(v->x, v->y, v->z),
            normal,
            &v->u,
            &v->v
        );

        if (
            block.shape == BLOCK_SHAPE_SLAB &&
            material->slabSideTextureFullHeight &&
            face != VOXEL_FACE_NEG_Y &&
            face != VOXEL_FACE_POS_Y
        ) {
            const float uvOffset = 1.0f - height;

            v->v += verticalFlip
                ? uvOffset
                : -uvOffset;
        }

        VoxelAtlasRect atlasRect = getFaceAtlasRect(
            material,
            face
        );

        v->atlasU = atlasRect.u;
        v->atlasV = atlasRect.v;
        v->atlasWidth = atlasRect.width;
        v->atlasHeight = atlasRect.height;
    }

    if (flipped) {
        for (uint32_t i = 0; i < builder.mesh.indexCount; i += 3) {
            uint32_t temp = builder.mesh.indices[i + 1];

            builder.mesh.indices[i + 1] =
                builder.mesh.indices[i + 2];

            builder.mesh.indices[i + 2] = temp;
        }
    }

    *out = builder.mesh;
    return true;
}

bool voxelBuildBlockGeometry(Block block, VoxelGeometry *out)
{
    return voxelBuildBlockGeometryInternal(
        block,
        out,
        BOX_FACE_ALL
    );
}

bool voxelBlockHasCollision(Block block)
{
    if (
        !isRegisteredBlockType(block.type)
    ) {
        return false;
    }

    if (block.shape == BLOCK_SHAPE_CROSS)
        return false;

    return voxelGetMaterial(block.type)->collidable;
}

static bool isFullCube(Block block)
{
    return
        isRegisteredBlockType(block.type) &&
        block.shape == BLOCK_SHAPE_CUBE &&
        block.width == BLOCK_MAX_DIMENSION &&
        block.height == BLOCK_MAX_DIMENSION &&
        block.depth == BLOCK_MAX_DIMENSION;
}

static bool isFullOccludingCube(Block block)
{
    return isFullCube(block) &&
        voxelGetMaterial(block.type)->occludesOpaque;
}

static bool slabFaceOccludedBySlab(
    Block current,
    Block neighbor,
    bool xFace
) {
    if (
        current.shape != BLOCK_SHAPE_SLAB ||
        neighbor.shape != BLOCK_SHAPE_SLAB
    ) {
        return false;
    }

    if (
        !isRegisteredBlockType(current.type) ||
        !isRegisteredBlockType(neighbor.type)
    ) {
        return false;
    }

    int currentWidth = current.width;
    int currentDepth = current.depth;
    int neighborWidth = neighbor.width;
    int neighborDepth = neighbor.depth;

    if (
        blockYawRotation(current) == BLOCK_ROT_90 ||
        blockYawRotation(current) == BLOCK_ROT_270
    ) {
        int temporary = currentWidth;
        currentWidth = currentDepth;
        currentDepth = temporary;
    }

    if (
        blockYawRotation(neighbor) == BLOCK_ROT_90 ||
        blockYawRotation(neighbor) == BLOCK_ROT_270
    ) {
        int temporary = neighborWidth;
        neighborWidth = neighborDepth;
        neighborDepth = temporary;
    }

    /*
     * Both slabs must reach the shared cell boundary.
     * Their perpendicular footprints must match exactly.
     */
    if (xFace) {
        if (
            currentWidth != BLOCK_MAX_DIMENSION ||
            neighborWidth != BLOCK_MAX_DIMENSION ||
            currentDepth != neighborDepth
        ) {
            return false;
        }
    }
    else {
        if (
            currentDepth != BLOCK_MAX_DIMENSION ||
            neighborDepth != BLOCK_MAX_DIMENSION ||
            currentWidth != neighborWidth
        ) {
            return false;
        }
    }

    int currentBottom = blockIsFlipped(current)
        ? BLOCK_MAX_DIMENSION - current.height
        : 0;

    int currentTop = blockIsFlipped(current)
        ? BLOCK_MAX_DIMENSION
        : current.height;

    int neighborBottom = blockIsFlipped(neighbor)
        ? BLOCK_MAX_DIMENSION - neighbor.height
        : 0;

    int neighborTop = blockIsFlipped(neighbor)
        ? BLOCK_MAX_DIMENSION
        : neighbor.height;

    /*
     * The neighbor must cover the entire vertical extent
     * of this face. Partial coverage must remain visible.
     */
    if (
        neighborBottom > currentBottom ||
        neighborTop < currentTop
    ) {
        return false;
    }

    const VoxelMaterial *currentMaterial =
        voxelGetMaterial(current.type);

    const VoxelMaterial *neighborMaterial =
        voxelGetMaterial(neighbor.type);

    if (neighborMaterial->occludesOpaque)
        return true;

    /*
     * Identical translucent materials can share an
     * internal boundary without rendering both faces.
     */
    return currentMaterial->translucent &&
        neighborMaterial->translucent &&
        current.type == neighbor.type;
}

static bool blockTopFaceOccluded(
    const Block blocks[CORNER_PADDED_VOLUME],
    int x,
    int y,
    int z
) {
    Block current = blocks[
        CORNER_BLOCK_INDEX(x, y, z)
    ];

    Block neighbor = blocks[
        CORNER_BLOCK_INDEX(x, y + 1, z)
    ];

    if (
        !isRegisteredBlockType(neighbor.type)
    ) {
        return false;
    }

    if (!isFullCube(neighbor))
        return false;

    const VoxelMaterial *currentMaterial =
        voxelGetMaterial(current.type);

    const VoxelMaterial *neighborMaterial =
        voxelGetMaterial(neighbor.type);

    if (neighborMaterial->occludesOpaque)
        return true;

    return currentMaterial->translucent &&
        neighborMaterial->translucent;
}

static uint8_t getSlabFaceMask(
    const Block blocks[CORNER_PADDED_VOLUME],
    Block block,
    int x, int y, int z
) {
    uint8_t mask = BOX_FACE_ALL;

    int width = block.width;
    int depth = block.depth;

    /*
     * Rotation swaps the X and Z footprint dimensions.
     */
    if (
        blockYawRotation(block) == BLOCK_ROT_90 ||
        blockYawRotation(block) == BLOCK_ROT_270
    ) {
        int temporary = width;
        width = depth;
        depth = temporary;
    }

    /*
     * Only faces that actually reach a voxel boundary can
     * be covered by a neighboring voxel.
     */
    if (width == BLOCK_MAX_DIMENSION) {
        Block neighbor = blocks[
            CORNER_BLOCK_INDEX(x - 1, y, z)
        ];

        if (slabFaceOccludedBySlab(block, neighbor, true) ||
            isFullOccludingCube(neighbor)) {
            mask &= ~BOX_FACE_NEG_X;
        }

        neighbor = blocks[
            CORNER_BLOCK_INDEX(x + 1, y, z)
        ];

        if (slabFaceOccludedBySlab(block, neighbor, true) ||
            isFullOccludingCube(neighbor)) {
            mask &= ~BOX_FACE_POS_X;
        }
    }

    if (depth == BLOCK_MAX_DIMENSION) {
        Block neighbor = blocks[
            CORNER_BLOCK_INDEX(x, y, z - 1)
        ];

        if (slabFaceOccludedBySlab(block, neighbor, false) ||
            isFullOccludingCube(neighbor)) {
            mask &= ~BOX_FACE_NEG_Z;
        }

        neighbor = blocks[
            CORNER_BLOCK_INDEX(x, y, z + 1)
        ];

        if (slabFaceOccludedBySlab(block, neighbor, false) ||
            isFullOccludingCube(neighbor)) {
            mask &= ~BOX_FACE_POS_Z;
        }
    }

    bool flipped = blockIsFlipped(block);

if (flipped) {
    if (blockTopFaceOccluded(blocks, x, y, z))
        mask &= ~BOX_FACE_BOTTOM;
    } else {
        /*
        * Normal slabs have their top at their local height.
        */
        Block neighbor = blocks[
            CORNER_BLOCK_INDEX(x, y + 1, z)
        ];

        if (
            block.height == BLOCK_MAX_DIMENSION &&
            blockTopFaceOccluded(blocks, x, y, z)
        ) {
            mask &= ~BOX_FACE_TOP;
        }

        if (isFullOccludingCube(blocks[
            CORNER_BLOCK_INDEX(x, y - 1, z)
        ])) {
            mask &= ~BOX_FACE_BOTTOM;
        }
    }

    return mask;
}

/*
 * Decide whether the face belonging to currentBlock is visible
 * when it borders neighborBlock.
 */
static bool shouldRenderCubeFace(Block currentBlock, Block neighborBlock)
{
    if (!isFullCube(neighborBlock))
        return true;

    const VoxelMaterial *current =
        voxelGetMaterial(currentBlock.type);

    const VoxelMaterial *neighbor =
        voxelGetMaterial(neighborBlock.type);

    if (!current && !neighbor) {
        return false;
    }

    /* Opaque neighbours hide faces behind them. */
    if (neighbor->occludesOpaque)
        return false;

    /*
     * Identical translucent cubes share an internal boundary.
     * Different translucent materials retain their interface.
     */
    if (current->translucent &&
        neighbor->translucent &&
        currentBlock.type == neighborBlock.type)
        return false;

    return true;
}

/*
 * Append a quad using four shared vertices and six indices.
 *
 * Normals are explicitly supplied, so reversing the triangle winding
 * for the renderer does not affect lighting.
 */
static void addIndexedQuad(
    GeometryBuilder *builder,
    GeometryPoint a,
    GeometryPoint b,
    GeometryPoint c,
    GeometryPoint d,
    GeometryPoint normal,
    VoxelAtlasRect atlasRect,
    uint8_t textureMode,
    float r,
    float g,
    float blue
) {
    if (builder->failed)
        return;

    if (!reserveGeometry(builder, 4) ||
        !reserveIndices(builder, 6))
        return;

    uint32_t base = builder->mesh.vertexCount;

    GeometryPoint points[4] = {
        a, b, c, d
    };

    for (int i = 0; i < 4; ++i) {
        Vertex3D *v = &builder->mesh.vertices[base + i];

        float u, texV;

        getFaceUV(points[i], normal, &u, &texV);

        *v = (Vertex3D) {
            .x = points[i].x,
            .y = points[i].y,
            .z = points[i].z,

            .nx = normal.x,
            .ny = normal.y,
            .nz = normal.z,

            .u = u,
            .v = texV,

            .r = r,
            .g = g,
            .b = blue,
            .a = builder->alpha,

            .atlasU = atlasRect.u,
            .atlasV = atlasRect.v,
            .atlasWidth = atlasRect.width,
            .atlasHeight = atlasRect.height,

            .textureMode = (float)textureMode
        };
    }

    uint32_t *indices =
        &builder->mesh.indices[builder->mesh.indexCount];

    indices[0] = base;
    indices[1] = base + 2;
    indices[2] = base + 1;

    indices[3] = base;
    indices[4] = base + 3;
    indices[5] = base + 2;

    builder->mesh.vertexCount += 4;
    builder->mesh.indexCount += 6;
}

static void emitGreedySlabTopFace(
    GeometryBuilder *builder,
    int y,
    int topOffset,
    int x,
    int z,
    int width,
    int depth,
    uint8_t blockType,
    uint8_t textureMode
) {
    float r, g, blue;

    getBlockColor(
        (BlockType)blockType,
        &r, &g, &blue
    );

    float topY = (float)y +
        (float)topOffset / BLOCK_UNITS_PER_VOXEL;

    GeometryPoint a = point(
        (float)x, topY, (float)z
    );

    GeometryPoint b = point(
        (float)x, topY, (float)(z + depth)
    );

    GeometryPoint c = point(
        (float)(x + width), topY, (float)(z + depth)
    );

    GeometryPoint d = point(
        (float)(x + width), topY, (float)z
    );

    const VoxelMaterial *material =
        voxelGetMaterial(blockType);
    
    if (!material) {
        SDL_Log("Got invalid material! At emitting greedy slab top face!");
        return;
    }

    builder->alpha = material->opacity;

    VoxelAtlasRect atlasRect = getFaceAtlasRect(
        material,
        VOXEL_FACE_POS_Y
    );

    addIndexedQuad(
        builder,
        a, b, c, d,
        point(0.0f, 1.0f, 0.0f),
        atlasRect,
        textureMode,
        r, g, blue
    );
}

/*
 * Builds only the exposed faces of a full cube.
 *
 * The padded block array means that neighbouring cells are available
 * even when the current block lies on a corner boundary.
 */
static void emitGreedyCubeFace(
    GeometryBuilder *builder,
    int axis,
    int side,
    int slice,
    int u,
    int v,
    int width,
    int height,
    uint8_t blockType,
    uint8_t textureMode
) {
    float r, g, blue;

    getBlockColor(
        (BlockType)blockType,
        &r,
        &g,
        &blue
    );

    GeometryPoint a, b, c, d, normal;

    /*
     * Axis 0: X-facing surfaces.
     * U = Z, V = Y.
     */
    if (axis == 0) {
        float x = (float)(side < 0 ? slice : slice + 1);

        float z0 = (float)u;
        float z1 = (float)(u + width);

        float y0 = (float)v;
        float y1 = (float)(v + height);

        if (side < 0) {
            a = point(x, y0, z0);
            b = point(x, y0, z1);
            c = point(x, y1, z1);
            d = point(x, y1, z0);

            normal = point(-1.0f, 0.0f, 0.0f);
        }
        else {
            a = point(x, y0, z0);
            b = point(x, y1, z0);
            c = point(x, y1, z1);
            d = point(x, y0, z1);

            normal = point(1.0f, 0.0f, 0.0f);
        }
    }

    /*
     * Axis 1: Y-facing surfaces.
     * U = X, V = Z.
     */
    else if (axis == 1) {
        float y = (float)(side < 0 ? slice : slice + 1);

        float x0 = (float)u;
        float x1 = (float)(u + width);

        float z0 = (float)v;
        float z1 = (float)(v + height);

        if (side < 0) {
            a = point(x0, y, z0);
            b = point(x1, y, z0);
            c = point(x1, y, z1);
            d = point(x0, y, z1);

            normal = point(0.0f, -1.0f, 0.0f);
        }
        else {
            a = point(x0, y, z0);
            b = point(x0, y, z1);
            c = point(x1, y, z1);
            d = point(x1, y, z0);

            normal = point(0.0f, 1.0f, 0.0f);
        }
    }

    /*
     * Axis 2: Z-facing surfaces.
     * U = X, V = Y.
     */
    else {
        float z = (float)(side < 0 ? slice : slice + 1);

        float x0 = (float)u;
        float x1 = (float)(u + width);

        float y0 = (float)v;
        float y1 = (float)(v + height);

        if (side < 0) {
            a = point(x0, y0, z);
            b = point(x0, y1, z);
            c = point(x1, y1, z);
            d = point(x1, y0, z);

            normal = point(0.0f, 0.0f, -1.0f);
        }
        else {
            a = point(x0, y0, z);
            b = point(x1, y0, z);
            c = point(x1, y1, z);
            d = point(x0, y1, z);

            normal = point(0.0f, 0.0f, 1.0f);
        }
    }

    const VoxelMaterial *material =
        voxelGetMaterial(blockType);

    if (!material) {
        SDL_Log("Got invalid material! While emitting greedy cube face");
        return;
    }
    VoxelFace face;

    if (axis == 0) {
        face = side < 0
            ? VOXEL_FACE_NEG_X
            : VOXEL_FACE_POS_X;
    }
    else if (axis == 1) {
        face = side < 0
            ? VOXEL_FACE_NEG_Y
            : VOXEL_FACE_POS_Y;
    }
    else {
        face = side < 0
            ? VOXEL_FACE_NEG_Z
            : VOXEL_FACE_POS_Z;
    }

    VoxelAtlasRect atlasRect = getFaceAtlasRect(
        material,
        face
    );

    builder->alpha = material->opacity;

    addIndexedQuad(
        builder,
        a, b, c, d,
        normal,
        atlasRect,
        (uint8_t)(textureMode | 8u),
        r, g, blue
    );
}

static void buildGreedyCubeFaces(
    GeometryBuilder *builder,
    const Block blocks[CORNER_PADDED_VOLUME],
    bool translucentBatch,
    bool collidableOnly
) {
    uint8_t mask[CORNER_SIZE * CORNER_SIZE];

    uint8_t materialKeys[
        UINT8_MAX + 1u
    ][VOXEL_FACE_COUNT];

    buildGreedyMaterialKeys(
        materialKeys,
        collidableOnly
    );

    /*
     * Process all three axes, both directions, and every
     * slice along the selected axis.
     */
    for (int axis = 0; axis < 3; ++axis) {
        for (int side = -1; side <= 1; side += 2) {
            for (int slice = 0; slice < CORNER_SIZE; ++slice) {

                memset(mask, 0, sizeof(mask));

                /*
                 * Construct a 2D visibility mask for this slice.
                 *
                 * A nonzero entry represents an exposed face.
                 * Its value is the block type, so different
                 * materials cannot be merged together.
                 */
                for (int v = 0; v < CORNER_SIZE; ++v) {
                    for (int u = 0; u < CORNER_SIZE; ++u) {
                        int x, y, z;

                        if (axis == 0) {
                            x = slice;
                            y = v;
                            z = u;
                        }
                        else if (axis == 1) {
                            x = u;
                            y = slice;
                            z = v;
                        }
                        else {
                            x = u;
                            y = v;
                            z = slice;
                        }

                        Block block = blocks[
                            CORNER_BLOCK_INDEX(x, y, z)
                        ];

                        if (!isFullCube(block))
                            continue;

                        const VoxelMaterial *material =
                            voxelGetMaterial(block.type);
                        if (!material) {
                            SDL_Log("Got invalid material! At building chunk greedy mesh");
                            continue;
                        }

                        if (material->translucent != translucentBatch)
                            continue;

                        if (collidableOnly && !material->collidable)
                            continue;

                        int nx = x;
                        int ny = y;
                        int nz = z;

                        if (axis == 0)
                            nx += side;
                        else if (axis == 1)
                            ny += side;
                        else
                            nz += side;

                        Block neighbor = blocks[
                            CORNER_BLOCK_INDEX(nx, ny, nz)
                        ];

                        if (
                            axis == 1 &&
                            side > 0 &&
                            blockTopFaceOccluded(blocks, x, y, z)
                        ) {
                            continue;
                        }

                        if (!shouldRenderCubeFace(block, neighbor))
                            continue;

                        VoxelFace face;

                        if (axis == 0) {
                            face = side < 0
                                ? VOXEL_FACE_NEG_X
                                : VOXEL_FACE_POS_X;
                        }
                        else if (axis == 1) {
                            face = side < 0
                                ? VOXEL_FACE_NEG_Y
                                : VOXEL_FACE_POS_Y;
                        }
                        else {
                            face = side < 0
                                ? VOXEL_FACE_NEG_Z
                                : VOXEL_FACE_POS_Z;
                        }

                        mask[v * CORNER_SIZE + u] =
                            materialKeys[block.type][face];
                    }
                }

                /*
                 * Greedily combine adjacent faces with the
                 * same block type into rectangles.
                 */
                for (int v = 0; v < CORNER_SIZE; ++v) {
                    for (int u = 0; u < CORNER_SIZE;) {
                        uint8_t blockType =
                            mask[v * CORNER_SIZE + u];

                        if (blockType == BLOCK_AIR) {
                            ++u;
                            continue;
                        }

                        /*
                         * Find the maximum horizontal width.
                         */
                        int width = 1;

                        while (
                            u + width < CORNER_SIZE &&
                            mask[
                                v * CORNER_SIZE +
                                u + width
                            ] == blockType
                        ) {
                            ++width;
                        }

                        /*
                         * Extend the rectangle vertically
                         * while every cell in the next row
                         * matches the same material.
                         */
                        int height = 1;

                        for (;;) {
                            if (v + height >= CORNER_SIZE)
                                break;

                            bool matches = true;

                            for (int dx = 0; dx < width; ++dx) {
                                if (
                                    mask[
                                        (v + height) * CORNER_SIZE +
                                        u + dx
                                    ] != blockType
                                ) {
                                    matches = false;
                                    break;
                                }
                            }

                            if (!matches)
                                break;

                            ++height;
                        }

                        /*
                         * Consume the rectangle.
                         */
                        for (int dy = 0; dy < height; ++dy) {
                            for (int dx = 0; dx < width; ++dx) {
                                mask[
                                    (v + dy) *
                                    CORNER_SIZE +
                                    u + dx
                                ] = BLOCK_AIR;
                            }
                        }

                        const VoxelMaterial *material =
                            voxelGetMaterial(blockType);

                        VoxelFace face;

                        if (axis == 0) {
                            face = side < 0
                                ? VOXEL_FACE_NEG_X
                                : VOXEL_FACE_POS_X;
                        }
                        else if (axis == 1) {
                            face = side < 0
                                ? VOXEL_FACE_NEG_Y
                                : VOXEL_FACE_POS_Y;
                        }
                        else {
                            face = side < 0
                                ? VOXEL_FACE_NEG_Z
                                : VOXEL_FACE_POS_Z;
                        }

                        uint8_t textureMode = collidableOnly
                            ? 0
                            : getMaterialTextureMode(material, face);

                        emitGreedyCubeFace(
                            builder,
                            axis,
                            side,
                            slice,
                            u,
                            v,
                            width,
                            height,
                            blockType,
                            textureMode
                        );

                        if (builder->failed)
                            return;

                        u += width;
                    }
                }
            }
        }
    }
}

static void buildGreedySlabTopFaces(
    GeometryBuilder *builder,
    const Block blocks[CORNER_PADDED_VOLUME],
    bool translucentBatch,
    bool collidableOnly,
    const uint16_t slabOffsets[CORNER_SIZE]
) {
    uint8_t mask[CORNER_SIZE * CORNER_SIZE];

    uint8_t materialKeys[
        UINT8_MAX + 1u
    ][VOXEL_FACE_COUNT];

    buildGreedyMaterialKeys(
        materialKeys,
        collidableOnly
    );
    for (int y = 0; y < CORNER_SIZE; ++y) {
        for (
            int topOffset = 1;
            topOffset <= BLOCK_MAX_DIMENSION;
            ++topOffset
        ) {
            if (!(slabOffsets[y] & (1u << topOffset)))
                continue;

            memset(mask, 0, sizeof(mask));
            for (int z = 0; z < CORNER_SIZE; ++z) {
                for (int x = 0; x < CORNER_SIZE; ++x) {
                    Block block = blocks[
                        CORNER_BLOCK_INDEX(x, y, z)
                    ];

                    if (
                        !isRegisteredBlockType(block.type) ||
                        block.shape != BLOCK_SHAPE_SLAB ||
                        block.width != BLOCK_MAX_DIMENSION ||
                        block.depth != BLOCK_MAX_DIMENSION
                    ) {
                        continue;
                    }

                    const VoxelMaterial *material =
                        voxelGetMaterial(block.type);

                    if (!material) {
                        SDL_Log("Received invalid voxel material! When trying to build top slab face");
                        continue;
                    }

                    if (material->translucent != translucentBatch)
                        continue;

                    if (collidableOnly && !material->collidable)
                        continue;

                    int blockTopOffset = blockIsFlipped(block)
                        ? BLOCK_MAX_DIMENSION
                        : block.height;

                    if (blockTopOffset != topOffset)
                        continue;

                    uint8_t faceMask = getSlabFaceMask(
                        blocks,
                        block,
                        x, y, z
                    );

                    uint8_t topFace = blockIsFlipped(block)
                        ? BOX_FACE_BOTTOM
                        : BOX_FACE_TOP;

                    if (!(faceMask & topFace))
                        continue;

                    mask[z * CORNER_SIZE + x] =
                        materialKeys[
                            block.type
                        ][VOXEL_FACE_POS_Y];
                }
            }

            /*
             * Greedily merge adjacent top faces with the
             * same block type, rotation and vertical position.
             */
            for (int z = 0; z < CORNER_SIZE; ++z) {
                for (int x = 0; x < CORNER_SIZE;) {
                   uint8_t blockType =
                        mask[z * CORNER_SIZE + x];

                    if (blockType == BLOCK_AIR) {
                        ++x;
                        continue;
                    }

                    /*
                     * Find the maximum horizontal width.
                     */
                    int width = 1;

                    while (
                        x + width < CORNER_SIZE &&
                        mask[
                            z * CORNER_SIZE + x + width
                        ] == blockType
                    ) {
                        ++width;
                    }

                    /*
                     * Extend the rectangle in depth while
                     * every cell has the exact same mask value.
                     */
                    int depth = 1;

                    for (;;) {
                        if (z + depth >= CORNER_SIZE)
                            break;

                        bool matches = true;

                        for (int dx = 0; dx < width; ++dx) {
                            if (
                                mask[
                                    (z + depth) * CORNER_SIZE +
                                    x + dx
                                ] != blockType
                            ) {
                                matches = false;
                                break;
                            }
                        }

                        if (!matches)
                            break;

                        ++depth;
                    }

                    /*
                     * Consume the rectangle.
                     */
                    for (int dz = 0; dz < depth; ++dz) {
                        for (int dx = 0; dx < width; ++dx) {
                            mask[
                                (z + dz) * CORNER_SIZE +
                                x + dx
                            ] = 0;
                        }
                    }

                    const VoxelMaterial *material =
                        voxelGetMaterial(blockType);

                    uint8_t textureMode = collidableOnly
                        ? 0
                        : getMaterialTextureMode(
                            material,
                            VOXEL_FACE_POS_Y
                        );

                    emitGreedySlabTopFace(
                        builder,
                        y,
                        topOffset,
                        x,
                        z,
                        width,
                        depth,
                        blockType,
                        textureMode
                    );

                    if (builder->failed)
                        return;

                    x += width;
                }
            }
        }
    }
}

static bool appendMesh(
    GeometryBuilder *builder,
    const Mesh *source,
    float offsetX,
    float offsetY,
    float offsetZ
) {
    if (!source || source->vertexCount == 0)
        return true;

    if (source->vertexCount > UINT32_MAX - builder->mesh.vertexCount ||
        source->indexCount > UINT32_MAX - builder->mesh.indexCount) {
        builder->failed = true;
        return false;
    }

    if (!reserveGeometry(builder, source->vertexCount) ||
        !reserveIndices(builder, source->indexCount))
        return false;

    uint32_t vertexBase = builder->mesh.vertexCount;

    for (uint32_t i = 0; i < source->vertexCount; ++i) {
        Vertex3D vertex = source->vertices[i];

        vertex.x += offsetX;
        vertex.y += offsetY;
        vertex.z += offsetZ;

        builder->mesh.vertices[vertexBase + i] = vertex;
    }

    for (uint32_t i = 0; i < source->indexCount; ++i) {
        uint32_t index = source->indices[i];

        if (index >= source->vertexCount) {
            builder->failed = true;
            return false;
        }

        builder->mesh.indices[builder->mesh.indexCount + i] =
            vertexBase + index;
    }

    builder->mesh.vertexCount += source->vertexCount;
    builder->mesh.indexCount += source->indexCount;

    return true;
}

static bool buildPhysicsIndices(Mesh *mesh)
{
    if (!mesh)
        return false;

    if (mesh->indexCount == 0)
        return true;

    if (mesh->indexCount % 3 != 0)
        return false;

    if (mesh->indexCount > INT32_MAX)
        return false;

    int32_t *indices = SDL_malloc(
        (size_t)mesh->indexCount * sizeof(int32_t)
    );

    if (!indices)
        return false;

    for (uint32_t i = 0; i < mesh->indexCount; i += 3) {
        uint32_t a = mesh->indices[i];
        uint32_t b = mesh->indices[i + 1];
        uint32_t c = mesh->indices[i + 2];

        if (
            a >= mesh->vertexCount ||
            b >= mesh->vertexCount ||
            c >= mesh->vertexCount ||
            a > INT32_MAX ||
            b > INT32_MAX ||
            c > INT32_MAX
        ) {
            SDL_free(indices);
            return false;
        }

        /*
         * Reverse winding to match Box3D's collision convention.
         */
        indices[i]     = (int32_t)a;
        indices[i + 1] = (int32_t)c;
        indices[i + 2] = (int32_t)b;
    }

    mesh->physicsIndices = indices;

    return true;
}

typedef struct {
    bool hasBlocks;
    bool hasCubes[2];                   /* [translucent] */
    bool hasSlabs[2];                   /* [translucent] */
    uint16_t slabOffsets[CORNER_SIZE];  /* bit n: a slab top at offset n */
} CornerContents;

static CornerContents scanCornerContents(
    const Block blocks[CORNER_PADDED_VOLUME]
) {
    CornerContents contents = {0};

    for (int z = 0; z < CORNER_SIZE; ++z) {
        for (int y = 0; y < CORNER_SIZE; ++y) {
            for (int x = 0; x < CORNER_SIZE; ++x) {
                Block block = blocks[CORNER_BLOCK_INDEX(x, y, z)];

                if (block.type == BLOCK_AIR)
                    continue;

                contents.hasBlocks = true;

                const VoxelMaterial *material =
                    voxelGetMaterial(block.type);

                if (!material)
                    continue;

                const int batch = material->translucent ? 1 : 0;

                if (isFullCube(block)) {
                    contents.hasCubes[batch] = true;
                }
                else if (
                    block.shape == BLOCK_SHAPE_SLAB &&
                    block.width == BLOCK_MAX_DIMENSION &&
                    block.depth == BLOCK_MAX_DIMENSION
                ) {
                    const unsigned offset = blockIsFlipped(block)
                        ? BLOCK_MAX_DIMENSION
                        : block.height;

                    contents.hasSlabs[batch] = true;
                    contents.slabOffsets[y] |= (uint16_t)(1u << offset);
                }
            }
        }
    }

    return contents;
}

static bool voxelBuildMeshInternal(
    const Block blocks[CORNER_PADDED_VOLUME],
    VoxelMesh *out,
    bool buildRenderMesh,
    bool buildCollisionMesh
) {
    if (!out)
        return false;

    memset(out, 0, sizeof(*out));

    static const Block emptyBlocks[CORNER_PADDED_VOLUME] = {0};

    if (!blocks)
        blocks = emptyBlocks;

    GeometryBuilder opaque = { .alpha = 1.0f };
    GeometryBuilder translucent = { .alpha = 1.0f };
    GeometryBuilder collision = { .alpha = 1.0f };

    const CornerContents contents = scanCornerContents(blocks);

    if (!contents.hasBlocks)
        return true;

    /* Cubes first, then slabs, to keep the original vertex order. */
    for (int batch = 0; batch < 2; ++batch) {
        if (!contents.hasCubes[batch])
            continue;

        if (buildRenderMesh) {
            buildGreedyCubeFaces(
                batch ? &translucent : &opaque, blocks, batch, false);
        }

        if (buildCollisionMesh)
            buildGreedyCubeFaces(&collision, blocks, batch, true);
    }

    for (int batch = 0; batch < 2; ++batch) {
        if (!contents.hasSlabs[batch])
            continue;

        if (buildRenderMesh) {
            buildGreedySlabTopFaces(
                batch ? &translucent : &opaque,
                blocks, batch, false, contents.slabOffsets);
        }

        if (buildCollisionMesh) {
            buildGreedySlabTopFaces(
                &collision, blocks, batch, true, contents.slabOffsets);
        }
    }

    if (
        opaque.failed ||
        translucent.failed ||
        collision.failed
    ) {
        goto fail;
    }

    for (int z = 0; z < CORNER_SIZE; ++z) {
        for (int y = 0; y < CORNER_SIZE; ++y) {
            for (int x = 0; x < CORNER_SIZE; ++x) {
                Block block = blocks[
                    CORNER_BLOCK_INDEX(x, y, z)
                ];

                if (!isRegisteredBlockType(block.type))
                    continue;

                if (isFullCube(block))
                    continue;

                const VoxelMaterial *material =
                    voxelGetMaterial(block.type);

                if (!material) {
                    SDL_Log("Received invalid voxel material! When trying to build corner mesh");
                    return false;
                }
                if (!buildRenderMesh && !material->collidable)
                    continue;

                VoxelGeometry geometry = {0};

                uint8_t faceMask = BOX_FACE_ALL;

                if (block.shape == BLOCK_SHAPE_SLAB) {
                    faceMask = getSlabFaceMask(
                        blocks,
                        block,
                        x, y, z
                    );
                }

                if (
                    block.width == BLOCK_MAX_DIMENSION &&
                    block.depth == BLOCK_MAX_DIMENSION
                ) {
                    faceMask &= ~(
                        blockIsFlipped(block)
                            ? BOX_FACE_BOTTOM
                            : BOX_FACE_TOP
                    );
                }

                if (!voxelBuildBlockGeometryInternal(
                    block,
                    &geometry,
                    faceMask
                )) {
                    goto fail;
                }

                if (buildRenderMesh) {
                    for (uint32_t i = 0; i < geometry.vertexCount; ++i) {
                        Vertex3D *vertex = &geometry.vertices[i];

                        GeometryPoint normal = point(
                            vertex->nx,
                            vertex->ny,
                            vertex->nz
                        );

                        VoxelFace face = getFaceFromNormal(normal);

                        uint8_t rotation = getMaterialTextureRotation(
                            material,
                            face,
                            x, y, z
                        );

                        rotateTextureUV(vertex, rotation);
                    }
                }

                bool success = true;

                if (buildRenderMesh) {
                    GeometryBuilder *destination =
                        material->translucent
                            ? &translucent
                            : &opaque;

                    success = appendMesh(
                        destination,
                        &geometry,
                        (float)x,
                        (float)y,
                        (float)z
                    );
                }

                if (
                    success &&
                    buildCollisionMesh &&
                    material->collidable
                ) {
                    success = appendMesh(
                        &collision,
                        &geometry,
                        (float)x,
                        (float)y,
                        (float)z
                    );
                }

                voxelGeometryDestroy(&geometry);

                if (!success)
                    goto fail;
            }
        }
    }

    if (
        buildCollisionMesh &&
        !buildPhysicsIndices(&collision.mesh)
    ) {
        goto fail;
    }

    if (buildRenderMesh) {
        out->opaque = opaque.mesh;
        out->translucent = translucent.mesh;

        memset(&opaque.mesh, 0, sizeof(opaque.mesh));
        memset(&translucent.mesh, 0, sizeof(translucent.mesh));
    }

    if (buildCollisionMesh) {
        out->collision = collision.mesh;
        memset(&collision.mesh, 0, sizeof(collision.mesh));
    }

    return true;

fail:
    voxelGeometryDestroy(&opaque.mesh);
    voxelGeometryDestroy(&translucent.mesh);
    voxelGeometryDestroy(&collision.mesh);

    return false;
}

bool voxelBuildMeshFromBlocks(
    const Block blocks[CORNER_PADDED_VOLUME],
    VoxelMesh *out,
    bool buildCollisionMesh
) {
    return voxelBuildMeshInternal(
        blocks,
        out,
        true,
        buildCollisionMesh
    );
}

bool voxelBuildCollisionFromBlocks(
    const Block blocks[CORNER_PADDED_VOLUME],
    VoxelMesh *out
) {
    return voxelBuildMeshInternal(
        blocks,
        out,
        false,
        true
    );
}

/*
 * Test a ray against one triangle using the Moller-Trumbore algorithm.
 *
 * The ray direction is expected to be one of the positive coordinate
 * axes. t is the distance along that ray.
 */
static bool fluidRayTriangle(
    GeometryPoint origin,
    GeometryPoint direction,
    GeometryPoint a,
    GeometryPoint b,
    GeometryPoint c,
    float *outT
) {
    const float epsilon = 0.000001f;

    GeometryPoint edge1 = subtractPoint(b, a);
    GeometryPoint edge2 = subtractPoint(c, a);

    GeometryPoint p = crossPoint(direction, edge2);

    float determinant = dotPoint(edge1, p);

    if (fabsf(determinant) < epsilon)
        return false;

    float inverseDeterminant = 1.0f / determinant;

    GeometryPoint tvec = subtractPoint(origin, a);

    float u = dotPoint(tvec, p) * inverseDeterminant;

    if (u < -epsilon || u > 1.0f + epsilon)
        return false;

    GeometryPoint q = crossPoint(tvec, edge1);

    float v = dotPoint(direction, q) * inverseDeterminant;

    if (
        v < -epsilon ||
        u + v > 1.0f + epsilon
    ) {
        return false;
    }

    float t = dotPoint(edge2, q) * inverseDeterminant;

    if (t <= epsilon)
        return false;

    *outT = t;
    return true;
}

/*
 * Count unique intersections between a ray and the block mesh.
 *
 * Some of the generated shapes contain coincident triangles. In
 * particular, the corner slope builder emits overlapping faces.
 * Counting unique intersection distances prevents those duplicate
 * triangles from corrupting the inside/outside test.
 */
static bool fluidRayIntersectionParity(
    const VoxelGeometry *geometry,
    GeometryPoint origin,
    GeometryPoint direction,
    bool *inside
) {
    enum {
        MAX_INTERSECTIONS = 128
    };

    float intersections[MAX_INTERSECTIONS];
    uint32_t intersectionCount = 0;

    for (
        uint32_t i = 0;
        i + 2 < geometry->indexCount;
        i += 3
    ) {
        uint32_t ia = geometry->indices[i];
        uint32_t ib = geometry->indices[i + 1];
        uint32_t ic = geometry->indices[i + 2];

        if (
            ia >= geometry->vertexCount ||
            ib >= geometry->vertexCount ||
            ic >= geometry->vertexCount
        ) {
            return false;
        }

        const Vertex3D *va = &geometry->vertices[ia];
        const Vertex3D *vb = &geometry->vertices[ib];
        const Vertex3D *vc = &geometry->vertices[ic];

        GeometryPoint a = point(va->x, va->y, va->z);
        GeometryPoint b = point(vb->x, vb->y, vb->z);
        GeometryPoint c = point(vc->x, vc->y, vc->z);

        float t;

        if (!fluidRayTriangle(
            origin,
            direction,
            a, b, c,
            &t
        )) {
            continue;
        }

        if (intersectionCount >= MAX_INTERSECTIONS)
            return false;

        intersections[intersectionCount++] = t;
    }

    /*
     * Sort the small intersection list.
     * Insertion sort is sufficient here and avoids qsort overhead.
     */
    for (uint32_t i = 1; i < intersectionCount; ++i) {
        float value = intersections[i];
        uint32_t j = i;

        while (j > 0 && intersections[j - 1] > value) {
            intersections[j] = intersections[j - 1];
            --j;
        }

        intersections[j] = value;
    }

    /*
     * Merge coincident intersections. A ray passing through a shared
     * triangle edge or overlapping face should count as one crossing.
     */
    uint32_t uniqueCount = 0;

    for (uint32_t i = 0; i < intersectionCount; ++i) {
        if (
            uniqueCount == 0 ||
            fabsf(
                intersections[i] -
                intersections[uniqueCount - 1]
            ) > 0.0001f
        ) {
            intersections[uniqueCount++] = intersections[i];
        }
    }

    *inside = (uniqueCount & 1u) != 0;
    return true;
}

/*
 * Use three independent ray directions and majority voting.
 *
 * This makes the result less sensitive to a ray passing exactly
 * through a triangle edge or vertex.
 */
static bool fluidPointInsideGeometry(
    const VoxelGeometry *geometry,
    GeometryPoint p,
    bool *inside
) {
    static const GeometryPoint directions[3] = {
        { 1.0f, 0.0f, 0.0f },
        { 0.0f, 1.0f, 0.0f },
        { 0.0f, 0.0f, 1.0f }
    };

    unsigned int insideVotes = 0;

    for (int i = 0; i < 3; ++i) {
        bool result;

        if (!fluidRayIntersectionParity(
            geometry,
            p,
            directions[i],
            &result
        )) {
            return false;
        }

        insideVotes += result ? 1u : 0u;
    }

    *inside = insideVotes >= 2;
    return true;
}

static void fluidSpaceSetSolid(
    VoxelFluidSpace *space,
    uint8_t x,
    uint8_t y,
    uint8_t z
) {
    uint32_t index =
        (uint32_t)x +
        (uint32_t)y * VOXEL_FLUID_GRID_SIZE +
        (uint32_t)z *
            VOXEL_FLUID_GRID_SIZE *
            VOXEL_FLUID_GRID_SIZE;

    space->solid[index >> 3] |=
        (uint8_t)(1u << (index & 7u));
}

bool voxelFluidSpaceIsSolid(
    const VoxelFluidSpace *space,
    uint8_t x,
    uint8_t y,
    uint8_t z
) {
    if (
        !space ||
        x >= VOXEL_FLUID_GRID_SIZE ||
        y >= VOXEL_FLUID_GRID_SIZE ||
        z >= VOXEL_FLUID_GRID_SIZE
    ) {
        return true;
    }

    uint32_t index =
        (uint32_t)x +
        (uint32_t)y * VOXEL_FLUID_GRID_SIZE +
        (uint32_t)z *
            VOXEL_FLUID_GRID_SIZE *
            VOXEL_FLUID_GRID_SIZE;

    return (
        space->solid[index >> 3] &
        (uint8_t)(1u << (index & 7u))
    ) != 0;
}

bool voxelBuildFluidSpace(
    Block block,
    VoxelFluidSpace *out
) {
    if (!out)
        return false;

    memset(out, 0, sizeof(*out));
    out->capacity = FLUID_MAX_AMOUNT;

    /*
     * Air has no solid geometry.
     */
    if (block.type == BLOCK_AIR)
        return true;

    /*
     * Invalid blocks are treated as completely obstructing.
     */
    if (
        !isRegisteredBlockType(block.type) ||
        block.shape >= BLOCK_SHAPE_COUNT ||
        block.rotation >= BLOCK_ROT_COUNT ||
        block.width > BLOCK_MAX_DIMENSION ||
        block.height > BLOCK_MAX_DIMENSION ||
        block.depth > BLOCK_MAX_DIMENSION
    ) {
        memset(out->solid, 0xFF, sizeof(out->solid));
        out->capacity = 0;
        return false;
    }

    /*
     * Crosses are decorative planes rather than solid volumes.
     * Fluids can occupy the entire cell around them.
     */
    if (block.shape == BLOCK_SHAPE_CROSS)
        return true;

    VoxelGeometry geometry = {0};

    if (!voxelBuildBlockGeometry(block, &geometry)) {
        memset(out->solid, 0xFF, sizeof(out->solid));
        out->capacity = 0;
        return false;
    }

    /*
     * Shapes with zero dimensions produce no geometry.
     */
    if (
        geometry.vertexCount == 0 ||
        geometry.indexCount == 0
    ) {
        voxelGeometryDestroy(&geometry);
        return true;
    }

    uint16_t solidCount = 0;

    for (uint8_t z = 0; z < VOXEL_FLUID_GRID_SIZE; ++z) {
        for (uint8_t y = 0; y < VOXEL_FLUID_GRID_SIZE; ++y) {
            for (uint8_t x = 0; x < VOXEL_FLUID_GRID_SIZE; ++x) {
                uint32_t hash =
                    (uint32_t)x * 0x8DA6B343u ^
                    (uint32_t)y * 0xD8163841u ^
                    (uint32_t)z * 0xCB1AB31Fu;

                hash ^= hash >> 16;
                hash *= 0x7FEB352Du;
                hash ^= hash >> 15;
                hash *= 0x846CA68Bu;
                hash ^= hash >> 16;

                float jitterX =
                    ((float)(hash & 0xFFu) / 255.0f - 0.5f) * 0.0002f;
                float jitterY =
                    ((float)((hash >> 8) & 0xFFu) / 255.0f - 0.5f) * 0.0002f;
                float jitterZ =
                    ((float)((hash >> 16) & 0xFFu) / 255.0f - 0.5f) * 0.0002f;

                GeometryPoint sample = point(
                    ((float)x + 0.5f) / VOXEL_FLUID_GRID_SIZE + jitterX,
                    ((float)y + 0.5f) / VOXEL_FLUID_GRID_SIZE + jitterY,
                    ((float)z + 0.5f) / VOXEL_FLUID_GRID_SIZE + jitterZ
                );

                bool solid;

                if (!fluidPointInsideGeometry(
                    &geometry,
                    sample,
                    &solid
                )) {
                    voxelGeometryDestroy(&geometry);

                    memset(out->solid, 0xFF, sizeof(out->solid));
                    out->capacity = 0;
                    return false;
                }

                if (solid) {
                    fluidSpaceSetSolid(out, x, y, z);
                    ++solidCount;
                }
            }
        }
    }

    voxelGeometryDestroy(&geometry);

    out->capacity = (uint16_t)(
        FLUID_MAX_AMOUNT - solidCount
    );

    return true;
}

uint16_t voxelBlockSolidVolume(Block block)
{
    VoxelFluidSpace space;

    if (!voxelBuildFluidSpace(block, &space))
        return FLUID_MAX_AMOUNT;

    return (uint16_t)(
        FLUID_MAX_AMOUNT - space.capacity
    );
}

uint16_t voxelBlockFluidCapacity(Block block)
{
    VoxelFluidSpace space;

    if (!voxelBuildFluidSpace(block, &space))
        return 0;

    return space.capacity;
}

static void fluidOccupancySet(
    VoxelFluidOccupancy *occupancy,
    uint32_t index
) {
    occupancy->filled[index >> 3] |=
        (uint8_t)(1u << (index & 7u));
}

bool voxelFluidOccupancyIsFilled(
    const VoxelFluidOccupancy *occupancy,
    uint8_t x,
    uint8_t y,
    uint8_t z
) {
    if (
        !occupancy ||
        x >= VOXEL_FLUID_GRID_SIZE ||
        y >= VOXEL_FLUID_GRID_SIZE ||
        z >= VOXEL_FLUID_GRID_SIZE
    ) {
        return false;
    }

    uint32_t index =
        (uint32_t)x +
        (uint32_t)y * VOXEL_FLUID_GRID_SIZE +
        (uint32_t)z *
            VOXEL_FLUID_GRID_SIZE *
            VOXEL_FLUID_GRID_SIZE;

    return (
        occupancy->filled[index >> 3] &
        (uint8_t)(1u << (index & 7u))
    ) != 0;
}

bool voxelBuildFluidOccupancy(
    const VoxelFluidSpace *space,
    uint16_t amount,
    int8_t flowY,
    VoxelFluidOccupancy *out
) {
    if (!space || !out)
        return false;

    memset(out, 0, sizeof(*out));

    if (flowY < -1 || flowY > 1)
        return false;

    /*
     * Never silently clamp an amount. The caller must preserve
     * excess volume elsewhere if the available capacity changes.
     */
    if (amount > space->capacity)
        return false;

    out->amount = amount;

    if (amount == 0)
        return true;

    /*
     * Process one horizontal layer at a time.
     * Each layer has at most 10 * 10 = 100 samples.
     */
    uint32_t remaining = amount;

    for (int layer = 0; layer < VOXEL_FLUID_GRID_SIZE; ++layer) {
        int y = flowY > 0
            ? VOXEL_FLUID_GRID_SIZE - 1 - layer
            : layer;

        uint32_t available[VOXEL_FLUID_GRID_SIZE *
                           VOXEL_FLUID_GRID_SIZE];

        uint32_t availableCount = 0;

        for (uint8_t z = 0; z < VOXEL_FLUID_GRID_SIZE; ++z) {
            for (uint8_t x = 0; x < VOXEL_FLUID_GRID_SIZE; ++x) {
                if (voxelFluidSpaceIsSolid(
                    space,
                    x,
                    (uint8_t)y,
                    z
                )) {
                    continue;
                }

                uint32_t index =
                    (uint32_t)x +
                    (uint32_t)y * VOXEL_FLUID_GRID_SIZE +
                    (uint32_t)z *
                        VOXEL_FLUID_GRID_SIZE *
                        VOXEL_FLUID_GRID_SIZE;

                available[availableCount++] = index;
            }
        }

        if (availableCount == 0)
            continue;

        uint32_t fillCount = remaining < availableCount
            ? remaining
            : availableCount;

        if (fillCount == availableCount) {
            for (uint32_t i = 0; i < availableCount; ++i)
                fluidOccupancySet(out, available[i]);
        }
        else {
            /*
             * Spread a partially filled layer evenly across its
             * available samples. This avoids filling one corner
             * of the layer before touching the rest.
             */
            for (uint32_t i = 0; i < fillCount; ++i) {
                uint32_t selected =
                    ((2u * i + 1u) * availableCount) /
                    (2u * fillCount);

                if (selected >= availableCount)
                    selected = availableCount - 1;

                fluidOccupancySet(out, available[selected]);
            }
        }

        remaining -= fillCount;

        if (remaining == 0)
            break;
    }

    /*
     * The capacity and amount must agree with the space mask.
     * If they don't, the space was malformed or inconsistent.
     */
    return remaining == 0;
}

bool voxelBuildFluidCellOccupancy(
    Block block,
    FluidCell fluid,
    VoxelFluidSpace *space,
    VoxelFluidOccupancy *occupancy
) {
    if (!space || !occupancy)
        return false;

    memset(occupancy, 0, sizeof(*occupancy));

    /*
     * Always calculate the solid-space mask, even when the
     * fluid cell is empty. Callers can use the space mask to
     * determine where a fluid surface is allowed to exist.
     */
    if (!voxelBuildFluidSpace(block, space))
        return false;

    if (voxelFluidIsEmpty(fluid))
        return true;

    if (
        !isRegisteredFluidType(fluid.type) ||
        fluid.amount > FLUID_MAX_AMOUNT
    ) {
        return false;
    }

    const FluidDefinition *definition =
        voxelFluidGetDefinition(fluid.type);

    if (!definition)
        return false;

    /*
     * A fluid cell cannot contain more volume than its
     * remaining space. Never silently discard excess fluid.
     */
    if (fluid.amount > space->capacity)
        return false;

    return voxelBuildFluidOccupancy(
        space,
        fluid.amount,
        definition->flowY,
        occupancy
    );
}

/*
 * Fluid surface geometry
 *
 * Each fluid voxel is sampled at BLOCK_UNITS_PER_VOXEL resolution.
 * The highest and lowest occupied samples in each X/Z column
 * define the visible surface.
 */

static float fluidColumnTop(
    const VoxelFluidOccupancy *occupancy,
    int x,
    int z
) {
    if (
        !occupancy ||
        x < 0 || x >= VOXEL_FLUID_MESH_GRID_SIZE ||
        z < 0 || z >= VOXEL_FLUID_MESH_GRID_SIZE
    ) {
        return 0.0f;
    }

    /*
     * Each rendered column covers a region of the finer
     * simulation grid. Find the highest occupied sample
     * anywhere inside that region.
     */
    const int x0 =
        x * VOXEL_FLUID_GRID_SIZE /
        VOXEL_FLUID_MESH_GRID_SIZE;

    const int x1 =
        (x + 1) * VOXEL_FLUID_GRID_SIZE /
        VOXEL_FLUID_MESH_GRID_SIZE;

    const int z0 =
        z * VOXEL_FLUID_GRID_SIZE /
        VOXEL_FLUID_MESH_GRID_SIZE;

    const int z1 =
        (z + 1) * VOXEL_FLUID_GRID_SIZE /
        VOXEL_FLUID_MESH_GRID_SIZE;

    int highestY = -1;

    for (int sz = z0; sz < z1; ++sz) {
        for (int sx = x0; sx < x1; ++sx) {
            for (
                int sy = VOXEL_FLUID_GRID_SIZE - 1;
                sy >= 0;
                --sy
            ) {
                if (voxelFluidOccupancyIsFilled(
                    occupancy,
                    (uint8_t)sx,
                    (uint8_t)sy,
                    (uint8_t)sz
                )) {
                    if (sy > highestY)
                        highestY = sy;

                    break;
                }
            }
        }
    }

    if (highestY < 0)
        return 0.0f;

    return (float)(highestY + 1) /
        (float)VOXEL_FLUID_GRID_SIZE;
}

static float fluidColumnBottom(
    const VoxelFluidOccupancy *occupancy,
    int x,
    int z
) {
    if (
        !occupancy ||
        x < 0 || x >= VOXEL_FLUID_MESH_GRID_SIZE ||
        z < 0 || z >= VOXEL_FLUID_MESH_GRID_SIZE
    ) {
        return 0.0f;
    }

    /*
     * Map this rendered column to its corresponding region
     * in the higher-resolution simulation occupancy grid.
     */
    const int x0 =
        x * VOXEL_FLUID_GRID_SIZE /
        VOXEL_FLUID_MESH_GRID_SIZE;

    const int x1 =
        (x + 1) * VOXEL_FLUID_GRID_SIZE /
        VOXEL_FLUID_MESH_GRID_SIZE;

    const int z0 =
        z * VOXEL_FLUID_GRID_SIZE /
        VOXEL_FLUID_MESH_GRID_SIZE;

    const int z1 =
        (z + 1) * VOXEL_FLUID_GRID_SIZE /
        VOXEL_FLUID_MESH_GRID_SIZE;

    int lowestY = VOXEL_FLUID_GRID_SIZE;

    for (int sz = z0; sz < z1; ++sz) {
        for (int sx = x0; sx < x1; ++sx) {
            for (int sy = 0; sy < VOXEL_FLUID_GRID_SIZE; ++sy) {
                if (voxelFluidOccupancyIsFilled(
                    occupancy,
                    (uint8_t)sx,
                    (uint8_t)sy,
                    (uint8_t)sz
                )) {
                    if (sy < lowestY)
                        lowestY = sy;

                    break;
                }
            }
        }
    }

    if (lowestY >= VOXEL_FLUID_GRID_SIZE)
        return 0.0f;

    return (float)lowestY /
        (float)VOXEL_FLUID_GRID_SIZE;
}

/*
 * Average the neighbouring rendered column heights at a grid
 * vertex. This softens the stepped silhouette produced by
 * the discrete occupancy samples.
 */
static float fluidVertexHeight(
    const float heights[VOXEL_FLUID_MESH_GRID_SIZE]
                      [VOXEL_FLUID_MESH_GRID_SIZE],
    int x,
    int z
) {
    float total = 0.0f;
    int count = 0;

    for (int dz = -1; dz <= 0; ++dz) {
        for (int dx = -1; dx <= 0; ++dx) {
            int sx = x + dx;
            int sz = z + dz;

            if (
                sx < 0 || sx >= VOXEL_FLUID_MESH_GRID_SIZE ||
                sz < 0 || sz >= VOXEL_FLUID_MESH_GRID_SIZE
            ) {
                continue;
            }

            total += heights[sx][sz];
            ++count;
        }
    }

    return count ? total / (float)count : 0.0f;
}

static void addFluidOrientedQuadImmediate(
    GeometryBuilder *builder,
    GeometryPoint a,
    GeometryPoint b,
    GeometryPoint c,
    GeometryPoint d,
    GeometryPoint inside,
    float r,
    float g,
    float blue,
    VoxelAtlasRect texture)
{
    uint32_t firstVertex = builder->mesh.vertexCount;

    // Calculate the quad's plane normal.
    float abx = b.x - a.x;
    float aby = b.y - a.y;
    float abz = b.z - a.z;

    float acx = c.x - a.x;
    float acy = c.y - a.y;
    float acz = c.z - a.z;

    float nx = aby * acz - abz * acy;
    float ny = abz * acx - abx * acz;
    float nz = abx * acy - aby * acx;

    float normalLengthSquared = nx * nx + ny * ny + nz * nz;

    if (normalLengthSquared <= 1e-12f)
        return;

    // Reflect the inside point across the quad's plane.
    float distance =
        ((inside.x - a.x) * nx +
         (inside.y - a.y) * ny +
         (inside.z - a.z) * nz) / normalLengthSquared;

    GeometryPoint oppositeInside = {
        .x = inside.x - 2.0f * distance * nx,
        .y = inside.y - 2.0f * distance * ny,
        .z = inside.z - 2.0f * distance * nz
    };

    // First side.
    addOrientedQuad(
        builder, a, b, c, d,
        inside, r, g, blue
    );

    // Opposite side: orientation is now reversed by the reflected point.
    addOrientedQuad(
        builder, a, b, c, d,
        oppositeInside, r, g, blue
    );

    // Apply the atlas coordinates to both sides.
    for (uint32_t i = firstVertex; i < builder->mesh.vertexCount; ++i) {
        Vertex3D *vertex = &builder->mesh.vertices[i];

        vertex->atlasU = texture.u;
        vertex->atlasV = texture.v;
        vertex->atlasWidth = texture.width;
        vertex->atlasHeight = texture.height;
    }
}

#define FLUID_GREEDY_UNITS 400
#define FLUID_GREEDY_TILE  100

static bool reserveFluidQuads(
    FluidQuadList *list,
    uint32_t additional
) {
    if (additional > UINT32_MAX - list->count)
        return false;

    uint32_t required = list->count + additional;

    if (required <= list->capacity)
        return true;

    uint32_t capacity = list->capacity ? list->capacity : 256;

    while (capacity < required) {
        if (capacity > UINT32_MAX / 2) {
            capacity = required;
            break;
        }

        capacity *= 2;
    }

    FluidQuad *items = realloc(
        list->items,
        (size_t)capacity * sizeof(FluidQuad)
    );

    if (!items)
        return false;

    list->items = items;
    list->capacity = capacity;

    return true;
}

static int32_t fluidQuantize(float value)
{
    return (int32_t)lroundf(value * FLUID_GREEDY_UNITS);
}

static bool fluidClassifyQuad(
    FluidQuad *quad
) {
    GeometryPoint p[4] = {
        quad->a, quad->b, quad->c, quad->d
    };

    const float epsilon = 0.00001f;

    int axis = -1;

    for (int a = 0; a < 3; ++a) {
        float value;

        if (a == 0) value = p[0].x;
        else if (a == 1) value = p[0].y;
        else value = p[0].z;

        bool planar = true;

        for (int i = 1; i < 4; ++i) {
            float other = a == 0 ? p[i].x :
                          a == 1 ? p[i].y : p[i].z;

            if (fabsf(other - value) > epsilon) {
                planar = false;
                break;
            }
        }

        if (planar) {
            axis = a;
            break;
        }
    }

    if (axis < 0)
        return false;

    float u[4], v[4];

    for (int i = 0; i < 4; ++i) {
        if (axis == 0) {
            u[i] = p[i].z;
            v[i] = p[i].y;
        }
        else if (axis == 1) {
            u[i] = p[i].x;
            v[i] = p[i].z;
        }
        else {
            u[i] = p[i].x;
            v[i] = p[i].y;
        }
    }

    float minU = u[0], maxU = u[0];
    float minV = v[0], maxV = v[0];

    for (int i = 1; i < 4; ++i) {
        minU = fminf(minU, u[i]);
        maxU = fmaxf(maxU, u[i]);
        minV = fminf(minV, v[i]);
        maxV = fmaxf(maxV, v[i]);
    }

    int32_t u0 = fluidQuantize(minU);
    int32_t u1 = fluidQuantize(maxU);
    int32_t v0 = fluidQuantize(minV);
    int32_t v1 = fluidQuantize(maxV);

    // Only merge complete 0.1 x 0.1 tiles.
    if (
        u1 - u0 != FLUID_GREEDY_TILE ||
        v1 - v0 != FLUID_GREEDY_TILE
    ) {
        return false;
    }

    // Make sure all four rectangle corners exist.
    uint8_t cornerMask = 0;

    for (int i = 0; i < 4; ++i) {
        bool highU = fabsf(u[i] - maxU) < epsilon;
        bool highV = fabsf(v[i] - maxV) < epsilon;

        int bit = (highV ? 2 : 0) | (highU ? 1 : 0);
        cornerMask |= (uint8_t)(1u << bit);
    }

    if (cornerMask != 0x0F)
        return false;

    GeometryPoint ab = subtractPoint(p[1], p[0]);
    GeometryPoint ac = subtractPoint(p[2], p[0]);

    GeometryPoint normal = crossPoint(ab, ac);

    GeometryPoint center = point(
        (p[0].x + p[1].x + p[2].x + p[3].x) * 0.25f,
        (p[0].y + p[1].y + p[2].y + p[3].y) * 0.25f,
        (p[0].z + p[1].z + p[2].z + p[3].z) * 0.25f
    );

    GeometryPoint towardInside = subtractPoint(quad->inside, center);

    if (dotPoint(normal, towardInside) > 0.0f)
        normal = point(-normal.x, -normal.y, -normal.z);

    float normalComponent = axis == 0 ? normal.x :
                            axis == 1 ? normal.y : normal.z;

    quad->axis = (uint8_t)axis;
    quad->side = normalComponent >= 0.0f ? 1 : -1;

    float plane = axis == 0 ? p[0].x :
                  axis == 1 ? p[0].y : p[0].z;

    quad->plane = fluidQuantize(plane);
    quad->u0 = u0;
    quad->u1 = u1;
    quad->v0 = v0;
    quad->v1 = v1;

    return true;
}

static void addFluidOrientedQuad(
    GeometryBuilder *builder,
    GeometryPoint a,
    GeometryPoint b,
    GeometryPoint c,
    GeometryPoint d,
    GeometryPoint inside,
    float r,
    float g,
    float blue,
    VoxelAtlasRect texture
) {
    if (!builder->fluidQuads) {
        addFluidOrientedQuadImmediate(
            builder, a, b, c, d, inside,
            r, g, blue, texture
        );
        return;
    }

    FluidQuadList *list = builder->fluidQuads;

    if (!reserveFluidQuads(list, 1)) {
        builder->failed = true;
        return;
    }

    FluidQuad quad = {
        .a = a,
        .b = b,
        .c = c,
        .d = d,
        .inside = inside,

        .texture = texture,

        .r = r,
        .g = g,
        .blue = blue,
        .alpha = builder->alpha
    };

    quad.mergeable = fluidClassifyQuad(&quad);

    list->items[list->count++] = quad;
}

static int fluidCompareFloat(float a, float b)
{
    return (a > b) - (a < b);
}

static int fluidCompareGroup(
    const FluidQuad *a,
    const FluidQuad *b
) {
    #define CMP_FIELD(field) \
        do { \
            int c = (a->field > b->field) - \
                    (a->field < b->field); \
            if (c) return c; \
        } while (0)

    #define CMP_FLOAT(field) \
        do { \
            int c = fluidCompareFloat(a->field, b->field); \
            if (c) return c; \
        } while (0)

    CMP_FIELD(axis);
    CMP_FIELD(side);
    CMP_FIELD(plane);

    CMP_FLOAT(alpha);
    CMP_FLOAT(r);
    CMP_FLOAT(g);
    CMP_FLOAT(blue);

    CMP_FLOAT(texture.u);
    CMP_FLOAT(texture.v);
    CMP_FLOAT(texture.width);
    CMP_FLOAT(texture.height);

    return 0;

    #undef CMP_FIELD
    #undef CMP_FLOAT
}

static int fluidQuadCompare(const void *lhs, const void *rhs)
{
    const FluidQuad *a = lhs;
    const FluidQuad *b = rhs;

    int c = fluidCompareGroup(a, b);
    if (c) return c;

    if (a->v0 != b->v0)
        return (a->v0 > b->v0) - (a->v0 < b->v0);

    if (a->u0 != b->u0)
        return (a->u0 > b->u0) - (a->u0 < b->u0);

    return (b->mergeable > a->mergeable) -
           (b->mergeable < a->mergeable);
}

static FluidQuad *fluidFindTile(
    FluidQuadList *list,
    const FluidQuad *reference,
    int32_t u,
    int32_t v
) {
    uint32_t low = 0;
    uint32_t high = list->count;

    // Lower-bound search.
    while (low < high) {
        uint32_t mid = low + (high - low) / 2;
        FluidQuad *q = &list->items[mid];

        int c = fluidCompareGroup(q, reference);

        if (!c) {
            if (q->v0 != v)
                c = (q->v0 > v) - (q->v0 < v);
            else
                c = (q->u0 > u) - (q->u0 < u);
        }

        if (c < 0)
            low = mid + 1;
        else
            high = mid;
    }

    for (uint32_t i = low; i < list->count; ++i) {
        FluidQuad *q = &list->items[i];

        if (
            fluidCompareGroup(q, reference) != 0 ||
            q->v0 != v ||
            q->u0 != u
        ) {
            break;
        }

        if (
            q->mergeable &&
            !q->consumed &&
            q->u1 - q->u0 == FLUID_GREEDY_TILE &&
            q->v1 - q->v0 == FLUID_GREEDY_TILE
        ) {
            return q;
        }
    }

    return NULL;
}

static void emitGreedyFluidRectangle(
    GeometryBuilder *builder,
    const FluidQuad *source,
    int32_t u0,
    int32_t v0,
    int32_t u1,
    int32_t v1
) {
    float plane = (float)source->plane / FLUID_GREEDY_UNITS;

    float aU = (float)u0 / FLUID_GREEDY_UNITS;
    float bU = (float)u1 / FLUID_GREEDY_UNITS;
    float aV = (float)v0 / FLUID_GREEDY_UNITS;
    float bV = (float)v1 / FLUID_GREEDY_UNITS;

    GeometryPoint a, b, c, d;
    GeometryPoint normal;

    switch (source->axis) {
        case 0: // X-facing, U=Z, V=Y
            if (source->side < 0) {
                a = point(plane, aV, aU);
                b = point(plane, aV, bU);
                c = point(plane, bV, bU);
                d = point(plane, bV, aU);
                normal = point(-1, 0, 0);
            } else {
                a = point(plane, aV, aU);
                b = point(plane, bV, aU);
                c = point(plane, bV, bU);
                d = point(plane, aV, bU);
                normal = point(1, 0, 0);
            }
            break;

        case 1: // Y-facing, U=X, V=Z
            if (source->side < 0) {
                a = point(aU, plane, aV);
                b = point(bU, plane, aV);
                c = point(bU, plane, bV);
                d = point(aU, plane, bV);
                normal = point(0, -1, 0);
            } else {
                a = point(aU, plane, aV);
                b = point(aU, plane, bV);
                c = point(bU, plane, bV);
                d = point(bU, plane, aV);
                normal = point(0, 1, 0);
            }
            break;

        default: // Z-facing, U=X, V=Y
            if (source->side < 0) {
                a = point(aU, aV, plane);
                b = point(aU, bV, plane);
                c = point(bU, bV, plane);
                d = point(bU, aV, plane);
                normal = point(0, 0, -1);
            } else {
                a = point(aU, aV, plane);
                b = point(bU, aV, plane);
                c = point(bU, bV, plane);
                d = point(aU, bV, plane);
                normal = point(0, 0, 1);
            }
            break;
    }

    GeometryPoint center = point(
        (a.x + b.x + c.x + d.x) * 0.25f,
        (a.y + b.y + c.y + d.y) * 0.25f,
        (a.z + b.z + c.z + d.z) * 0.25f
    );

    GeometryPoint inside = point(
        center.x - normal.x * 0.05f,
        center.y - normal.y * 0.05f,
        center.z - normal.z * 0.05f
    );

    builder->alpha = source->alpha;

    uint32_t firstVertex = builder->mesh.vertexCount;

    addFluidOrientedQuadImmediate(
        builder,
        a, b, c, d,
        inside,
        source->r,
        source->g,
        source->blue,
        source->texture
    );

    for (
        uint32_t i = firstVertex;
        i < builder->mesh.vertexCount;
        ++i
    ) {
        builder->mesh.vertices[i].textureMode = 8.0f;
    }
}

static bool buildGreedyFluidMesh(
    GeometryBuilder *builder,
    FluidQuadList *list
) {
    if (!list->count)
        return true;

    qsort(
        list->items,
        list->count,
        sizeof(FluidQuad),
        fluidQuadCompare
    );

    for (uint32_t i = 0; i < list->count; ++i) {
        FluidQuad *base = &list->items[i];

        if (base->consumed)
            continue;

        if (!base->mergeable) {
            builder->alpha = base->alpha;

            addFluidOrientedQuadImmediate(
                builder,
                base->a, base->b, base->c, base->d,
                base->inside,
                base->r, base->g, base->blue,
                base->texture
            );

            base->consumed = true;

            if (builder->failed)
                return false;

            continue;
        }

        int width = 1;
        int height = 1;

        // Expand horizontally.
        while (true) {
            FluidQuad *next = fluidFindTile(
                list,
                base,
                base->u0 + width * FLUID_GREEDY_TILE,
                base->v0
            );

            if (!next)
                break;

            ++width;
        }

        // Expand vertically while every tile in the row exists.
        while (true) {
            bool completeRow = true;

            for (int x = 0; x < width; ++x) {
                FluidQuad *next = fluidFindTile(
                    list,
                    base,
                    base->u0 + x * FLUID_GREEDY_TILE,
                    base->v0 + height * FLUID_GREEDY_TILE
                );

                if (!next) {
                    completeRow = false;
                    break;
                }
            }

            if (!completeRow)
                break;

            ++height;
        }

        // Consume the merged tiles.
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                FluidQuad *tile = fluidFindTile(
                    list,
                    base,
                    base->u0 + x * FLUID_GREEDY_TILE,
                    base->v0 + y * FLUID_GREEDY_TILE
                );

                if (tile)
                    tile->consumed = true;
            }
        }

        emitGreedyFluidRectangle(
            builder,
            base,
            base->u0,
            base->v0,
            base->u0 + width * FLUID_GREEDY_TILE,
            base->v0 + height * FLUID_GREEDY_TILE
        );

        if (builder->failed)
            return false;
    }

    return true;
}

static bool fluidNeighborMatches(
    const FluidCell fluids[CORNER_PADDED_VOLUME],
    int x,
    int y,
    int z,
    uint8_t type
) {
    FluidCell neighbor = fluids[
        CORNER_BLOCK_INDEX(x, y, z)
    ];

    return !voxelFluidIsEmpty(neighbor) &&
        neighbor.type == type;
}

#define FLUID_OCCLUSION_CACHE_SIZE 4096

typedef struct {
    Block block;
    uint8_t valid;
    uint8_t faces[VOXEL_FACE_COUNT];
} FluidOcclusionCacheEntry;

static FluidOcclusionCacheEntry fluidOcclusionCache[FLUID_OCCLUSION_CACHE_SIZE];

#define FLUID_FACE_CACHE_CAPACITY 512

typedef enum {
    FLUID_SIDE_NEG_X = 0,
    FLUID_SIDE_POS_X,
    FLUID_SIDE_NEG_Z,
    FLUID_SIDE_POS_Z,
    FLUID_SIDE_NEG_Y,
    FLUID_SIDE_POS_Y,
    FLUID_SIDE_COUNT
} FluidSide;

typedef struct {
    uint32_t key;
    bool valid;

    // Each face is a 4x4 rendered mask:
    // [vertical coordinate][horizontal coordinate].
    uint8_t faces[FLUID_SIDE_COUNT][
        VOXEL_FLUID_MESH_GRID_SIZE *
        VOXEL_FLUID_MESH_GRID_SIZE
    ];
} FluidFaceCacheEntry;

typedef struct {
    FluidFaceCacheEntry entries[FLUID_FACE_CACHE_CAPACITY];
} FluidFaceCache;

/*
 * A rendered face tile covers multiple simulation samples.
 *
 * Only mark it as occluded when every underlying sample is
 * solid. This avoids hiding fluid geometry where a partial
 * block leaves a gap in the corresponding face region.
 */
static bool fluidMeshFaceTileIsSolid(
    const VoxelFluidSpace *space,
    FluidSide side,
    int meshI,
    int meshJ
) {
    const int simGrid = VOXEL_FLUID_GRID_SIZE;
    const int meshGrid = VOXEL_FLUID_MESH_GRID_SIZE;

    const int i0 = meshI * simGrid / meshGrid;
    const int i1 = (meshI + 1) * simGrid / meshGrid;

    const int j0 = meshJ * simGrid / meshGrid;
    const int j1 = (meshJ + 1) * simGrid / meshGrid;

    for (int j = j0; j < j1; ++j) {
        for (int i = i0; i < i1; ++i) {
            bool solid = false;

            switch (side) {
                case FLUID_SIDE_NEG_X:
                    solid = voxelFluidSpaceIsSolid(
                        space, 0, j, i
                    );
                    break;

                case FLUID_SIDE_POS_X:
                    solid = voxelFluidSpaceIsSolid(
                        space, simGrid - 1, j, i
                    );
                    break;

                case FLUID_SIDE_NEG_Z:
                    solid = voxelFluidSpaceIsSolid(
                        space, i, j, 0
                    );
                    break;

                case FLUID_SIDE_POS_Z:
                    solid = voxelFluidSpaceIsSolid(
                        space, i, j, simGrid - 1
                    );
                    break;

                case FLUID_SIDE_NEG_Y:
                    solid = voxelFluidSpaceIsSolid(
                        space, i, simGrid - 1, j
                    );
                    break;

                case FLUID_SIDE_POS_Y:
                    solid = voxelFluidSpaceIsSolid(
                        space, i, 0, j
                    );
                    break;

                default:
                    return false;
            }

            if (!solid)
                return false;
        }
    }

    return true;
}

static const uint8_t *fluidGetOcclusionMask(
    FluidFaceCache *cache,
    Block block,
    FluidSide face,
    uint8_t fallback[
        VOXEL_FLUID_MESH_GRID_SIZE *
        VOXEL_FLUID_MESH_GRID_SIZE
    ]
) {
    const int grid = VOXEL_FLUID_MESH_GRID_SIZE;
    const size_t maskSize = grid * grid;

    if (
        !isRegisteredBlockType(block.type) || 
        !voxelGetMaterial(block.type)->occludesOpaque
    ) {
        memset(fallback, 0, maskSize);
        return fallback;
    }

    uint32_t key;
    memcpy(&key, &block, sizeof(key));

    uint32_t index =
        (key * 2654435761u) &
        (FLUID_FACE_CACHE_CAPACITY - 1);

    FluidFaceCacheEntry *entry = NULL;

    // Open-addressed lookup.
    for (
        uint32_t probe = 0;
        probe < FLUID_FACE_CACHE_CAPACITY;
        ++probe
    ) {
        FluidFaceCacheEntry *candidate =
            &cache->entries[
                (index + probe) &
                (FLUID_FACE_CACHE_CAPACITY - 1)
            ];

        if (candidate->valid && candidate->key == key) {
            entry = candidate;
            break;
        }

        if (!candidate->valid) {
            entry = candidate;
            break;
        }
    }

    bool useFallback = false;

    if (!entry) {
        useFallback = true;
    }
    else if (!entry->valid) {
        VoxelFluidSpace space;

        if (!voxelBuildFluidSpace(block, &space)) {
            memset(fallback, 0, maskSize);
            return fallback;
        }

        for (int side = 0; side < FLUID_SIDE_COUNT; ++side) {
            for (int j = 0; j < grid; ++j) {
                for (int i = 0; i < grid; ++i) {
                    entry->faces[side][j * grid + i] =
                        fluidMeshFaceTileIsSolid(
                            &space,
                            (FluidSide)side,
                            i,
                            j
                        ) ? 1 : 0;
                }
            }
        }

        entry->key = key;
        entry->valid = true;
    }

    if (useFallback) {
        VoxelFluidSpace space;

        if (!voxelBuildFluidSpace(block, &space)) {
            memset(fallback, 0, maskSize);
            return fallback;
        }

        for (int j = 0; j < grid; ++j) {
            for (int i = 0; i < grid; ++i) {
                fallback[j * grid + i] =
                    fluidMeshFaceTileIsSolid(
                        &space,
                        face,
                        i,
                        j
                    ) ? 1 : 0;
            }
        }

        return fallback;
    }

    return entry->faces[face];
}

static void addFluidSideBand(
    GeometryBuilder *builder,
    FluidSide side,
    int cellX,
    int cellY,
    int cellZ,
    float t0,
    float t1,
    float bottom0,
    float bottom1,
    float top0,
    float top1,
    int verticalBand,
    float r,
    float g,
    float blue,
    VoxelAtlasRect texture
) {
    const float invGrid =
        1.0f / (float)VOXEL_FLUID_MESH_GRID_SIZE;

    float bandBottom = (float)verticalBand * invGrid;
    float bandTop = (float)(verticalBand + 1) * invGrid;

    float lo0 = fmaxf(bottom0, bandBottom);
    float hi0 = fminf(top0, bandTop);

    float lo1 = fmaxf(bottom1, bandBottom);
    float hi1 = fminf(top1, bandTop);

    // Collapse an endpoint when the fluid doesn't reach this band.
    if (hi0 < lo0) {
        float edge = top0 <= bandBottom ? bandBottom : bandTop;
        lo0 = hi0 = edge;
    }

    if (hi1 < lo1) {
        float edge = top1 <= bandBottom ? bandBottom : bandTop;
        lo1 = hi1 = edge;
    }

    if (
        hi0 - lo0 <= 0.00001f &&
        hi1 - lo1 <= 0.00001f
    ) {
        return;
    }

    GeometryPoint a, b, c, d, inside;

    switch (side) {
        case FLUID_SIDE_NEG_X:
            a = point(cellX, cellY + lo0, cellZ + t0);
            b = point(cellX, cellY + lo1, cellZ + t1);
            c = point(cellX, cellY + hi1, cellZ + t1);
            d = point(cellX, cellY + hi0, cellZ + t0);

            inside = point(
                cellX + 0.05f,
                cellY + (lo0 + hi0 + lo1 + hi1) * 0.25f,
                cellZ + (t0 + t1) * 0.5f
            );
            break;

        case FLUID_SIDE_POS_X:
            a = point(cellX + 1.0f, cellY + lo1, cellZ + t1);
            b = point(cellX + 1.0f, cellY + lo0, cellZ + t0);
            c = point(cellX + 1.0f, cellY + hi0, cellZ + t0);
            d = point(cellX + 1.0f, cellY + hi1, cellZ + t1);

            inside = point(
                cellX + 0.95f,
                cellY + (lo0 + hi0 + lo1 + hi1) * 0.25f,
                cellZ + (t0 + t1) * 0.5f
            );
            break;

        case FLUID_SIDE_NEG_Z:
            a = point(cellX + t1, cellY + lo1, cellZ);
            b = point(cellX + t0, cellY + lo0, cellZ);
            c = point(cellX + t0, cellY + hi0, cellZ);
            d = point(cellX + t1, cellY + hi1, cellZ);

            inside = point(
                cellX + (t0 + t1) * 0.5f,
                cellY + (lo0 + hi0 + lo1 + hi1) * 0.25f,
                cellZ + 0.05f
            );
            break;

        case FLUID_SIDE_POS_Z:
            a = point(cellX + t0, cellY + lo0, cellZ + 1.0f);
            b = point(cellX + t1, cellY + lo1, cellZ + 1.0f);
            c = point(cellX + t1, cellY + hi1, cellZ + 1.0f);
            d = point(cellX + t0, cellY + hi0, cellZ + 1.0f);

            inside = point(
                cellX + (t0 + t1) * 0.5f,
                cellY + (lo0 + hi0 + lo1 + hi1) * 0.25f,
                cellZ + 0.95f
            );
            break;

        default:
            return;
    }

    addFluidOrientedQuad(
        builder,
        a, b, c, d,
        inside,
        r, g, blue,
        texture
    );
}

static bool buildFluidCellSurface(
    GeometryBuilder *builder,
    FluidFaceCache *faceCache,
    const Block blocks[CORNER_PADDED_VOLUME],
    const FluidCell fluids[CORNER_PADDED_VOLUME],
    const VoxelFluidOccupancy *occupancy,
    const VoxelFluidMaterial *material,
    int cellX,
    int cellY,
    int cellZ,
    uint8_t type,
    bool gaseous
) {
    float top[VOXEL_FLUID_MESH_GRID_SIZE][VOXEL_FLUID_MESH_GRID_SIZE];
    float bottom[VOXEL_FLUID_MESH_GRID_SIZE][VOXEL_FLUID_MESH_GRID_SIZE];

    bool anyFluid = false;

    for (int z = 0; z < VOXEL_FLUID_MESH_GRID_SIZE; ++z) {
        for (int x = 0; x < VOXEL_FLUID_MESH_GRID_SIZE; ++x) {
            top[x][z] = fluidColumnTop(occupancy, x, z);
            bottom[x][z] = fluidColumnBottom(occupancy, x, z);

            if (top[x][z] > bottom[x][z])
                anyFluid = true;
        }
    }

    if (!anyFluid)
        return true;

    const float r = 1.0f;
    const float g = 1.0f;
    const float blue = 1.0f;

    builder->alpha = material->opacity;

    const VoxelAtlasRect texture = material->texture;

    const float invGrid =
        1.0f / (float)VOXEL_FLUID_MESH_GRID_SIZE;

    const bool hasFluidAbove = fluidNeighborMatches(
        fluids, cellX, cellY + 1, cellZ, type
    );

    const bool hasFluidBelow = fluidNeighborMatches(
        fluids, cellX, cellY - 1, cellZ, type
    );

    const bool hasFluidNegX = fluidNeighborMatches(
        fluids, cellX - 1, cellY, cellZ, type
    );

    const bool hasFluidPosX = fluidNeighborMatches(
        fluids, cellX + 1, cellY, cellZ, type
    );

    const bool hasFluidNegZ = fluidNeighborMatches(
        fluids, cellX, cellY, cellZ - 1, type
    );

    const bool hasFluidPosZ = fluidNeighborMatches(
        fluids, cellX, cellY, cellZ + 1, type
    );

    /*
     * Top surface.
     *
     * No top geometry or occlusion mask is needed when the
     * neighboring cell already contains the same fluid.
     */
    if (!hasFluidAbove) {
        const Block neighborAbove =
            blocks[CORNER_BLOCK_INDEX(cellX, cellY + 1, cellZ)];

        uint8_t fallbackAbove[
            VOXEL_FLUID_MESH_GRID_SIZE * VOXEL_FLUID_MESH_GRID_SIZE
        ];

        const uint8_t *maskAbove = fluidGetOcclusionMask(
            faceCache,
            neighborAbove,
            FLUID_SIDE_POS_Y,
            fallbackAbove
        );

        for (int z = 0; z < VOXEL_FLUID_MESH_GRID_SIZE; ++z) {
            for (int x = 0; x < VOXEL_FLUID_MESH_GRID_SIZE; ++x) {
                float h00 = fluidVertexHeight(top, x, z);
                float h10 = fluidVertexHeight(top, x + 1, z);
                float h11 = fluidVertexHeight(top, x + 1, z + 1);
                float h01 = fluidVertexHeight(top, x, z + 1);

                float x0 = (float)x * invGrid;
                float x1 = (float)(x + 1) * invGrid;
                float z0 = (float)z * invGrid;
                float z1 = (float)(z + 1) * invGrid;

                GeometryPoint a = point(
                    cellX + x0,
                    cellY + h00,
                    cellZ + z0
                );

                GeometryPoint b = point(
                    cellX + x1,
                    cellY + h10,
                    cellZ + z0
                );

                GeometryPoint c = point(
                    cellX + x1,
                    cellY + h11,
                    cellZ + z1
                );

                GeometryPoint d = point(
                    cellX + x0,
                    cellY + h01,
                    cellZ + z1
                );

                GeometryPoint inside = point(
                    cellX + (x0 + x1) * 0.5f,
                    cellY + (
                        h00 + h10 + h11 + h01
                    ) * 0.25f - 0.05f,
                    cellZ + (z0 + z1) * 0.5f
                );

                const int maskIndex =
                    z * VOXEL_FLUID_MESH_GRID_SIZE + x;

                if (
                    maskAbove[maskIndex] &&
                    top[x][z] >= 0.999f &&
                    top[x + 1][z] >= 0.999f &&
                    top[x + 1][z + 1] >= 0.999f &&
                    top[x][z + 1] >= 0.999f
                ) {
                    continue;
                }

                addFluidOrientedQuad(
                    builder,
                    a, b, c, d,
                    inside,
                    r, g, blue,
                    texture
                );

                if (builder->failed)
                    return false;
            }
        }
    }

    /*
     * Gases also get a lower cap, since they can occupy space
     * without resting on a solid surface.
     *
     * Water never needs this mask or this geometry.
     */
    if (gaseous && !hasFluidBelow) {
        const Block neighborBelow =
            blocks[CORNER_BLOCK_INDEX(cellX, cellY - 1, cellZ)];

        uint8_t fallbackBelow[
            VOXEL_FLUID_MESH_GRID_SIZE * VOXEL_FLUID_MESH_GRID_SIZE
        ];

        const uint8_t *maskBelow = fluidGetOcclusionMask(
            faceCache,
            neighborBelow,
            FLUID_SIDE_NEG_Y,
            fallbackBelow
        );

        for (int z = 0; z < VOXEL_FLUID_MESH_GRID_SIZE; ++z) {
            for (int x = 0; x < VOXEL_FLUID_MESH_GRID_SIZE; ++x) {
                float h00 = fluidVertexHeight(bottom, x, z);
                float h10 = fluidVertexHeight(bottom, x + 1, z);
                float h11 = fluidVertexHeight(bottom, x + 1, z + 1);
                float h01 = fluidVertexHeight(bottom, x, z + 1);

                float x0 = (float)x * invGrid;
                float x1 = (float)(x + 1) * invGrid;
                float z0 = (float)z * invGrid;
                float z1 = (float)(z + 1) * invGrid;

                GeometryPoint a = point(
                    cellX + x0,
                    cellY + h00,
                    cellZ + z0
                );

                GeometryPoint b = point(
                    cellX + x1,
                    cellY + h10,
                    cellZ + z0
                );

                GeometryPoint c = point(
                    cellX + x1,
                    cellY + h11,
                    cellZ + z1
                );

                GeometryPoint d = point(
                    cellX + x0,
                    cellY + h01,
                    cellZ + z1
                );

                GeometryPoint inside = point(
                    cellX + (x0 + x1) * 0.5f,
                    cellY + (
                        h00 + h10 + h11 + h01
                    ) * 0.25f + 0.05f,
                    cellZ + (z0 + z1) * 0.5f
                );

                const int maskIndex =
                    z * VOXEL_FLUID_MESH_GRID_SIZE + x;

                if (
                    maskBelow[maskIndex] &&
                    bottom[x][z] <= 0.001f &&
                    bottom[x + 1][z] <= 0.001f &&
                    bottom[x + 1][z + 1] <= 0.001f &&
                    bottom[x][z + 1] <= 0.001f
                ) {
                    continue;
                }

                addFluidOrientedQuad(
                    builder,
                    a, b, c, d,
                    inside,
                    r, g, blue,
                    texture
                );

                if (builder->failed)
                    return false;
            }
        }
    }

    /*
     * Boundary walls.
     *
     * Only calculate a block occlusion mask if this side is
     * actually exposed to air or another fluid type.
     */
    const uint8_t *maskNegX = NULL;
    const uint8_t *maskPosX = NULL;
    const uint8_t *maskNegZ = NULL;
    const uint8_t *maskPosZ = NULL;

    uint8_t fallbackNegX[
        VOXEL_FLUID_MESH_GRID_SIZE * VOXEL_FLUID_MESH_GRID_SIZE
    ];

    uint8_t fallbackPosX[
        VOXEL_FLUID_MESH_GRID_SIZE * VOXEL_FLUID_MESH_GRID_SIZE
    ];

    uint8_t fallbackNegZ[
        VOXEL_FLUID_MESH_GRID_SIZE * VOXEL_FLUID_MESH_GRID_SIZE
    ];

    uint8_t fallbackPosZ[
        VOXEL_FLUID_MESH_GRID_SIZE * VOXEL_FLUID_MESH_GRID_SIZE
    ];

    if (!hasFluidNegX) {
        const Block neighbor =
            blocks[CORNER_BLOCK_INDEX(cellX - 1, cellY, cellZ)];

        maskNegX = fluidGetOcclusionMask(
            faceCache,
            neighbor,
            FLUID_SIDE_POS_X,
            fallbackNegX
        );
    }

    if (!hasFluidPosX) {
        const Block neighbor =
            blocks[CORNER_BLOCK_INDEX(cellX + 1, cellY, cellZ)];

        maskPosX = fluidGetOcclusionMask(
            faceCache,
            neighbor,
            FLUID_SIDE_NEG_X,
            fallbackPosX
        );
    }

    if (!hasFluidNegZ) {
        const Block neighbor =
            blocks[CORNER_BLOCK_INDEX(cellX, cellY, cellZ - 1)];

        maskNegZ = fluidGetOcclusionMask(
            faceCache,
            neighbor,
            FLUID_SIDE_POS_Z,
            fallbackNegZ
        );
    }

    if (!hasFluidPosZ) {
        const Block neighbor =
            blocks[CORNER_BLOCK_INDEX(cellX, cellY, cellZ + 1)];

        maskPosZ = fluidGetOcclusionMask(
            faceCache,
            neighbor,
            FLUID_SIDE_NEG_Z,
            fallbackPosZ
        );
    }

    for (int i = 0; i < VOXEL_FLUID_MESH_GRID_SIZE; ++i) {
        float t0 = (float)i * invGrid;
        float t1 = (float)(i + 1) * invGrid;

        float hNegX0 = fluidVertexHeight(top, 0, i);
        float hNegX1 = fluidVertexHeight(top, 0, i + 1);
        float bNegX0 = fluidVertexHeight(bottom, 0, i);
        float bNegX1 = fluidVertexHeight(bottom, 0, i + 1);

        float hPosX0 = fluidVertexHeight(
            top, VOXEL_FLUID_MESH_GRID_SIZE, i
        );
        float hPosX1 = fluidVertexHeight(
            top, VOXEL_FLUID_MESH_GRID_SIZE, i + 1
        );
        float bPosX0 = fluidVertexHeight(
            bottom, VOXEL_FLUID_MESH_GRID_SIZE, i
        );
        float bPosX1 = fluidVertexHeight(
            bottom, VOXEL_FLUID_MESH_GRID_SIZE, i + 1
        );

        float hNegZ0 = fluidVertexHeight(top, i, 0);
        float hNegZ1 = fluidVertexHeight(top, i + 1, 0);
        float bNegZ0 = fluidVertexHeight(bottom, i, 0);
        float bNegZ1 = fluidVertexHeight(bottom, i + 1, 0);

        float hPosZ0 = fluidVertexHeight(
            top, i, VOXEL_FLUID_MESH_GRID_SIZE
        );
        float hPosZ1 = fluidVertexHeight(
            top, i + 1, VOXEL_FLUID_MESH_GRID_SIZE
        );
        float bPosZ0 = fluidVertexHeight(
            bottom, i, VOXEL_FLUID_MESH_GRID_SIZE
        );
        float bPosZ1 = fluidVertexHeight(
            bottom, i + 1, VOXEL_FLUID_MESH_GRID_SIZE
        );

        for (int j = 0; j < VOXEL_FLUID_MESH_GRID_SIZE; ++j) {
            const int maskIndex =
                j * VOXEL_FLUID_MESH_GRID_SIZE + i;

            if (!hasFluidNegX && !maskNegX[maskIndex]) {
                addFluidSideBand(
                    builder, FLUID_SIDE_NEG_X,
                    cellX, cellY, cellZ,
                    t0, t1,
                    bNegX0, bNegX1,
                    hNegX0, hNegX1,
                    j,
                    r, g, blue, texture
                );
            }

            if (!hasFluidPosX && !maskPosX[maskIndex]) {
                addFluidSideBand(
                    builder, FLUID_SIDE_POS_X,
                    cellX, cellY, cellZ,
                    t0, t1,
                    bPosX0, bPosX1,
                    hPosX0, hPosX1,
                    j,
                    r, g, blue, texture
                );
            }

            if (!hasFluidNegZ && !maskNegZ[maskIndex]) {
                addFluidSideBand(
                    builder, FLUID_SIDE_NEG_Z,
                    cellX, cellY, cellZ,
                    t0, t1,
                    bNegZ0, bNegZ1,
                    hNegZ0, hNegZ1,
                    j,
                    r, g, blue, texture
                );
            }

            if (!hasFluidPosZ && !maskPosZ[maskIndex]) {
                addFluidSideBand(
                    builder, FLUID_SIDE_POS_Z,
                    cellX, cellY, cellZ,
                    t0, t1,
                    bPosZ0, bPosZ1,
                    hPosZ0, hPosZ1,
                    j,
                    r, g, blue, texture
                );
            }

            if (builder->failed)
                return false;
        }
    }

    return true;
}

#define FLUID_SPACE_CACHE_BITS 8
#define FLUID_SPACE_CACHE_SIZE (1u << FLUID_SPACE_CACHE_BITS)
#define FLUID_SPACE_CACHE_MASK (FLUID_SPACE_CACHE_SIZE - 1u)

typedef struct {
    uint32_t key;
    VoxelFluidSpace space;
    uint8_t availableIndices[VOXEL_FLUID_GRID_SIZE]
                            [VOXEL_FLUID_GRID_SIZE *
                             VOXEL_FLUID_GRID_SIZE];

    uint8_t availableCount[VOXEL_FLUID_GRID_SIZE];

    bool valid;
    bool occupied;
} FluidSpaceCacheEntry;

typedef struct {
    FluidSpaceCacheEntry entries[FLUID_SPACE_CACHE_SIZE];
} FluidSpaceCache;

/*
 * Block is a compact 32-bit bitfield structure.
 * Hash its complete representation so different block shapes,
 * dimensions and rotations never share a cache entry.
 */
static uint32_t fluidSpaceCacheHash(Block block)
{
    uint32_t key;
    memcpy(&key, &block, sizeof(key));

    key ^= key >> 16;
    key *= 0x7FEB352Du;
    key ^= key >> 15;
    key *= 0x846CA68Bu;
    key ^= key >> 16;

    return key & FLUID_SPACE_CACHE_MASK;
}

static const FluidSpaceCacheEntry *fluidSpaceCacheGet(
    FluidSpaceCache *cache,
    Block block
) {
    uint32_t key;
    memcpy(&key, &block, sizeof(key));

    FluidSpaceCacheEntry *entry =
        &cache->entries[fluidSpaceCacheHash(block)];

    if (entry->occupied && entry->key == key)
        return entry->valid ? entry : NULL;

    VoxelFluidSpace space;
    bool valid = voxelBuildFluidSpace(block, &space);

    entry->key = key;
    entry->space = space;
    entry->valid = valid;
    entry->occupied = true;

    memset(entry->availableCount, 0, sizeof(entry->availableCount));

    if (!valid)
        return NULL;

    /*
     * Precompute the available samples for every horizontal
     * layer. This is the expensive scanning that previously
     * happened for every individual fluid cell.
     */
    for (uint8_t y = 0; y < VOXEL_FLUID_GRID_SIZE; ++y) {
        uint8_t count = 0;

        for (uint8_t z = 0; z < VOXEL_FLUID_GRID_SIZE; ++z) {
            for (uint8_t x = 0; x < VOXEL_FLUID_GRID_SIZE; ++x) {
                if (voxelFluidSpaceIsSolid(&entry->space, x, y, z))
                    continue;

                entry->availableIndices[y][count++] =
                    (uint8_t)(x + z * VOXEL_FLUID_GRID_SIZE);
            }
        }

        entry->availableCount[y] = count;
    }

    return entry;
}

static bool voxelBuildFluidOccupancyCached(
    const FluidSpaceCacheEntry *entry,
    uint16_t amount,
    int8_t flowY,
    VoxelFluidOccupancy *out
) {
    if (!entry || !entry->valid || !out)
        return false;

    memset(out, 0, sizeof(*out));

    if (flowY < -1 || flowY > 1)
        return false;

    if (amount > entry->space.capacity)
        return false;

    out->amount = amount;

    if (amount == 0)
        return true;

    uint32_t remaining = amount;

    for (int layer = 0; layer < VOXEL_FLUID_GRID_SIZE; ++layer) {
        int y = flowY > 0
            ? VOXEL_FLUID_GRID_SIZE - 1 - layer
            : layer;

        uint32_t availableCount = entry->availableCount[y];

        if (availableCount == 0)
            continue;

        uint32_t fillCount = remaining < availableCount
            ? remaining
            : availableCount;

        const uint8_t *available =
            entry->availableIndices[y];

        for (uint32_t i = 0; i < fillCount; ++i) {
            uint32_t selected;

            if (fillCount == availableCount) {
                selected = i;
            }
            else {
                /*
                 * Preserve the original even distribution
                 * across partially filled layers.
                 */
                selected =
                    ((2u * i + 1u) * availableCount) /
                    (2u * fillCount);

                if (selected >= availableCount)
                    selected = availableCount - 1;
            }

            uint32_t localIndex = available[selected];

            uint32_t x =
                localIndex % VOXEL_FLUID_GRID_SIZE;

            uint32_t z =
                localIndex / VOXEL_FLUID_GRID_SIZE;

            uint32_t index =
                x +
                (uint32_t)y * VOXEL_FLUID_GRID_SIZE +
                z * VOXEL_FLUID_GRID_SIZE *
                    VOXEL_FLUID_GRID_SIZE;

            fluidOccupancySet(out, index);
        }

        remaining -= fillCount;

        if (remaining == 0)
            break;
    }

    return remaining == 0;
}

bool voxelBuildFluidMeshFromBlocksAndFluids(
    const Block blocks[CORNER_PADDED_VOLUME],
    const FluidCell fluids[CORNER_PADDED_VOLUME],
    VoxelMesh *out
) {
    if (!out)
        return false;

    memset(out, 0, sizeof(*out));

    static const Block emptyBlocks[CORNER_PADDED_VOLUME] = {0};
    static const FluidCell emptyFluids[CORNER_PADDED_VOLUME] = {0};

    if (!blocks)
        blocks = emptyBlocks;

    if (!fluids)
        fluids = emptyFluids;

    FluidQuadList fluidQuads = {0};
    FluidSpaceCache spaceCache = {0};

    GeometryBuilder fluidBuilder = {
        .alpha = 1.0f,
        .fluidQuads = &fluidQuads
    };

    FluidFaceCache faceCache = {0};

    for (int z = 0; z < CORNER_SIZE; ++z) {
        for (int y = 0; y < CORNER_SIZE; ++y) {
            for (int x = 0; x < CORNER_SIZE; ++x) {
                size_t index = CORNER_BLOCK_INDEX(x, y, z);

                FluidCell fluid = fluids[index];

                if (voxelFluidIsEmpty(fluid))
                    continue;

                if (
                    !isRegisteredFluidType(fluid.type) ||
                    fluid.amount > FLUID_MAX_AMOUNT
                ) {
                    goto fail;
                }

                bool enclosed =
                    fluidNeighborMatches(fluids, x - 1, y, z, fluid.type) &&
                    fluidNeighborMatches(fluids, x + 1, y, z, fluid.type) &&
                    fluidNeighborMatches(fluids, x, y - 1, z, fluid.type) &&
                    fluidNeighborMatches(fluids, x, y + 1, z, fluid.type) &&
                    fluidNeighborMatches(fluids, x, y, z - 1, fluid.type) &&
                    fluidNeighborMatches(fluids, x, y, z + 1, fluid.type);

                if (enclosed)
                    continue;

                const FluidDefinition *definition =
                    voxelFluidGetDefinition(fluid.type);

                const VoxelFluidMaterial *material =
                    voxelGetFluidMaterial(fluid.type);

                if (!definition || !material)
                    goto fail;

                VoxelFluidOccupancy occupancy;
                const FluidSpaceCacheEntry *spaceEntry =
                    fluidSpaceCacheGet(&spaceCache, blocks[index]);

                if (!spaceEntry)
                    goto fail;

                if (!voxelBuildFluidOccupancyCached(
                    spaceEntry,
                    fluid.amount,
                    definition->flowY,
                    &occupancy
                )) {
                    goto fail;
                }

                if (!buildFluidCellSurface(
                    &fluidBuilder,
                    &faceCache,
                    blocks,
                    fluids,
                    &occupancy,
                    material,
                    x, y, z,
                    fluid.type,
                    definition->gaseous
                )) {
                    goto fail;
                }

                if (fluidBuilder.failed)
                    goto fail;
            }
        }
    }

    if (!buildGreedyFluidMesh(&fluidBuilder, &fluidQuads))
        goto fail;

    SDL_free(fluidQuads.items);
    fluidQuads.items = NULL;

    out->translucent = fluidBuilder.mesh;
    memset(&fluidBuilder.mesh, 0, sizeof(fluidBuilder.mesh));

    return true;

fail:
    SDL_free(fluidQuads.items);
    voxelGeometryDestroy(&fluidBuilder.mesh);
    voxelMeshDestroy(out);

    return false;
}


bool voxelBuildMeshFromBlocksAndFluids(
    const Block blocks[CORNER_PADDED_VOLUME],
    const FluidCell fluids[CORNER_PADDED_VOLUME],
    VoxelMesh *out,
    bool buildCollisionMesh
) {
    if (!out)
        return false;

    memset(out, 0, sizeof(*out));

    static const Block emptyBlocks[CORNER_PADDED_VOLUME] = {0};

    if (!blocks)
        blocks = emptyBlocks;

    if (!voxelBuildMeshFromBlocks(
        blocks,
        out,
        buildCollisionMesh
    )) {
        return false;
    }

    VoxelMesh fluidMesh = {0};

    if (!voxelBuildFluidMeshFromBlocksAndFluids(
        blocks,
        fluids,
        &fluidMesh
    )) {
        voxelMeshDestroy(out);
        return false;
    }

    if (fluidMesh.translucent.vertexCount > 0) {
        GeometryBuilder combined = {
            .mesh = out->translucent,
            .vertexCapacity = out->translucent.vertexCount,
            .indexCapacity = out->translucent.indexCount,
            .alpha = 1.0f
        };

        if (!appendMesh(
            &combined,
            &fluidMesh.translucent,
            0.0f, 0.0f, 0.0f
        )) {
            out->translucent = combined.mesh;
            voxelMeshDestroy(&fluidMesh);
            voxelMeshDestroy(out);
            return false;
        }

        out->translucent = combined.mesh;
    }

    voxelMeshDestroy(&fluidMesh);

    return true;
}