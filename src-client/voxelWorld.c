#include "voxelWorld.h"
#include "district.h"
#include "window.h"

VoxelWorld theWorld;
uint64_t worldSeed = 0;
bool theWorldInitialized = false;

static bool rebuildOneAssembly(
    VoxelWorld *world,
    VoxelAssembly *assembly
) {
    bool success = true;

    if (assembly->dirty || assembly->gpuDirty) {
        if (!voxelAssemblyRebuildMesh(assembly))
            success = false;
    }

    if (assembly->collisionDirty) {
        if (!voxelAssemblyRebuildCollision(assembly))
            success = false;
    }

    if (!success)
        voxelWorldQueueAssembly(world, assembly);

    return success;
}

bool voxelWorldInit(VoxelWorld *world) {
    if (!world)
        return false;

    SDL_memset(world, 0, sizeof(*world));

    world->districts = DistrictMap_init();

    world->assemblies = AssemblyMap_init();
    world->nextAssemblyId = 1;

    return true;
}

District *voxelWorldFindDistrict(VoxelWorld *world, int64_t x, int64_t y, int64_t z) {
    if (!world)
        return NULL;

    DistrictKey key = {
        .x = x,
        .y = y,
        .z = z
    };

    DistrictMap_iter it = DistrictMap_find(
        &world->districts,
        key
    );

    return it.ref ? it.ref->second : NULL;
}

bool voxelWorldAddDistrict(VoxelWorld *world, int64_t x, int64_t y, int64_t z) {
    if (!world)
        return false;

    // Don't create duplicate districts.
    if (voxelWorldFindDistrict(world, x, y, z))
        return false;

    District *district = voxelDistrictInit(x, y, z);

    if (!district)
        return false;

    DistrictKey key = {
        .x = x,
        .y = y,
        .z = z
    };

    DistrictMap_insert(
        &world->districts,
        key,
        district
    );

    return true;
}


void voxelWorldDestroy(VoxelWorld *world) {
    if (!world)
        return;

    // Destroy every district and its contents.
    for (c_each(it, DistrictMap, world->districts)) {
        District *district = it.ref->second;

        voxelDistrictDestroy(district);
    }

    DistrictMap_drop(&world->districts);

    for (c_each(it, AssemblyMap, world->assemblies)) {
        voxelAssemblyDestroy(it.ref->second);
    }

    AssemblyMap_drop(&world->assemblies);

    SDL_free(world->dirtyAssemblyIds);
    world->dirtyAssemblyIds = NULL;

    SDL_memset(world, 0, sizeof(*world));
}

bool voxelWorldRemoveDistrict(VoxelWorld *world, int64_t x, int64_t y, int64_t z) {
    if (!world)
        return false;

    DistrictKey key = {
        .x = x,
        .y = y,
        .z = z
    };

    DistrictMap_iter it = DistrictMap_find(&world->districts, key);

    if (!it.ref)
        return false;

    District *district = it.ref->second;

    /*
     * Never remove a district that still owns corners.
     */
    if (!voxelDistrictIsEmpty(district))
        return false;

    voxelDistrictDestroy(district);

    DistrictMap_erase_at(&world->districts, it);

    return true;
}

VoxelAssembly *voxelWorldFindAssembly(VoxelWorld *world, uint64_t id) {
    if (!world || id == 0)
        return NULL;

    AssemblyMap_iter it = AssemblyMap_find(
        &world->assemblies,
        id
    );

    return it.ref ? it.ref->second : NULL;
}

VoxelAssembly *voxelWorldCreateAssembly(VoxelWorld *world) {
    if (!world || world->nextAssemblyId == 0)
        return NULL;

    uint64_t id = world->nextAssemblyId;

    VoxelAssembly *assembly = voxelAssemblyInit(id);

    if (!assembly)
        return NULL;

    AssemblyMap_insert(
        &world->assemblies,
        id,
        assembly
    );

    assembly->world = world;
    voxelWorldQueueAssembly(world, assembly);

    // Zero indicates that the ID space is exhausted.
    // UINT64_MAX itself can still be used.
    if (id == UINT64_MAX)
        world->nextAssemblyId = 0;
    else
        world->nextAssemblyId++;

    AUC++;
    
    return assembly;
}

