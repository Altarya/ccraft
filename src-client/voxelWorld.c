#include "voxelWorld.h"
#include "district.h"

VoxelWorld theWorld;
uint64_t worldSeed = 0;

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

    // Zero indicates that the ID space is exhausted.
    // UINT64_MAX itself can still be used.
    if (id == UINT64_MAX)
        world->nextAssemblyId = 0;
    else
        world->nextAssemblyId++;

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

    return true;
}

bool voxelWorldRebuildDirtyAssemblies(VoxelWorld *world) {
    if (!world)
        return false;

    bool success = true;

    for (c_each(it, AssemblyMap, world->assemblies)) {
        VoxelAssembly *assembly = it.ref->second;

        if (assembly->dirty &&
            !voxelAssemblyRebuildMesh(assembly)) {
            success = false;
        }

        if (assembly->collisionDirty &&
            !voxelAssemblyRebuildCollision(assembly)) {
            success = false;
        }
    }

    return success;
}