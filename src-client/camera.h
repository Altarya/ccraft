#ifndef CAMERAHED
#define CAMERAHED

#include "commonHeaders.h"

void setupOrthographicView(mat4 _view, mat4 _projection);
void setupPerspectiveView(mat4 _view, mat4 _projection, int _width, int _height);

#endif