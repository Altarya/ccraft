#include "voxelWorld.h"
#include "district.h"


// --------------------------------------------------
// Initialization
// --------------------------------------------------

bool voxelWorldInit(VoxelWorld *world)
{
    if (!world)
        return false;

    SDL_memset(world, 0, sizeof(*world));

    world->districts = DistrictMap_init();

    return true;
}


// --------------------------------------------------
// District lookup
// --------------------------------------------------

District *voxelWorldFindDistrict(
    VoxelWorld *world,
    int64_t x,
    int64_t y,
    int64_t z)
{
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


// --------------------------------------------------
// District creation
// --------------------------------------------------

bool voxelWorldAddDistrict(
    VoxelWorld *world,
    int64_t x,
    int64_t y,
    int64_t z)
{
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


// --------------------------------------------------
// Destruction
// --------------------------------------------------

void voxelWorldDestroy(VoxelWorld *world)
{
    if (!world)
        return;

    // Destroy every district and its contents.
    for (c_each(it, DistrictMap, world->districts)) {
        District *district = it.ref->second;

        voxelDistrictDestroy(district);
    }

    DistrictMap_drop(&world->districts);

    SDL_memset(world, 0, sizeof(*world));
}

bool voxelWorldRemoveDistrict(
    VoxelWorld *world,
    int64_t x,
    int64_t y,
    int64_t z
) {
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