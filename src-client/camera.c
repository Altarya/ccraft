#include "camera.h"

void setupSetupOrthographicView(mat4 _view, mat4 _projection) {
    glm_mat4_identity(_view);
    glm_ortho(0.0f,
        1280.0f,
        720.0f,
        0.0f,
        -1.0f,
        1.0f,
        _projection);
}