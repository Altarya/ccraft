#ifndef DIRECTIONHED
#define DIRECTIONHED

#include <cglm/cglm.h>
#include <cglm/struct.h>
#include <assert.h>

typedef enum {
    NORTH = 0,//Side 1 'north'  -Z
    SOUTH,//Side 2 'south'  +Z
    EAST,//Side 3 'east'   +X
    WEST,//Side 4 'west'   -X
    UP,//Side 5 'top'    +Y
    DOWN//Side 6 'bottom' -Y
} Direction;

extern const ivec3 directionivec[6];
extern const vec3 directionvec[6];

Direction ivec3ToDirection(ivec3 v);
Direction getOppositeCardinalDirection(Direction dir);

#endif
