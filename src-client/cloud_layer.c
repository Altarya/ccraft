#include "cloud_layer.h"

#include <math.h>
#include <string.h>

float cloudWindSpeed = 2.0f;
vec2 cloudWindDirection = { 1.0f, 0.0f };

static GPUMesh cloudMesh = {0};
static GPUTexture cloudTexture = {
    .handle = { .idx = UINT16_MAX },
    .width = 0,
    .height = 0
};

static bool cloudInitialized = false;

static vec2 cloudOffset = { 0.0f, 0.0f };

static float random01(uint32_t *state)
{
    *state ^= *state << 13;
    *state ^= *state >> 17;
    *state ^= *state << 5;

    return (float)(*state & 0x00FFFFFFu) /
           (float)0x01000000u;
}

static float randomRange(
    uint32_t *state,
    float minimum,
    float maximum
) {
    return minimum + random01(state) * (maximum - minimum);
}

static void createCloudQuad(
    Mesh *mesh,
    uint32_t index,
    float x,
    float y,
    float z,
    float width,
    float depth,
    float rotation
) {
    const float c = cosf(rotation);
    const float s = sinf(rotation);

    const float halfWidth = width * 0.5f;
    const float halfDepth = depth * 0.5f;

    const float localX[4] = {
        -halfWidth,
         halfWidth,
         halfWidth,
        -halfWidth
    };

    const float localZ[4] = {
        -halfDepth,
        -halfDepth,
         halfDepth,
         halfDepth
    };

    const float u[4] = { 0.0f, 1.0f, 1.0f, 0.0f };
    const float v[4] = { 0.0f, 0.0f, 1.0f, 1.0f };

    const uint32_t vertexBase = index * 4;
    const uint32_t indexBase = index * 12;

    for (uint32_t i = 0; i < 4; ++i) {
        float rx = localX[i] * c - localZ[i] * s;
        float rz = localX[i] * s + localZ[i] * c;

        mesh->vertices[vertexBase + i] = (Vertex3D) {
            .x = x + rx,
            .y = y,
            .z = z + rz,

            .nx = 0.0f,
            .ny = 1.0f,
            .nz = 0.0f,

            .u = u[i],
            .v = v[i],

            .atlasU = 0.0f,
            .atlasV = 0.0f,
            .atlasWidth = 1.0f,
            .atlasHeight = 1.0f,

            .r = 1.0f,
            .g = 1.0f,
            .b = 1.0f,
            .a = 1.0f
        };
    }

    /*
     * Front-facing triangles.
     */
    mesh->indices[indexBase + 0] = vertexBase + 0;
    mesh->indices[indexBase + 1] = vertexBase + 2;
    mesh->indices[indexBase + 2] = vertexBase + 1;

    mesh->indices[indexBase + 3] = vertexBase + 0;
    mesh->indices[indexBase + 4] = vertexBase + 3;
    mesh->indices[indexBase + 5] = vertexBase + 2;

    /*
     * Reverse winding for the opposite side.
     */
    mesh->indices[indexBase + 6] = vertexBase + 1;
    mesh->indices[indexBase + 7] = vertexBase + 2;
    mesh->indices[indexBase + 8] = vertexBase + 0;

    mesh->indices[indexBase + 9] = vertexBase + 2;
    mesh->indices[indexBase + 10] = vertexBase + 3;
    mesh->indices[indexBase + 11] = vertexBase + 0;
}

static float cloudSmoothstep(
    float edge0,
    float edge1,
    float value
) {
    float t = (value - edge0) / (edge1 - edge0);

    t = fmaxf(0.0f, fminf(1.0f, t));

    return t * t * (3.0f - 2.0f * t);
}

bool cloudLayerInit()
{
    if (cloudInitialized)
        return true;

    SDL_Log("Initializing cloud particle layer...");

    const uint32_t vertexCount = CLOUD_PARTICLE_COUNT * 4;
    const uint32_t indexCount = CLOUD_PARTICLE_COUNT * 12;

    Mesh mesh = {0};

    mesh.vertices = SDL_calloc(
        vertexCount,
        sizeof(Vertex3D)
    );

    mesh.indices = SDL_malloc(
        indexCount * sizeof(uint32_t)
    );

    if (!mesh.vertices || !mesh.indices) {
        SDL_free(mesh.vertices);
        SDL_free(mesh.indices);
        return false;
    }

    mesh.vertexCount = vertexCount;
    mesh.indexCount = indexCount;

    uint32_t randomState = 0xA17C9E31u;

    for (uint32_t i = 0; i < CLOUD_PARTICLE_COUNT; ++i) {
        float x = randomRange(
            &randomState,
            -CLOUD_FIELD_SIZE * 0.5f,
             CLOUD_FIELD_SIZE * 0.5f
        );

        float z = randomRange(
            &randomState,
            -CLOUD_FIELD_SIZE * 0.5f,
             CLOUD_FIELD_SIZE * 0.5f
        );

        float width = randomRange(
            &randomState,
            CLOUD_MIN_SIZE,
            CLOUD_MAX_SIZE
        );

        float depth = width * randomRange(
            &randomState,
            0.65f,
            1.4f
        );

        float rotation = randomRange(
            &randomState,
            0.0f,
            6.28318530718f
        );

        /*
         * Distribute the clouds across several horizontal sheets.
         */
        uint32_t layer = i % CLOUD_LAYER_COUNT;

        float layerHeight =
            (float)layer * CLOUD_LAYER_THICKNESS;

        float verticalVariation = randomRange(
            &randomState,
            -CLOUD_LAYER_THICKNESS * 0.25f,
             CLOUD_LAYER_THICKNESS * 0.25f
        );

        createCloudQuad(
            &mesh,
            i,
            x,
            layerHeight + verticalVariation,
            z,
            width,
            depth,
            rotation
        );
    }

    if (!rendererLoadTexture(
        &cloudTexture,
        "resources/textures/sky/cloud.webp"
    )) {
        SDL_Log("Failed to load cloud.png.");

        SDL_free(mesh.vertices);
        SDL_free(mesh.indices);

        return false;
    }

    if (!rendererUploadMesh(&cloudMesh, &mesh)) {
        SDL_Log("Failed to upload cloud particle mesh.");

        rendererDestroyTexture(&cloudTexture);

        SDL_free(mesh.vertices);
        SDL_free(mesh.indices);

        return false;
    }

    SDL_free(mesh.vertices);
    SDL_free(mesh.indices);

    cloudOffset[0] = 0.0f;
    cloudOffset[1] = 0.0f;

    cloudInitialized = true;

    SDL_Log(
        "Cloud particle layer initialized (%u particles).",
        CLOUD_PARTICLE_COUNT
    );

    return true;
}

