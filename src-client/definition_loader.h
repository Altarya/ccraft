#ifndef DEFINITION_LOADER_H
#define DEFINITION_LOADER_H

#include "commonHeaders.h"
#include "tomlc17.h"

#define DEFINITION_MAX_ID UINT8_MAX

typedef struct {
    uint8_t id;

    char *path;

    /*
     * These strings are owned by document.
     * They remain valid until definitionRegistryShutdown().
     */
    const char *name;
    const char *displayName;

    /*
     * The complete parsed TOML document.
     * Keep this alive so consumers can query any property.
     */
    toml_result_t document;

    /*
     * Cached reference to the [properties] table.
     */
    toml_datum_t properties;
} ContentDefinition;

typedef struct {
    ContentDefinition *blocks;
    size_t blockCount;

    ContentDefinition *fluids;
    size_t fluidCount;

    bool initialized;
} DefinitionRegistry;

extern DefinitionRegistry voxelContentDefinitions;

/*
 * Initialize from the standard resource directories.
 *
 * The registry must be zero-initialized before its first use:
 *
 *     DefinitionRegistry voxelContentDefinitions = {0};
 */
bool definitionRegistryLoadDefaults(DefinitionRegistry *registry);

/*
 * Initialize from explicitly supplied directories.
 */
bool definitionRegistryLoad(DefinitionRegistry *registry, const char *blockDirectory, const char *fluidDirectory);

/*
 * Release all parsed TOML documents and allocated memory.
 */
void definitionRegistryShutdown(DefinitionRegistry *registry);

/*
 * Look up definitions by runtime ID.
 *
 * Block ID 0 is always ccraft:air.
 * Fluid ID 0 is reserved for FLUID_NONE.
 */
const ContentDefinition *definitionGetBlock(const DefinitionRegistry *registry, uint8_t id);
const ContentDefinition *definitionGetFluid(const DefinitionRegistry *registry, uint8_t id);

/*
 * Look up definitions by namespaced resource ID.
 *
 * Examples:
 *     "ccraft:stone"
 *     "ccraft:water"
 */
const ContentDefinition *definitionFindBlock(const DefinitionRegistry *registry, const char *name);
const ContentDefinition *definitionFindFluid(const DefinitionRegistry *registry, const char *name);

#endif