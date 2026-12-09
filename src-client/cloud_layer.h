#ifndef CLOUD_LAYER_H
#define CLOUD_LAYER_H

#include "renderer.h"

#define CLOUD_LAYER_HEIGHT       5000.0f
#define CLOUD_PARTICLE_COUNT     512
#define CLOUD_FIELD_SIZE         8192.0f
#define CLOUD_MIN_SIZE           120.0f
#define CLOUD_MAX_SIZE           350.0f
#define CLOUD_LAYER_COUNT        5
#define CLOUD_LAYER_THICKNESS    120.0f

extern float cloudWindSpeed;
extern vec2 cloudWindDirection;

bool cloudLayerInit(void);
void cloudLayerUpdate(float dt);
void cloudLayerRender(void);
void cloudLayerShutdown(void);

#endif