bool voxelWorldRemoveAssembly(VoxelWorld *world, uint64_t id) {
    if (!world || id == 0)
        return false;

    AssemblyMap_iter it = AssemblyMap_find(
        &world->assemblies,
        id
    );

    if (!it.ref)
        return false;

    VoxelAssembly *assembly = it.ref->second;

    voxelAssemblyDestroy(assembly);

    AssemblyMap_erase_at(
        &world->assemblies,
        it
    );

    AUC++;

    return true;
}

bool voxelWorldProcessDirtyAssemblies(
    VoxelWorld *world,
    size_t maxAssemblies
) {
    if (!world)
        return false;

    bool success = true;
    size_t processed = 0;

    /*
     * Allocation failure recovery: scan the map only when
     * the queue could not be maintained.
     */
    if (world->assemblyQueueFallback) {
        bool remaining = false;

        for (c_each(it, AssemblyMap, world->assemblies)) {
            VoxelAssembly *assembly = it.ref->second;

            if (!assembly)
                continue;

            assembly->rebuildQueued = false;

            if (!assembly->dirty &&
                !assembly->gpuDirty &&
                !assembly->collisionDirty) {
                continue;
            }

            if (processed >= maxAssemblies) {
                remaining = true;
                break;
            }

            ++processed;

            if (!rebuildOneAssembly(world, assembly))
                success = false;

            AUC++;
        }

        if (!remaining && success)
            world->assemblyQueueFallback = false;

        return success;
    }

    /*
     * Only process entries that existed when this pass began.
     * Failed rebuilds can append themselves for a later pass.
     */
    const size_t queueEnd = world->dirtyAssemblyCount;

    while (
        world->dirtyAssemblyRead < queueEnd &&
        processed < maxAssemblies
    ) {
        uint64_t id =
            world->dirtyAssemblyIds[world->dirtyAssemblyRead++];

        VoxelAssembly *assembly =
            voxelWorldFindAssembly(world, id);

        // The assembly may have been deleted after being queued.
        if (!assembly)
            continue;

        assembly->rebuildQueued = false;

        if (!assembly->dirty &&
            !assembly->gpuDirty &&
            !assembly->collisionDirty) {
            continue;
        }

        ++processed;

        if (!rebuildOneAssembly(world, assembly))
            success = false;
    }

    if (world->dirtyAssemblyRead == world->dirtyAssemblyCount) {
        world->dirtyAssemblyRead = 0;
        world->dirtyAssemblyCount = 0;
    }

    return success;
}

bool voxelWorldRebuildDirtyAssemblies(VoxelWorld *world) {
    return voxelWorldProcessDirtyAssemblies(world, SIZE_MAX);
}

bool voxelWorldQueueAssembly(
    VoxelWorld *world,
    VoxelAssembly *assembly
) {
    if (!world || !assembly)
        return false;

    if (assembly->rebuildQueued)
        return true;

    if (world->assemblyQueueFallback)
        return true;

    if (world->dirtyAssemblyRead == world->dirtyAssemblyCount) {
        world->dirtyAssemblyRead = 0;
        world->dirtyAssemblyCount = 0;
    }

    /* Compact only when the queue is actually full. */
    if (
        world->dirtyAssemblyCount >= world->dirtyAssemblyCapacity &&
        world->dirtyAssemblyRead > 0
    ) {
        size_t remaining =
            world->dirtyAssemblyCount - world->dirtyAssemblyRead;

        SDL_memmove(
            world->dirtyAssemblyIds,
            world->dirtyAssemblyIds + world->dirtyAssemblyRead,
            remaining * sizeof(uint64_t)
        );

        world->dirtyAssemblyCount = remaining;
        world->dirtyAssemblyRead = 0;
    }

    if (world->dirtyAssemblyCount ==
        world->dirtyAssemblyCapacity) {

        size_t capacity = world->dirtyAssemblyCapacity
            ? world->dirtyAssemblyCapacity * 2
            : 64;

        if (capacity < world->dirtyAssemblyCapacity ||
            capacity > SIZE_MAX / sizeof(uint64_t)) {
            world->assemblyQueueFallback = true;
            return false;
        }

        uint64_t *ids = SDL_realloc(
            world->dirtyAssemblyIds,
            capacity * sizeof(uint64_t)
        );

        if (!ids) {
            world->assemblyQueueFallback = true;
            return false;
        }

        world->dirtyAssemblyIds = ids;
        world->dirtyAssemblyCapacity = capacity;
    }

    world->dirtyAssemblyIds[
        world->dirtyAssemblyCount++
    ] = assembly->id;

    assembly->rebuildQueued = true;

    return true;
}

