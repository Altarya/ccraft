
#include "fluid.h"

static FluidDefinition *fluidDefinitions;
static size_t fluidDefinitionCount;

static toml_datum_t fluidGet(
    toml_datum_t table,
    const char *key
) {
    return toml_get(table, key);
}

static double fluidGetNumber(
    toml_datum_t table,
    const char *key,
    double fallback
) {
    toml_datum_t value = fluidGet(table, key);

    if (value.type == TOML_INT64)
        return (double)value.u.int64;

    if (value.type == TOML_FP64)
        return value.u.fp64;

    return fallback;
}

static bool fluidGetBool(
    toml_datum_t table,
    const char *key,
    bool fallback
) {
    toml_datum_t value = fluidGet(table, key);

    return value.type == TOML_BOOLEAN
        ? value.u.boolean
        : fallback;
}

static const char *fluidGetString(
    toml_datum_t table,
    const char *key
) {
    toml_datum_t value = fluidGet(table, key);

    return value.type == TOML_STRING
        ? value.u.s
        : NULL;
}

static void fluidReadTint(
    toml_datum_t properties,
    uint8_t tint[3]
) {
    tint[0] = 255;
    tint[1] = 255;
    tint[2] = 255;

    toml_datum_t value = fluidGet(properties, "tint");

    if (value.type != TOML_ARRAY || value.u.arr.size < 3)
        return;

    for (int i = 0; i < 3; ++i) {
        toml_datum_t component = value.u.arr.elem[i];

        if (component.type != TOML_INT64)
            continue;

        int64_t v = component.u.int64;

        if (v < 0) v = 0;
        if (v > 255) v = 255;

        tint[i] = (uint8_t)v;
    }
}

static void fluidReadLighting(
    toml_datum_t lighting,
    FluidDefinition *definition
) {
    definition->emissive =
        fluidGetBool(lighting, "is_emissive", false);

    toml_datum_t light =
        fluidGet(lighting, "light_source");

    if (light.type != TOML_ARRAY || light.u.arr.size < 5)
        return;

    for (int i = 0; i < 3; ++i) {
        toml_datum_t component = light.u.arr.elem[i];

        if (component.type == TOML_INT64) {
            int64_t v = component.u.int64;

            if (v < 0) v = 0;
            if (v > 255) v = 255;

            definition->lightColor[i] = (uint8_t)v;
        }
    }

    toml_datum_t radius = light.u.arr.elem[3];
    toml_datum_t falloff = light.u.arr.elem[4];

    if (radius.type == TOML_INT64)
        definition->lightRadius = (float)radius.u.int64;
    else if (radius.type == TOML_FP64)
        definition->lightRadius = (float)radius.u.fp64;

    if (falloff.type == TOML_INT64)
        definition->lightFalloff = (float)falloff.u.int64;
    else if (falloff.type == TOML_FP64)
        definition->lightFalloff = (float)falloff.u.fp64;
}