void cloudLayerUpdate(float dt)
{
    if (!cloudInitialized || dt <= 0.0f)
        return;

    vec2 direction = {
        cloudWindDirection[0],
        cloudWindDirection[1]
    };

    float length = glm_vec2_norm(direction);

    if (length <= 0.0001f)
        return;

    glm_vec2_scale(direction, 1.0f / length, direction);

    cloudOffset[0] +=
        direction[0] * cloudWindSpeed * dt;

    cloudOffset[1] +=
        direction[1] * cloudWindSpeed * dt;

    const float halfField = CLOUD_FIELD_SIZE * 0.5f;

    cloudOffset[0] = fmodf(
        cloudOffset[0] + halfField,
        CLOUD_FIELD_SIZE
    );

    cloudOffset[1] = fmodf(
        cloudOffset[1] + halfField,
        CLOUD_FIELD_SIZE
    );

    if (cloudOffset[0] < 0.0f)
        cloudOffset[0] += CLOUD_FIELD_SIZE;

    if (cloudOffset[1] < 0.0f)
        cloudOffset[1] += CLOUD_FIELD_SIZE;

    cloudOffset[0] -= halfField;
    cloudOffset[1] -= halfField;
}

void cloudLayerRender(void)
{
    if (!cloudInitialized)
        return;

    vec3 cameraPosition;
    glm_vec3_copy(camera.position, cameraPosition);

    // Include camera movement offsets.
    cameraPosition[1] +=
        camera.bobVertical +
        camera.landOffset +
        camera.traversalOffset;

    cameraPosition[0] += camera.right[0] * camera.bobLateral;
    cameraPosition[2] += camera.right[2] * camera.bobLateral;

    /*
     * Fade out when approaching the cloud terrain.
     *
     * Fully visible below CLOUD_LAYER_HEIGHT -
     * CLOUD_PARTICLE_FADE_DISTANCE.
     *
     * Completely invisible at CLOUD_LAYER_HEIGHT
     * and above.
     */
    const float cloudFadeStart =
        CLOUD_LAYER_HEIGHT - CLOUD_PARTICLE_FADE_DISTANCE;

    const float cloudFade = 1.0f - cloudSmoothstep(
        cloudFadeStart,
        CLOUD_LAYER_HEIGHT,
        cameraPosition[1]
    );

    /*
     * Fade out when descending underground.
     *
     * Fully invisible at CLOUD_PARTICLE_UNDERGROUND_END
     * and fully visible at CLOUD_PARTICLE_UNDERGROUND_START.
     */
    const float undergroundFade = cloudSmoothstep(
        CLOUD_PARTICLE_UNDERGROUND_END,
        CLOUD_PARTICLE_UNDERGROUND_START,
        cameraPosition[1]
    );

    /*
     * Both conditions must permit visibility.
     */
    const float alpha = cloudFade * undergroundFade;

    if (alpha <= 0.001f)
        return;

    // Keep the cloud field centered around the player.
    vec3 position = {
        cloudOffset[0] - cameraPosition[0],
        CLOUD_LAYER_HEIGHT - cameraPosition[1],
        cloudOffset[1] - cameraPosition[2]
    };

    vec3 rotation = { 0.0f, 0.0f, 0.0f };
    vec3 scale = { 1.0f, 1.0f, 1.0f };

    mat4 transform;
    transformMesh(transform, position, rotation, scale);

    rendererDrawMeshTranslucentAlpha(
        &cloudMesh,
        basicProgram,
        GAME_EFFECTS_VIEW,
        transform,
        &cloudTexture,
        alpha
    );
}

void cloudLayerShutdown(void)
{
    if (!cloudInitialized)
        return;

    rendererDestroyMesh(&cloudMesh);
    rendererDestroyTexture(&cloudTexture);

    cloudOffset[0] = 0.0f;
    cloudOffset[1] = 0.0f;

    cloudInitialized = false;

    SDL_Log("Cloud particle layer shut down.");
}