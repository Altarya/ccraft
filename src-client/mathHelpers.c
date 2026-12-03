#include "mathHelpers.h"

int mathshortMax(int a, int b) {
    return a > b ? a : b;
}

int mathshortMin(int a, int b) {
    return a < b ? a : b;
}

int mathshortClamp(int x, int a, int b) {
    return mathshortMax(a, mathshortMin(b, x));
}

int mathshortMaxA(int a, int b) {
    if (b > a)
    {
        b = a;
    }
    return b;
}

int mathshortMinA(int a, int b) {
    if (b < a)
    {
        b = a;
    }
    return b;
}

int mathshortClampA(int x, int a, int b) {
    return mathshortMaxA(a, mathshortMinA(b, x));
}

float mathshortMaxFloat(float a, float b) {
    return a > b ? a : b;
}

float mathshortMinFloat(float a, float b) {
    return a < b ? a : b;
}

float mathshortClampFloat(float x, float a, float b) {
    return mathshortMaxFloat(a, mathshortMinFloat(b, x));
}

float mathshortDegreesToRadians(float x) {
    return x * radianConvFactor;
}

int64_t floorDivInt64(int64_t value, int64_t divisor) {
    int64_t quotient = value / divisor;
    int64_t remainder = value % divisor;

    if (remainder < 0)
        --quotient;

    return quotient;
}

int64_t floorDiv32(int64_t value) {
    return floorDivInt64(value, 32);
}

uint8_t positiveMod32(int64_t value) {
    int64_t remainder = value % 32;

    if (remainder < 0)
        remainder += 32;

    return (uint8_t)remainder;
}