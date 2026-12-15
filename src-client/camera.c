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
    struct Camera self = {0};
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
    self.roll = 0.0f;
    self.rollSpeed = 6.096f;
    self.rollAngle = glm_rad(2.0f);
    self.eyeHeight = 0.7f;
    self.eyeHeightResponse = 12.0f;
    self.velocityPitch = 0.0f;
    self.velocityPitchResponse = 6.0f;
    self.velocityPitchScale = 0.012f;
    self.traversalRoll = 0.0f;

    updateCamera(&self, frameDelta, width, height);
    return self;
}

void updateCamera(struct Camera *self, uint64_t frameDelta, int _width, int _height) {
    float dt = (float)frameDelta / 1000000000.0f;

    if (self->controlEnabled) {
        const float mouseSensitivity = self->sensitivity * 0.006f;

        self->yaw -= mouse.delta[0] * mouseSensitivity;
        self->pitch -= mouse.delta[1] * mouseSensitivity;
    }

    self->pitch = mathshortClampFloat(
        self->pitch,
        -PI_2 + 0.0001f,
        PI_2 - 0.0001f
    );

    self->yaw = fmodf(self->yaw, TAU);

    if (self->yaw < 0.0f)
        self->yaw += TAU;

    // ---- Base camera orientation ----

    vec3 dir = {
        cosf(self->pitch) * sinf(self->yaw),
        sinf(self->pitch),
        cosf(self->pitch) * cosf(self->yaw)
    };

    glm_vec3_normalize_to(dir, self->direction);

    glm_vec3_cross(
        directionvec[UP],
        self->direction,
        self->right
    );

    glm_vec3_normalize(self->right);

    glm_vec3_cross(
        self->direction,
        self->right,
        self->up
    );

    glm_vec3_normalize(self->up);

    // ---- Velocity-based camera pitch ----

    vec3 horizontalForward = {
        sinf(self->yaw),
        0.0f,
        cosf(self->yaw)
    };

    float forwardSpeed = glm_vec3_dot(
        self->movement,
        horizontalForward
    );

    float verticalSpeed = self->movement[1];

    float targetVelocityPitch =
        (forwardSpeed + verticalSpeed * 2.0f) * 0.012f;

    const float maxVelocityPitch = glm_rad(6.0f);

    targetVelocityPitch = fmaxf(
        -maxVelocityPitch,
        fminf(maxVelocityPitch, targetVelocityPitch)
    );

    float pitchAlpha = 1.0f - expf(-6.0f * dt);

    self->velocityPitch +=
        (targetVelocityPitch - self->velocityPitch) * pitchAlpha;

    // Apply pitch to a separate direction vector.
    // Keep self->direction as the original camera direction.
    float cameraPitch = self->velocityPitch + self->traversalPitch;

    float pitchC = cosf(cameraPitch);
    float pitchS = sinf(cameraPitch);

    vec3 pitchCross;
    vec3 viewDirection;

    glm_vec3_cross(
        self->right,
        self->direction,
        pitchCross
    );

    glm_vec3_scale(
        self->direction,
        pitchC,
        viewDirection
    );

    glm_vec3_muladds(
        pitchCross,
        pitchS,
        viewDirection
    );

    glm_vec3_normalize(viewDirection);

    // Recalculate up using the tilted direction.
    vec3 viewUp;

    glm_vec3_cross(
        viewDirection,
        self->right,
        viewUp
    );

    glm_vec3_normalize(viewUp);

    // ---- Camera roll ----

    float sideSpeed = -glm_vec3_dot(
        self->movement,
        self->right
    );

    float targetRoll = 0.0f;

    if (self->rollSpeed > 0.0f && self->rollAngle > 0.0f) {
        float amount = glm_clamp(
            sideSpeed / self->rollSpeed,
            -2.5f,
            2.5f
        );

        targetRoll = amount * self->rollAngle;
    }

    float rollAlpha = 1.0f - expf(-10.0f * dt);

    self->roll +=
        (targetRoll - self->roll) * rollAlpha;

    // Rotate the corrected up vector around the tilted direction.
    float finalRoll = self->roll + self->traversalRoll + self->shimmyRoll;

    float c = cosf(finalRoll);
    float s = sinf(finalRoll);

    vec3 rolledUp;
    vec3 rollCross;

    glm_vec3_cross(
        viewDirection,
        viewUp,
        rollCross
    );

    glm_vec3_scale(viewUp, c, rolledUp);

    glm_vec3_muladds(
        rollCross,
        s,
        rolledUp
    );

    glm_vec3_normalize(rolledUp);

    // ---- Camera position effects ----

    vec3 eye;
    vec3 center;

    glm_vec3_copy(self->position, eye);

    // Head bob, landing impact, and traversal.
    eye[1] +=
        self->bobVertical +
        self->landOffset +
        self->traversalOffset;

    // Horizontal head bob and shimmy sway.
    float lateralOffset =
        self->bobLateral + self->shimmyOffset;

    eye[0] += self->right[0] * lateralOffset;
    eye[2] += self->right[2] * lateralOffset;

    // Build the final view direction from the adjusted orientation.
    glm_vec3_add(eye, viewDirection, center);

    glm_lookat(
        eye,
        center,
        rolledUp,
        self->view
    );

    // ---- Projection ----

    self->aspect = (float)_width / (float)_height;

    glm_perspective(
        glm_rad(self->fov),
        self->aspect,
        self->zNear,
        self->zFar,
        self->proj
    );

    glm_ortho(
        0.0f,
        (float)_width,
        (float)_height,
        0.0f,
        10000.0f,
        -0.01f,
        self->hudproj
    );

    // ---- Frustum ----

    mat4 viewProj;

    glm_mat4_mul(
        self->proj,
        self->view,
        viewProj
    );

    glm_frustum_planes(viewProj, self->frustum);

    vec4 box[8];
    mat4 des;

    glm_mat4_inv_fast(viewProj, des);
    glm_frustum_corners(des, box);
    glm_frustum_box(box, viewProj, self->frustumBox);
}

