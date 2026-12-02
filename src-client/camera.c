#include "camera.h"

#include "window.h"

struct Camera camera;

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

    glm_perspective(glm_rad(75.0f), (float)_width / (float)_height, 0.1f, 1000.0f, _projection);

}

struct Camera createCamera(float fov, uint64_t frameDelta, float sensitivity) {
    struct Camera self;
    glm_mat4_identity(self.hud);
    int width, height;
    SDL_GetWindowSizeInPixels(gameWindow, &width, &height);
    self.hud[0][0] = 1;
    self.hud[0][2] = -0.5;
    self.hud[1][1] = 1;
    self.hud[2][0] = -0.25;
    self.hud[2][2] = 1;
    self.hud[3][3] = 1;
    self.enableHUD = true;
    self.isAttached = true;
    self.fov = fov;
    self.aspect = ((float)width / (float)height);
    self.zNear = 0.01f;
    self.zFar = 1000.0f;
    self.sensitivity = sensitivity;
    self.pitch = 0.0f;
    self.yaw = 0.0f;
    self.controlEnabled = false;
    vec3 zero = {0, 0, 0};
    glm_vec3_copy(zero, self.position);

    updateCamera(&self, frameDelta, width, height);
    return self;
}

void updateCamera(struct Camera *self, uint64_t frameDelta, int _width, int _height) {
    self->pitch = mathshortClampFloat(self->pitch, -PI_2+0.0001, PI_2-0.0001);
    self->yaw = (self->yaw < 0 ? TAU : 0.0f) + fmodf(self->yaw, TAU);

    vec3 dir = {
        cosf(self->pitch) * sinf(self->yaw),
        sinf(self->pitch),
        cosf(self->pitch) * cosf(self->yaw)
    };
    glm_vec3_copy(dir, self->direction);
    glm_vec3_normalize(self->direction);

    glm_vec3_cross(self->direction, directionvec[UP], self->right);
    glm_vec3_normalize(self->right);

    glm_vec3_normalize(self->right);
    glm_vec3_cross(self->right, self->direction, self->up);
    glm_vec3_normalize(self->up);
    glm_mat4_identity(self->view);
    glm_mat4_identity(self->proj);

    if (self->controlEnabled) {
        float mouseMov =  (((float) frameDelta) / (self->sensitivity * 100000.0f) );
        self->pitch -= mouse.delta[1] / mouseMov;
        self->yaw -= mouse.delta[0] / mouseMov;
    }

    vec3 add;
    glm_vec3_add(self->position, self->direction, add);
    glm_lookat(self->position, add, self->up, self->view);
    self->aspect = ((float)_width / (float)_height);
    glm_perspective(glm_rad(self->fov), self->aspect, self->zNear, self->zFar, self->proj);
    glm_ortho(0.0f, (float)_width, (float)_height, 0.0f, 10000.0f, -0.01f, self->hudproj);

    mat4 viewProj;
    glm_mat4_mul(self->proj, self->view, viewProj);

    glm_frustum_planes(viewProj, self->frustum);
    vec4 box[8];
    mat4 des;
    glm_mat4_inv_fast(viewProj, des);
    glm_frustum_corners(des, box);
    glm_frustum_box(box, viewProj, self->frustumBox);
}

void tickCamera(vec3 position, float offset) {
    if(camera.isAttached == true) {
        vec3 toMove;
        glm_vec3_add(position, (vec3){0.0f, offset/2.0f, 0.0f}, toMove);
        glm_vec3_add(toMove, camera.position, camera.position);
    } else {
        glm_vec3_add(camera.position, camera.movement, camera.position);
    }
}