static bool fluidInitializeDefinition(
    const DefinitionRegistry *registry,
    const ContentDefinition *source,
    FluidDefinition *out
) {
    if (!registry || !source || !out)
        return false;

    memset(out, 0, sizeof(*out));

    toml_datum_t properties = source->properties;
    toml_datum_t root = source->document.toptab;
    toml_datum_t lighting = toml_get(root, "lighting");

    out->flowY = (int8_t)fluidGetNumber(
        properties, "flow_direction", -1
    );

    if (out->flowY < -1 || out->flowY > 1) {
        SDL_Log(
            "Fluid '%s' has invalid flow_direction.",
            source->name
        );
        return false;
    }

    double viscosity = fluidGetNumber(
        properties, "viscosity", 1
    );

    if (viscosity < 1) viscosity = 1;
    if (viscosity > UINT8_MAX) viscosity = UINT8_MAX;

    out->viscosity = (uint8_t)viscosity;
    out->gaseous = fluidGetBool(properties, "gaseous", false);

    out->sourceReplenishFraction = (float)fluidGetNumber(
        properties,
        "source_replenish_fraction",
        0.5
    );

    if (out->sourceReplenishFraction < 0.0f)
        out->sourceReplenishFraction = 0.0f;

    if (out->sourceReplenishFraction > 1.0f)
        out->sourceReplenishFraction = 1.0f;

    out->evaporationTime = (float)fluidGetNumber(
        properties, "evaporation_time", 0.0
    );

    double minimumAmount = fluidGetNumber(
        properties, "minimum_evaporation_amount", 0
    );

    if (minimumAmount < 0) minimumAmount = 0;
    if (minimumAmount > UINT16_MAX)
        minimumAmount = UINT16_MAX;

    out->minimumEvaporationAmount = (uint16_t)minimumAmount;

    int64_t evaporationResult = (int64_t)fluidGetNumber(
        properties, "evaporation_result",
        FLUID_EVAPORATION_DISAPPEAR
    );

    if (
        evaporationResult < FLUID_EVAPORATION_DISAPPEAR ||
        evaporationResult > FLUID_EVAPORATION_BLOCK
    ) {
        SDL_Log(
            "Fluid '%s' has invalid evaporation_result.",
            source->name
        );
        return false;
    }

    out->evaporationResult =
        (FluidEvaporationResult)evaporationResult;

    const char *evaporationTarget =
        fluidGetString(properties, "evaporates_to_material");

    if (out->evaporationResult == FLUID_EVAPORATION_FLUID) {
        const ContentDefinition *target =
            evaporationTarget
                ? definitionFindFluid(registry, evaporationTarget)
                : NULL;

        if (!target) {
            SDL_Log(
                "Fluid '%s' evaporates into unknown fluid '%s'.",
                source->name,
                evaporationTarget ? evaporationTarget : "(null)"
            );
            return false;
        }

        out->evaporationFluid = target->id;
    }
    else if (out->evaporationResult == FLUID_EVAPORATION_BLOCK) {
        const ContentDefinition *target =
            evaporationTarget
                ? definitionFindBlock(registry, evaporationTarget)
                : NULL;

        if (!target) {
            SDL_Log(
                "Fluid '%s' evaporates into unknown block '%s'.",
                source->name,
                evaporationTarget ? evaporationTarget : "(null)"
            );
            return false;
        }

        out->evaporationBlock = target->id;
    }

    double evaporationAmount = fluidGetNumber(
        properties,
        "evaporation_amount",
        0
    );

    if (evaporationAmount < 0)
        evaporationAmount = 0;

    if (evaporationAmount > UINT16_MAX)
        evaporationAmount = UINT16_MAX;

    out->evaporationAmount = (uint16_t)evaporationAmount;

    out->canBeStored =
        fluidGetBool(properties, "can_be_stored", true);

    double storageLevel = fluidGetNumber(
        properties, "fluid_storage_level", 0
    );

    if (storageLevel < 0) storageLevel = 0;
    if (storageLevel > UINT8_MAX) storageLevel = UINT8_MAX;

    out->storageLevel = (uint8_t)storageLevel;

    out->gravityModifier = (float)fluidGetNumber(
        properties, "gravity_modifier", 0.0
    );

    out->slipperyModifier = (float)fluidGetNumber(
        properties, "slippery_modifier", 0.0
    );

    out->dragModifier = (float)fluidGetNumber(
        properties, "drag_modifier", 0.0
    );

    double swimDamage = fluidGetNumber(
        properties, "damage_amount_on_swim", 0
    );

    if (swimDamage < 0) swimDamage = 0;
    if (swimDamage > UINT16_MAX)
        swimDamage = UINT16_MAX;

    out->damageAmountOnSwim = (uint16_t)swimDamage;

    out->opacity = (float)fluidGetNumber(
        properties, "opacity", 1.0
    );

    if (out->opacity < 0.0f) out->opacity = 0.0f;
    if (out->opacity > 1.0f) out->opacity = 1.0f;

    fluidReadTint(properties, out->tint);

    double flammability = fluidGetNumber(
        properties, "flammability", 0
    );

    if (flammability < 0) flammability = 0;
    if (flammability > UINT16_MAX)
        flammability = UINT16_MAX;

    out->flammability = (uint16_t)flammability;

    fluidReadLighting(lighting, out);

    return true;
}

bool voxelFluidDefinitionsInit(
    const DefinitionRegistry *registry
) {
    if (!registry || !registry->initialized)
        return false;

    FluidDefinition *newDefinitions = SDL_calloc(
        registry->fluidCount + 1,
        sizeof(FluidDefinition)
    );

    if (!newDefinitions)
        return false;

    for (size_t i = 0; i < registry->fluidCount; ++i) {
        const ContentDefinition *source = &registry->fluids[i];

        if (!fluidInitializeDefinition(
            registry,
            source,
            &newDefinitions[source->id]
        )) {
            SDL_free(newDefinitions);
            return false;
        }
    }

    SDL_free(fluidDefinitions);

    fluidDefinitions = newDefinitions;
    fluidDefinitionCount = registry->fluidCount + 1;

    return true;
}

void voxelFluidDefinitionsShutdown(void)
{
    SDL_free(fluidDefinitions);
    fluidDefinitions = NULL;
    fluidDefinitionCount = 0;
}

const FluidDefinition *voxelFluidGetDefinition(uint8_t type)
{
    if (
        !fluidDefinitions ||
        type == 0 ||
        type >= fluidDefinitionCount
    ) {
        return NULL;
    }

    return &fluidDefinitions[type];
}
