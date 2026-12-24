
#include "voxel_geometry.h"
#include "definition_loader.h"

#define VOXEL_WHITE_TEXTURE \
    { .u = 0.0f, .v = 0.0f, .width = 1.0f / 32.0f, .height = 1.0f / 32.0f }

static VoxelMaterial *materials;
static size_t materialCount;

static toml_datum_t getValue(toml_datum_t table, const char *key)
{
    return toml_get(table, key);
}

static bool getBool(toml_datum_t table, const char *key, bool fallback)
{
    toml_datum_t value = getValue(table, key);
    return value.type == TOML_BOOLEAN ? value.u.boolean : fallback;
}

static double getNumber(toml_datum_t table, const char *key, double fallback)
{
    toml_datum_t value = getValue(table, key);

    if (value.type == TOML_INT64)
        return (double)value.u.int64;

    if (value.type == TOML_FP64)
        return value.u.fp64;

    return fallback;
}

static const char *getString(toml_datum_t table, const char *key)
{
    toml_datum_t value = getValue(table, key);
    return value.type == TOML_STRING ? value.u.s : NULL;
}

static void readTint(toml_datum_t properties, uint8_t tint[3])
{
    toml_datum_t value = getValue(properties, "tint");

    tint[0] = tint[1] = tint[2] = 255;

    if (value.type != TOML_ARRAY || value.u.arr.size < 3)
        return;

    for (int i = 0; i < 3; ++i) {
        toml_datum_t component = value.u.arr.elem[i];

        if (component.type == TOML_INT64) {
            int64_t v = component.u.int64;
            if (v < 0) v = 0;
            if (v > 255) v = 255;
            tint[i] = (uint8_t)v;
        }
    }
}

static void readFaces(
    toml_datum_t faces,
    VoxelMaterial *material
) {
    static const char *faceNames[VOXEL_FACE_COUNT] = {
        "west", "east", "down", "up", "north", "south"
    };

    for (int i = 0; i < VOXEL_FACE_COUNT; ++i) {
        toml_datum_t face = getValue(faces, faceNames[i]);

        if (face.type != TOML_ARRAY || face.u.arr.size < 4)
            continue;

        toml_datum_t slot = face.u.arr.elem[0];
        toml_datum_t random = face.u.arr.elem[3];

        if (slot.type == TOML_INT64 && slot.u.int64 >= 0)
            material->faceTextureSlot[i] = (uint8_t)slot.u.int64;

        if (random.type == TOML_BOOLEAN && random.u.boolean)
            material->randomTextureRotationMask |= (uint8_t)(1u << i);
    }
}

static bool initializeBlockMaterial(
    const ContentDefinition *definition,
    VoxelMaterial *material
) {
    if (!definition || !material)
        return false;

    memset(material, 0, sizeof(*material));

    material->opacity = 1.0f;
    material->translucent = false;
    material->occludesOpaque = true;
    material->collidable = true;
    material->textureScale = 1.0f;

    for (int i = 0; i < VOXEL_FACE_COUNT; ++i)
        material->textures[i] = (VoxelAtlasRect)VOXEL_WHITE_TEXTURE;

    toml_datum_t properties = definition->properties;
    toml_datum_t faces = toml_get(definition->document.toptab, "faces");
    toml_datum_t model = toml_get(definition->document.toptab, "model");

    material->opacity = (float)getNumber(properties, "opacity", 1.0);
    material->translucent = getBool(properties, "translucent", false);
    material->occludesOpaque = getBool(properties, "occludes_opaque", true);
    material->collidable = getBool(properties, "collidable", true);

    material->density = (float)getNumber(properties, "density", 1.0);
    material->friction = (float)getNumber(properties, "friction", 1.0);

    material->hardness = (int32_t)getNumber(properties, "hardness", 60.0);
    material->toolLevel = (int32_t)getNumber(properties, "tool_level", 0.0);

    material->cancelsGravity = getBool(properties, "cancels_gravity", false);

    readTint(properties, material->tint);

    material->texturePath = getString(faces, "texture");
    material->textureScale = (float)getNumber(faces, "texture_scale", 1.0);

    material->slabSideTextureFullHeight =
        getBool(faces, "slab_uses_full_height", false);

    readFaces(faces, material);

    (void)model;
    return true;
}

