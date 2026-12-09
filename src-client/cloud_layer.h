#ifndef CLOUD_LAYER_H
#define CLOUD_LAYER_H

#include "renderer.h"

#define CLOUD_LAYER_HEIGHT     2500.0f
#define CLOUD_FIELD_SIZE       20000.0f
#define CLOUD_PARTICLE_COUNT   4096
#define CLOUD_MIN_SIZE         800.0f
#define CLOUD_MAX_SIZE         5000.0f
#define CLOUD_LAYER_COUNT      5
#define CLOUD_LAYER_THICKNESS  120.0f
#define CLOUD_PARTICLE_FADE_DISTANCE       2000.0f
#define CLOUD_PARTICLE_UNDERGROUND_START  -16.0f
#define CLOUD_PARTICLE_UNDERGROUND_END    -192.0f

extern float cloudWindSpeed;
extern vec2 cloudWindDirection;

bool cloudLayerInit(void);
void cloudLayerUpdate(float dt);
void cloudLayerRender(void);
void cloudLayerShutdown(void);

#endif