void tickCamera(vec3 position, float offset) {
    glm_vec3_add(camera.position, position, camera.position);
}

void cameraUpdateEffects(float dt, float horizontalSpeed, bool grounded, bool walking, bool sprinting, bool crouching) {
    if (dt <= 0.0f)
        return;

    // ---- Shimmy camera animation ----

    float shimmyTarget = camera.shimmyTriggered ? 1.0f : 0.0f;

    float shimmyAlpha = 1.0f - expf(-12.0f * dt);

    camera.shimmyWeight +=
        (shimmyTarget - camera.shimmyWeight) * shimmyAlpha;

    camera.shimmyTriggered = false;

    camera.shimmyOffset =
        sinf(camera.shimmyPhase) *
        0.035f *
        camera.shimmyWeight;

    camera.shimmyRoll =
        sinf(camera.shimmyPhase + PI_2) *
        glm_rad(2.0f) *
        camera.shimmyWeight;

    // ---- Mantling / vaulting camera animation ----

    if (camera.traversalActive) {
        camera.traversalTimer += dt;

        float progress = glm_clamp(
            camera.traversalTimer / camera.traversalDuration,
            0.0f,
            1.0f
        );

        // Smooth dip and recovery.
        // Peaks halfway through the traversal.
        float envelope = sinf(glm_rad(180.0f) * progress);

        camera.traversalOffset = -camera.traversalAmplitude * envelope;

        // Slight downward camera tilt.
        camera.traversalPitch = glm_rad(8.0f) * envelope;

        if (progress >= 1.0f) {
            camera.traversalActive = false;
            camera.traversalOffset = 0.0f;
            camera.traversalPitch = 0.0f;
        }

        // Dutch angle: tilt into the climb, then level out.
        camera.traversalRoll = camera.traversalRollAmount * envelope;
    }

    // Don't allow an unusually long frame to destabilize the spring.
    if (dt > 0.1f)
        dt = 0.1f;

    // ---- Head bob ----

    float targetWeight = 0.0f;

    if (grounded && horizontalSpeed > 0.5f)
        targetWeight = 1.0f;

    float weightResponse = 1.0f - expf(-8.0f * dt);
    camera.bobWeight +=
        (targetWeight - camera.bobWeight) * weightResponse;

    if (grounded && horizontalSpeed > 0.5f) {
        // One cycle per 2.4 metres travelled.
        camera.bobPhase += horizontalSpeed * dt * (TAU / 4.8f);

        if (camera.bobPhase >= TAU)
            camera.bobPhase = fmodf(camera.bobPhase, TAU);
    }

    float amplitude = 0.04f;

    if (walking)
        amplitude *= 0.75f;

    if (sprinting)
        amplitude *= 1.15f;

    if (crouching)
        amplitude *= 0.4f;

    camera.bobVertical =
        sinf(camera.bobPhase * 2.0f) *
        amplitude *
        camera.bobWeight;

    camera.bobLateral =
        sinf(camera.bobPhase) *
        amplitude * 0.5f *
        camera.bobWeight;

    // ---- Landing spring ----

    // A damped spring returns the camera to its normal position.
    // Substeps make it stable even when frame times fluctuate.
    float remaining = dt;

    while (remaining > 0.0f) {
        float step = fminf(remaining, 1.0f / 120.0f);
        remaining -= step;

        const float stiffness = 90.0f;
        const float damping = 18.0f;

        float acceleration =
            -stiffness * camera.landOffset
            -damping * camera.landVelocity;

        camera.landVelocity += acceleration * step;
        camera.landOffset += camera.landVelocity * step;

        if (camera.landOffset < -0.25f) {
            camera.landOffset = -0.25f;

            if (camera.landVelocity < 0.0f)
                camera.landVelocity = 0.0f;
        }
    }
}

