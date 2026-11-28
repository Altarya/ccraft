#include "camera.h"

void setupOrthographicView(mat4 _view, mat4 _projection) {
    glm_mat4_identity(_view);
    glm_ortho(0.0f, 1280.0f, 720.0f, 0.0f, -1.0f, 1.0f, _projection);
}

void setupPerspectiveView(mat4 _view, mat4 _projection, int _width, int _height) {
    glm_mat4_identity(_view);
    vec3 eye    = { 0.0f, 2.0f, 5.0f };
    vec3 center = { 0.0f, 0.0f, 0.0f };
    vec3 up     = { 0.0f, 1.0f, 0.0f };

    glm_lookat(eye, center, up, _view);

    glm_perspective(glm_rad(60.0f), (float)_width / (float)_height, 0.1f, 1000.0f, _projection);

}