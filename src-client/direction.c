#include "direction.h"
#include <SDL3/SDL_stdinc.h>

const ivec3 directionivec[6] = {
    {  0,  0, -1 },
    {  0,  0,  1 },
    {  1,  0,  0 },
    { -1,  0,  0 },
    {  0,  1,  0 },
    {  0, -1,  0 },
};

const vec3 directionvec[6] = {
    {  0,  0, -1 },
    {  0,  0,  1 },
    {  1,  0,  0 },
    { -1,  0,  0 },
    {  0,  1,  0 },
    {  0, -1,  0 },
};

Direction ivec3ToDirection(ivec3 v) {  
    for (size_t i = 0; i < 6; i++) {
        if (!SDL_memcmp(&directionivec[i], &v, sizeof(ivec3))) {
            return i;
        }
    }

    return 0;
}

Direction getOppositeCardinalDirection(Direction dir) {
    switch (dir)
    {
        case NORTH:
            return SOUTH;
        case SOUTH:
            return NORTH;
        case WEST:
            return EAST;
        case EAST:
            return WEST;
        case UP:
            return DOWN;
        case DOWN:
            return UP;
        default:
            return SOUTH;
    }
}