void cameraOnTraversalStart(float duration, bool vault) {
    camera.traversalTimer = 0.0f;
    camera.traversalDuration = fmaxf(duration, 0.01f);

    // Vaulting is a little more pronounced than mantling.
    camera.traversalAmplitude = vault ? 0.28f : 0.18f;

    camera.traversalActive = true;
    camera.traversalOffset = 0.0f;
    camera.traversalPitch = 0.0f;

    camera.traversalRollAmount = glm_rad(vault ? 12.0f : 9.0f);
}

void cameraOnLand(float impactSpeed) {
    if (impactSpeed <= 0.0f)
        return;

    // Limit the effect so unusually large falls don't produce
    // excessively violent camera movement.
    impactSpeed = fminf(impactSpeed, 20.0f);

    // A downward impulse. The spring will subsequently bounce back.
    camera.landVelocity -= impactSpeed * 0.24f;
}

double getCameraYaw(vec3 _dir) {
    return glm_deg(atan2f(_dir[0], -_dir[2]));
}

double getCameraPitch(vec3 _dir) {
    return glm_deg(asinf(-_dir[1]));
}

void updateEffectsView() {
    mat4 relativeView;
    mat4 effectsProjection;

    glm_mat4_copy(camera.view, relativeView);

    relativeView[3][0] = 0.0f;
    relativeView[3][1] = 0.0f;
    relativeView[3][2] = 0.0f;

    glm_perspective(
        glm_rad(camera.fov),
        camera.aspect,
        camera.zNear,
        20000.0f,
        effectsProjection
    );

    bgfx_set_view_transform(
        GAME_EFFECTS_VIEW,
        &relativeView[0][0],
        &effectsProjection[0][0]
    );
}

void cameraOnShimmy(float distance) {
    if (distance <= 0.0001f)
        return;

    // One complete sway cycle for every 0.45 metres.
    camera.shimmyPhase += distance * (TAU / 0.45f);
    camera.shimmyPhase = fmodf(camera.shimmyPhase, TAU);

    camera.shimmyTriggered = true;
}