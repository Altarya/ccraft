#include "player_controller.h"

#include "camera.h"
#include "debug.h"
#include "physics.h"
#include "player.h"
#include "renderer.h"
#include "terrain.h"

#include "player_controller.h"

#include "camera.h"
#include "debug.h"
#include "physics.h"
#include "player.h"
#include "renderer.h"
#include "terrain.h"

#include <cglm/cglm.h>
#include <math.h>
#include <stdbool.h>

typedef struct PlayerInput {
    float forward;
    float right;

    bool jumpHeld;
    bool jumpPressed;

    bool crouching;
    bool proneToggle;
    bool walking;
    bool sprinting;
} PlayerInput;

static PlayerInput playerInput = {0};

static bool affineTrans = true;
static bool pixelationMode = true;
static bool vertexJitter = false;

static b3Vec3 glmToB3(vec3 v)
{
    return (b3Vec3) {
        .x = v[0],
        .y = v[1],
        .z = v[2]
    };
}

void playerControllerInit(void)
{
    playerInput = (PlayerInput){0};

    affineTrans = true;
    pixelationMode = true;
    vertexJitter = false;

    rendererSetAffineTextureMapping(affineTrans);
    rendererSetUVPixelation(pixelationMode);
    rendererSetPolygonJitter(vertexJitter);
}

void playerControllerReset(void)
{
    playerInput = (PlayerInput){0};
}

void playerControllerHandleInput(const SDL_Event *event)
{
    if (!event)
        return;

    playerInput.jumpPressed = false;

    const bool *keys = SDL_GetKeyboardState(NULL);

    if (keys[SDL_SCANCODE_F1])
        camera.isAttached = !camera.isAttached;

    if (keys[SDL_SCANCODE_F2])
        terrainGenEnabled = !terrainGenEnabled;

    if (keys[SDL_SCANCODE_F3])
        player.config.auto_bhop = !player.config.auto_bhop;

    if (keys[SDL_SCANCODE_F4])
        debugWireframe();

    if (keys[SDL_SCANCODE_F5])
        debugTextToggle();

    if (keys[SDL_SCANCODE_F6])
        affineTrans = !affineTrans;
    rendererSetAffineTextureMapping(affineTrans);

    if (keys[SDL_SCANCODE_F7])
        pixelationMode = !pixelationMode;
    rendererSetUVPixelation(pixelationMode);

    if (keys[SDL_SCANCODE_F8])
        vertexJitter = !vertexJitter;
    rendererSetPolygonJitter(vertexJitter);

    if (!camera.isAttached) {
        vec3 camPos = {0};

        if (keys[SDL_SCANCODE_W])
            glm_vec3_add(camPos, camera.direction, camPos);

        if (keys[SDL_SCANCODE_S])
            glm_vec3_sub(camPos, camera.direction, camPos);

        if (keys[SDL_SCANCODE_D])
            glm_vec3_sub(camPos, camera.right, camPos);

        if (keys[SDL_SCANCODE_A])
            glm_vec3_add(camPos, camera.right, camPos);

        if (keys[SDL_SCANCODE_SPACE])
            camPos[1] += 1.0f;

        if (
            keys[SDL_SCANCODE_LCTRL] ||
            keys[SDL_SCANCODE_RCTRL]
        ) {
            camPos[1] -= 1.0f;
        }

        if (glm_vec3_norm(camPos) > 0.0f)
            glm_vec3_normalize(camPos);

        tickCamera(camPos, 0.0f);
    }
    else {
        playerInput.forward =
            (float)keys[SDL_SCANCODE_W] -
            (float)keys[SDL_SCANCODE_S];

        playerInput.right =
            (float)keys[SDL_SCANCODE_D] -
            (float)keys[SDL_SCANCODE_A];

        playerInput.jumpHeld =
            keys[SDL_SCANCODE_SPACE];

        playerInput.crouching =
            keys[SDL_SCANCODE_LCTRL];

        playerInput.walking =
            keys[SDL_SCANCODE_LALT];

        playerInput.sprinting =
            keys[SDL_SCANCODE_LSHIFT];

        playerInput.proneToggle =
            keys[SDL_SCANCODE_Z] && !event->key.repeat;
    }
}

void playerControllerUpdate(float deltaTime)
{
    float impactSpeed = fmaxf(0.0f, -player.velocity.y);

    playerMovementUpdate(
        &player,
        deltaTime,

        playerInput.forward,
        -playerInput.right,

        glmToB3(camera.direction),
        glmToB3(camera.right),

        playerInput.jumpHeld,
        playerInput.jumpPressed,

        playerInput.crouching,
        playerInput.walking,
        playerInput.sprinting,
        playerInput.proneToggle
    );

    bool groundedNow = player.grounded;

    static bool wasGrounded = false;

    if (groundedNow && !wasGrounded)
        cameraOnLand(impactSpeed);

    wasGrounded = groundedNow;

    // Consume the one-frame input flags.
    playerInput.jumpPressed = false;
    playerInput.proneToggle = false;

    if (camera.isAttached) {
        float targetEyeHeight = player.prone
            ? 0.05f
            : player.crouching
                ? 0.1f
                : 0.7f;

        float eyeAlpha =
            1.0f - expf(-camera.eyeHeightResponse * deltaTime);

        camera.eyeHeight +=
            (targetEyeHeight - camera.eyeHeight) * eyeAlpha;

        glm_vec3_copy(
            (vec3) {
                player.position.x,
                player.position.y + camera.eyeHeight,
                player.position.z
            },
            camera.position
        );

        camera.movement[0] = player.velocity.x;
        camera.movement[1] = player.velocity.y;
        camera.movement[2] = player.velocity.z;

        float horizontalSpeed = sqrtf(
            player.velocity.x * player.velocity.x +
            player.velocity.z * player.velocity.z
        );

        cameraUpdateEffects(
            deltaTime,
            horizontalSpeed,
            groundedNow,
            playerInput.walking,
            playerInput.sprinting,
            player.crouching
        );
    }
    else {
        player.position = glmToB3(camera.position);

        camera.movement[0] = 0.0f;
        camera.movement[1] = 0.0f;
        camera.movement[2] = 0.0f;

        cameraUpdateEffects(
            deltaTime,
            0.0f,
            false,
            false,
            false,
            false
        );
    }
}