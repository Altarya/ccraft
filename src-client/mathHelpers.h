#ifndef MATHHELPERHED
#define MATHHELPERHED

#include <cglm/cglm.h>

#define PI_2 GLM_PI_2
#define PI GLM_PI
#define TAU (2 * GLM_PI)
#define radianConvFactor PI/180.0f

int mathshortMax(int a, int b);
int mathshortMin(int a, int b);
int mathshortClamp(int x, int a, int b);
int mathshortMaxA(int a, int b);
int mathshortMinA(int a, int b);
int mathshortClampA(int x, int a, int b);
float mathshortMaxFloat(float a, float b);
float mathshortMinFloat(float a, float b);
float mathshortClampFloat(float x, float a, float b);
float mathshortDegreesToRadians(float x);
int64_t floorDivInt64(int64_t value, int64_t divisor);
int64_t floorDiv32(int64_t value);
uint8_t positiveMod32(int64_t value);

#endif