bool voxelMaterialsInit(const DefinitionRegistry *registry)
{
    if (!registry || !registry->initialized || registry->blockCount == 0)
        return false;

    VoxelMaterial *newMaterials = calloc(
        registry->blockCount,
        sizeof(VoxelMaterial)
    );

    if (!newMaterials)
        return false;

    for (size_t i = 0; i < registry->blockCount; ++i) {
        if (!initializeBlockMaterial(
            &registry->blocks[i],
            &newMaterials[i]
        )) {
            free(newMaterials);
            return false;
        }
    }

    free(materials);
    materials = newMaterials;
    materialCount = registry->blockCount;

    return true;
}

void voxelMaterialsShutdown(void)
{
    free(materials);
    materials = NULL;
    materialCount = 0;
}

const VoxelMaterial *voxelGetMaterial(uint8_t type)
{
    if (!materials || type >= materialCount)
        return materials && materialCount ? &materials[0] : NULL;

    return &materials[type];
}

bool voxelSetMaterialOpacity(uint8_t type, float opacity)
{
    if (!materials || type == 0 || type >= materialCount)
        return false;

    if (!(opacity >= 0.0f && opacity <= 1.0f))
        return false;

    materials[type].opacity = opacity;
    return true;
}

bool voxelSetMaterialFaceTexture(
    uint8_t type,
    VoxelFace face,
    VoxelAtlasRect rect
) {
    if (!materials || type == 0 || type >= materialCount)
        return false;

    if (face < 0 || face >= VOXEL_FACE_COUNT)
        return false;

    if (
        !(rect.u >= 0.0f && rect.u <= 1.0f) ||
        !(rect.v >= 0.0f && rect.v <= 1.0f) ||
        !(rect.width > 0.0f && rect.width <= 1.0f) ||
        !(rect.height > 0.0f && rect.height <= 1.0f) ||
        rect.u + rect.width > 1.0f ||
        rect.v + rect.height > 1.0f
    )
        return false;

    materials[type].textures[face] = rect;
    return true;
}

bool voxelSetMaterialFaceRotation(
    uint8_t type,
    VoxelFace face,
    uint8_t quarterTurns
) {
    if (
        !materials ||
        type == 0 ||
        type >= materialCount ||
        face < 0 ||
        face >= VOXEL_FACE_COUNT ||
        quarterTurns >= 4
    )
        return false;

    materials[type].textureRotation[face] = quarterTurns;
    return true;
}

bool voxelSetMaterialFaceRandomRotation(
    uint8_t type,
    VoxelFace face,
    bool enabled
) {
    if (
        !materials ||
        type == 0 ||
        type >= materialCount ||
        face < 0 ||
        face >= VOXEL_FACE_COUNT
    )
        return false;

    uint8_t bit = (uint8_t)(1u << face);

    if (enabled)
        materials[type].randomTextureRotationMask |= bit;
    else
        materials[type].randomTextureRotationMask &= (uint8_t)~bit;

    return true;
}

static VoxelFluidMaterial fluidMaterials[FLUID_TYPE_COUNT] = {
    [FLUID_NONE] = {
        .texturePath = NULL,
        .opacity = 0.0f
    },

    [FLUID_WATER] = {
        .texturePath = "resources/textures/fluids/water.png",
        .opacity = 0.72f
    },

    [FLUID_STEAM] = {
        .texturePath = "resources/textures/fluids/steam.png",
        .opacity = 0.42f
    },

    [FLUID_LAVA] = {
        .texturePath = "resources/textures/fluids/lava.png",
        .opacity = 1.0f
    },
};

const VoxelFluidMaterial *voxelGetFluidMaterial(FluidType type)
{
    if (type <= FLUID_NONE || type >= FLUID_TYPE_COUNT)
        return &fluidMaterials[FLUID_NONE];

    return &fluidMaterials[type];
}

bool voxelSetFluidMaterialTexture(FluidType type, VoxelAtlasRect rect)
{
    if (type <= FLUID_NONE || type >= FLUID_TYPE_COUNT)
        return false;

    if (
        !(rect.u >= 0.0f && rect.u <= 1.0f) ||
        !(rect.v >= 0.0f && rect.v <= 1.0f) ||
        !(rect.width > 0.0f && rect.width <= 1.0f) ||
        !(rect.height > 0.0f && rect.height <= 1.0f) ||
        rect.u + rect.width > 1.0f ||
        rect.v + rect.height > 1.0f
    ) {
        return false;
    }

    fluidMaterials[type].texture = rect;
    return true;
}