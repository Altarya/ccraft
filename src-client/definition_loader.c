#include "definition_loader.h"

#include <dirent.h>

DefinitionRegistry voxelContentDefinitions = {0};

/* ---------------------------------------------------------
 * Internal helpers
 * --------------------------------------------------------- */

static bool isTomlFile(const char *filename)
{
    if (!filename)
        return false;

    const size_t length = strlen(filename);

    return length > 5 &&
        strcmp(filename + length - 5, ".toml") == 0;
}

static bool isResourceIdValid(const char *name)
{
    if (!name || !*name)
        return false;

    const char *separator = strchr(name, ':');

    if (!separator || separator == name || separator[1] == '\0')
        return false;

    /* Only one namespace separator is permitted. */
    if (strchr(separator + 1, ':'))
        return false;

    for (const char *p = name; p < separator; ++p) {
        unsigned char c = (unsigned char)*p;

        if (
            !(c >= 'a' && c <= 'z') &&
            !(c >= '0' && c <= '9') &&
            c != '_' &&
            c != '-' &&
            c != '.'
        ) {
            return false;
        }
    }

    for (const char *p = separator + 1; *p; ++p) {
        unsigned char c = (unsigned char)*p;

        if (
            !(c >= 'a' && c <= 'z') &&
            !(c >= '0' && c <= '9') &&
            c != '_' &&
            c != '-' &&
            c != '.' &&
            c != '/'
        ) {
            return false;
        }
    }

    return true;
}

static bool isTable(toml_datum_t datum)
{
    return datum.type == TOML_TABLE;
}

static bool isString(toml_datum_t datum)
{
    return datum.type == TOML_STRING &&
        datum.u.s != NULL;
}

static bool validateRequiredSections(
    toml_datum_t root,
    bool isFluid
) {
    const char *sections[] = {
        "properties",
        "lighting",
        "faces",
        "sounds",
        "script"
    };

    for (size_t i = 0; i < sizeof(sections) / sizeof(sections[0]); ++i) {
        toml_datum_t section = toml_get(root, sections[i]);

        if (!isTable(section)) {
            SDL_Log(
                "Definition is missing required table [%s].",
                sections[i]
            );

            return false;
        }
    }

    if (!isFluid) {
        toml_datum_t model = toml_get(root, "model");

        if (!isTable(model)) {
            SDL_Log(
                "Block definition is missing required table [model]."
            );

            return false;
        }
    }

    return true;
}

static bool validateDefinition(
    toml_result_t *document,
    const char *path,
    bool isFluid,
    const char **outName,
    const char **outDisplayName,
    toml_datum_t *outProperties
) {
    if (!document || !document->ok)
        return false;

    toml_datum_t root = document->toptab;

    if (!validateRequiredSections(root, isFluid)) {
        SDL_Log("Invalid definition structure: %s", path);
        return false;
    }

    toml_datum_t properties = toml_get(root, "properties");

    toml_datum_t name = toml_get(properties, "name");
    toml_datum_t displayName = toml_get(properties, "display_name");

    if (!isString(name)) {
        SDL_Log(
            "Definition '%s' has no valid properties.name.",
            path
        );

        return false;
    }

    if (!isString(displayName)) {
        SDL_Log(
            "Definition '%s' has no valid properties.display_name.",
            path
        );

        return false;
    }

    if (!isResourceIdValid(name.u.s)) {
        SDL_Log(
            "Definition '%s' has invalid resource ID '%s'.",
            path,
            name.u.s
        );

        return false;
    }

    if (displayName.u.s[0] == '\0') {
        SDL_Log(
            "Definition '%s' has an empty display_name.",
            path
        );

        return false;
    }

    *outName = name.u.s;
    *outDisplayName = displayName.u.s;
    *outProperties = properties;

    return true;
}

/* ---------------------------------------------------------
 * Definition sorting
 * --------------------------------------------------------- */

static int compareDefinitions(
    const void *left,
    const void *right
) {
    const ContentDefinition *a = left;
    const ContentDefinition *b = right;

    /*
     * Air is always first, regardless of its filename
     * or the other resource namespaces.
     */
    const bool aIsAir =
        strcmp(a->name, "ccraft:air") == 0;

    const bool bIsAir =
        strcmp(b->name, "ccraft:air") == 0;

    if (aIsAir != bIsAir)
        return aIsAir ? -1 : 1;

    return strcmp(a->name, b->name);
}

