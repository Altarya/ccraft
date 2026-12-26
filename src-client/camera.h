#ifndef CAMERAHED
#define CAMERAHED

#include "commonHeaders.h"

typedef enum {
    GAME_VIEW = 0,
    SCENE_FILL_VIEW,
    GAME_EFFECTS_VIEW,
    GUI_VIEW,
} renderView;

enum FrustumPlanes {
    LEFT_FRUSTUM = 0,
    RIGHT_FRUSTUM,
    BOTTOM_FRUSTUM,
    TOP_FRUSTUM,
    NEAR_FRUSTUM,
    FAR_FRUSTUM,
};

struct Camera {
    mat4 view, proj, hudproj, hud;
    vec3 position, direction, up, right, movement;
    float pitch, yaw, fov, aspect, zNear, zFar, sensitivity;
    bool enableHUD, isAttached, controlEnabled;
    vec4 frustum[6];
    vec3 frustumBox[2];

    float roll;
    float rollSpeed;
    float rollAngle;

    float eyeHeight;
    float eyeHeightResponse;

    float bobPhase;
    float bobWeight;
    float bobVertical;
    float bobLateral;

    float landOffset;
    float landVelocity;

    float velocityPitch;
    float velocityPitchResponse;
    float velocityPitchScale;

    float traversalOffset;
    float traversalPitch;

    float traversalTimer;
    float traversalDuration;
    float traversalAmplitude;
    float traversalRoll;
    float traversalRollAmount;

    bool traversalActive;

    float shimmyPhase;
    float shimmyWeight;
    float shimmyOffset;
    float shimmyRoll;
    bool shimmyTriggered;
};
extern struct Camera camera;

struct Camera createCamera(float fov, uint64_t frameDelta, float sensitivity);
void updateCamera(struct Camera *self, uint64_t frameDelta, int _width, int _height);
void tickCamera(vec3 position, float offset);
void setupOrthographicView(mat4 _view, mat4 _projection);
void setupPerspectiveView(mat4 _view, mat4 _projection, int _width, int _height);
void cameraUpdateEffects(float dt, float horizontalSpeed, bool grounded, bool walking, bool sprinting, bool crouching);
void cameraOnTraversalStart(float duration, bool vault);
void cameraOnLand(float impactSpeed);
void cameraOnShimmy(float distance);
double getCameraYaw(vec3 _dir);
double getCameraPitch(vec3 _dir);
void updateEffectsView();

#endif