#ifndef CLOUD_COVER_H
#define CLOUD_COVER_H

#include "renderer.h"

#define CLOUD_COVER_HEIGHT     2500.0f
#define CLOUD_FIELD_SIZE       20000.0f
#define CLOUD_PARTICLE_COUNT   4096
#define CLOUD_MIN_SIZE         800.0f
#define CLOUD_MAX_SIZE         5000.0f
#define CLOUD_COVER_COUNT      5
#define CLOUD_COVER_THICKNESS  120.0f
#define CLOUD_PARTICLE_FADE_DISTANCE       2000.0f
#define CLOUD_PARTICLE_UNDERGROUND_START  -16.0f
#define CLOUD_PARTICLE_UNDERGROUND_END    -192.0f

extern float cloudWindSpeed;
extern vec2 cloudWindDirection;

bool cloudCoverInit();
void cloudCoverUpdate(float dt);
void cloudCoverRender();
void cloudCoverShutdown();

#endif