static bool validateUniqueNames(
    ContentDefinition *definitions,
    size_t count,
    const char *category
) {
    for (size_t i = 1; i < count; ++i) {
        if (strcmp(
            definitions[i - 1].name,
            definitions[i].name
        ) == 0) {
            SDL_Log(
                "Duplicate %s definition resource ID: %s",
                category,
                definitions[i].name
            );

            return false;
        }
    }

    return true;
}

/* ---------------------------------------------------------
 * Directory loading
 * --------------------------------------------------------- */

static void freeDefinitions(
    ContentDefinition *definitions,
    size_t count
) {
    if (!definitions)
        return;

    for (size_t i = 0; i < count; ++i) {
        toml_free(definitions[i].document);

        SDL_free(definitions[i].path);
    }

    SDL_free(definitions);
}

static bool appendDefinition(
    ContentDefinition **definitions,
    size_t *count,
    ContentDefinition definition
) {
    if (*count >= DEFINITION_MAX_ID + 1u)
        return false;

    ContentDefinition *newDefinitions = SDL_realloc(
        *definitions,
        (*count + 1) * sizeof(ContentDefinition)
    );

    if (!newDefinitions)
        return false;

    *definitions = newDefinitions;

    (*definitions)[*count] = definition;
    ++(*count);

    return true;
}

static bool loadDefinitionDirectory(
    const char *directory,
    bool isFluid,
    ContentDefinition **outDefinitions,
    size_t *outCount
) {
    if (!directory || !outDefinitions || !outCount)
        return false;

    *outDefinitions = NULL;
    *outCount = 0;

    DIR *dir = opendir(directory);

    if (!dir) {
        SDL_Log(
            "Could not open definition directory '%s'.",
            directory
        );

        return false;
    }

    SDL_Log(
        "Loading %s definitions from '%s'...",
        isFluid ? "fluid" : "block",
        directory
    );

    bool success = true;

    struct dirent *entry;

    while ((entry = readdir(dir)) != NULL) {
        if (!isTomlFile(entry->d_name))
            continue;

        const size_t pathLength =
            strlen(directory) +
            strlen(entry->d_name) +
            2;

        char *path = SDL_malloc(pathLength);

        if (!path) {
            success = false;
            break;
        }

        SDL_snprintf(
            path,
            pathLength,
            "%s/%s",
            directory,
            entry->d_name
        );

        FILE *file = fopen(path, "rb");

        if (!file) {
            SDL_Log("Could not open definition file '%s'.", path);
            SDL_free(path);
            success = false;
            break;
        }

        toml_result_t document =
            toml_parse_file_named(file, path);

        fclose(file);

        if (!document.ok) {
            SDL_Log(
                "TOML parsing failed in '%s': %s",
                path,
                document.errmsg
            );

            toml_free(document);
            SDL_free(path);

            success = false;
            break;
        }

        const char *name = NULL;
        const char *displayName = NULL;
        toml_datum_t properties = {0};

        if (!validateDefinition(
            &document,
            path,
            isFluid,
            &name,
            &displayName,
            &properties
        )) {
            toml_free(document);
            SDL_free(path);

            success = false;
            break;
        }

        ContentDefinition definition = {
            .id = 0,
            .path = path,
            .name = name,
            .displayName = displayName,
            .document = document,
            .properties = properties
        };

        if (!appendDefinition(
            outDefinitions,
            outCount,
            definition
        )) {
            SDL_Log(
                "Could not allocate registry entry for '%s'.",
                name
            );

            toml_free(document);
            SDL_free(path);

            success = false;
            break;
        }

        SDL_Log(
            "  Loaded %s: %s",
            isFluid ? "fluid" : "block",
            name
        );
    }

    closedir(dir);

    if (!success) {
        freeDefinitions(*outDefinitions, *outCount);

        *outDefinitions = NULL;
        *outCount = 0;

        return false;
    }

    if (*outCount == 0) {
        SDL_Log(
            "No TOML definitions found in '%s'.",
            directory
        );

        return false;
    }

    qsort(
        *outDefinitions,
        *outCount,
        sizeof(ContentDefinition),
        compareDefinitions
    );

    if (!validateUniqueNames(
        *outDefinitions,
        *outCount,
        isFluid ? "fluid" : "block"
    )) {
        freeDefinitions(*outDefinitions, *outCount);

        *outDefinitions = NULL;
        *outCount = 0;

        return false;
    }

    return true;
}

/* ---------------------------------------------------------
 * Registry initialization
 * --------------------------------------------------------- */

bool definitionRegistryLoad(
    DefinitionRegistry *registry,
    const char *blockDirectory,
    const char *fluidDirectory
) {
    if (!registry || !blockDirectory || !fluidDirectory)
        return false;

    DefinitionRegistry loaded = {0};

    if (!loadDefinitionDirectory(
        blockDirectory,
        false,
        &loaded.blocks,
        &loaded.blockCount
    )) {
        definitionRegistryShutdown(&loaded);
        return false;
    }

    if (!loadDefinitionDirectory(
        fluidDirectory,
        true,
        &loaded.fluids,
        &loaded.fluidCount
    )) {
        definitionRegistryShutdown(&loaded);
        return false;
    }

    /*
     * Block ID 0 is reserved for ccraft:air.
     */
    if (strcmp(loaded.blocks[0].name, "ccraft:air") != 0) {
        SDL_Log(
            "Registry is missing the required ccraft:air definition."
        );

        definitionRegistryShutdown(&loaded);
        return false;
    }

    /*
     * The current FluidCell representation reserves ID 0
     * for FLUID_NONE. Real fluids start at ID 1.
     */
    if (loaded.blockCount > DEFINITION_MAX_ID + 1u) {
        SDL_Log("Too many block definitions.");
        definitionRegistryShutdown(&loaded);
        return false;
    }

    if (loaded.fluidCount > DEFINITION_MAX_ID) {
        SDL_Log("Too many fluid definitions.");
        definitionRegistryShutdown(&loaded);
        return false;
    }

    for (size_t i = 0; i < loaded.blockCount; ++i)
        loaded.blocks[i].id = (uint8_t)i;

    for (size_t i = 0; i < loaded.fluidCount; ++i)
        loaded.fluids[i].id = (uint8_t)(i + 1);

    loaded.initialized = true;

    /*
     * Only replace the previous registry after everything
     * has loaded and validated successfully.
     */
    definitionRegistryShutdown(registry);
    *registry = loaded;

    SDL_Log(
        "Definition registry initialized: %zu blocks, %zu fluids.",
        registry->blockCount,
        registry->fluidCount
    );

    return true;
}

bool definitionRegistryLoadDefaults(DefinitionRegistry *registry)
{
    return definitionRegistryLoad(
        registry,
        "resources/definitions/blocks",
        "resources/definitions/fluids"
    );
}

/* ---------------------------------------------------------
 * Registry shutdown
 * --------------------------------------------------------- */

void definitionRegistryShutdown(DefinitionRegistry *registry)
{
    if (!registry)
        return;

    freeDefinitions(
        registry->blocks,
        registry->blockCount
    );

    freeDefinitions(
        registry->fluids,
        registry->fluidCount
    );

    SDL_memset(registry, 0, sizeof(*registry));
}

/* ---------------------------------------------------------
 * Lookup
 * --------------------------------------------------------- */

const ContentDefinition *definitionGetBlock(
    const DefinitionRegistry *registry,
    uint8_t id
) {
    if (!registry || !registry->initialized)
        return NULL;

    if (id >= registry->blockCount)
        return NULL;

    const ContentDefinition *definition =
        &registry->blocks[id];

    return definition->id == id ? definition : NULL;
}

const ContentDefinition *definitionGetFluid(
    const DefinitionRegistry *registry,
    uint8_t id
) {
    if (!registry || !registry->initialized || id == 0)
        return NULL;

    const size_t index = (size_t)id - 1;

    if (index >= registry->fluidCount)
        return NULL;

    const ContentDefinition *definition =
        &registry->fluids[index];

    return definition->id == id ? definition : NULL;
}

const ContentDefinition *definitionFindBlock(
    const DefinitionRegistry *registry,
    const char *name
) {
    if (!registry || !registry->initialized || !name)
        return NULL;

    for (size_t i = 0; i < registry->blockCount; ++i) {
        if (strcmp(registry->blocks[i].name, name) == 0)
            return &registry->blocks[i];
    }

    return NULL;
}

const ContentDefinition *definitionFindFluid(
    const DefinitionRegistry *registry,
    const char *name
) {
    if (!registry || !registry->initialized || !name)
        return NULL;

    for (size_t i = 0; i < registry->fluidCount; ++i) {
        if (strcmp(registry->fluids[i].name, name) == 0)
            return &registry->fluids[i];
    }

    return NULL;
}