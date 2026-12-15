$input v_position, v_normal, v_texcoord0, v_texcoord1, v_texcoord2, v_color0, v_clipW, v_worldPosition

#include <bgfx_shader.sh>

SAMPLER2D(s_texColor, 0);

uniform vec4 u_meshParams;
uniform vec4 u_graphicsParams;
uniform vec4 u_portalClipPlane;
uniform vec4 u_portalClipRight;
uniform vec4 u_portalClipUp;
uniform vec4 u_portalClipCenter;

uint hashTexturePosition(ivec3 cell, uint face)
{
    uint h =
        uint(cell.x) * 0x8DA6B343u ^
        uint(cell.y) * 0xD8163841u ^
        uint(cell.z) * 0xCB1AB31Fu ^
        face * 0x165667B1u;

    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;

    return h;
}

uint getFaceIndex(vec3 normal)
{
    if (normal.x < -0.5) return 0u;
    if (normal.x >  0.5) return 1u;
    if (normal.y < -0.5) return 2u;
    if (normal.y >  0.5) return 3u;
    if (normal.z < -0.5) return 4u;

    return 5u;
}

vec2 getFaceUV(vec3 p, uint face)
{
    if (face == 0u) return vec2(-p.z, -p.y);
    if (face == 1u) return vec2( p.z, -p.y);
    if (face == 2u) return vec2( p.x, -p.z);
    if (face == 3u) return vec2( p.x,  p.z);
    if (face == 4u) return vec2( p.x, -p.y);

    return vec2(-p.x, -p.y);
}

void getBlockFaceCorners(
    ivec3 cell,
    uint face,
    out vec3 a,
    out vec3 b,
    out vec3 c,
    out vec3 d
)
{
    vec3 p = vec3(cell);

    if (face == 0u) // -X
    {
        a = p;
        b = p + vec3(0.0, 0.0, 1.0);
        c = p + vec3(0.0, 1.0, 1.0);
        d = p + vec3(0.0, 1.0, 0.0);
    }
    else if (face == 1u) // +X
    {
        a = p + vec3(1.0, 0.0, 0.0);
        b = p + vec3(1.0, 1.0, 0.0);
        c = p + vec3(1.0, 1.0, 1.0);
        d = p + vec3(1.0, 0.0, 1.0);
    }
    else if (face == 2u) // -Y
    {
        a = p;
        b = p + vec3(1.0, 0.0, 0.0);
        c = p + vec3(1.0, 0.0, 1.0);
        d = p + vec3(0.0, 0.0, 1.0);
    }
    else if (face == 3u) // +Y
    {
        a = p + vec3(0.0, 1.0, 0.0);
        b = p + vec3(0.0, 1.0, 1.0);
        c = p + vec3(1.0, 1.0, 1.0);
        d = p + vec3(1.0, 1.0, 0.0);
    }
    else if (face == 4u) // -Z
    {
        a = p;
        b = p + vec3(0.0, 1.0, 0.0);
        c = p + vec3(1.0, 1.0, 0.0);
        d = p + vec3(1.0, 0.0, 0.0);
    }
    else // +Z
    {
        a = p + vec3(0.0, 0.0, 1.0);
        b = p + vec3(1.0, 0.0, 1.0);
        c = p + vec3(1.0, 1.0, 1.0);
        d = p + vec3(0.0, 1.0, 1.0);
    }
}

vec2 projectToScreen(vec3 position)
{
    vec4 clip = mul(
        u_modelViewProj,
        vec4(position, 1.0)
    );

    float safeW = abs(clip.w) > 0.000001
        ? clip.w
        : (clip.w < 0.0 ? -0.000001 : 0.000001);

    vec2 ndc = clip.xy / safeW;

    // Apply the same limited screen precision to virtual
    // block corners and fragment positions.
    if (u_graphicsParams.z > 0.5)
    {
        vec2 viewportOrigin = u_viewRect.xy;
        vec2 viewportSize = max(u_viewRect.zw, vec2(1.0));

        vec2 pixelPosition =
            (ndc * 0.5 + 0.5) * viewportSize + viewportOrigin;

        const float subpixelPrecision = 1.333333;

        pixelPosition =
            floor(pixelPosition * subpixelPrecision + 0.5)
            / subpixelPrecision;

        ndc =
            ((pixelPosition - viewportOrigin) / viewportSize)
            * 2.0 - 1.0;
    }

    return ndc;
}

float cross2(vec2 a, vec2 b)
{
    return a.x * b.y - a.y * b.x;
}

vec3 screenBarycentric(
    vec2 p,
    vec2 a,
    vec2 b,
    vec2 c
)
{
    float denominator = cross2(b - a, c - a);

    if (abs(denominator) < 0.0000000001)
        return vec3(1.0, 0.0, 0.0);

    float wb = cross2(p - a, c - a) / denominator;
    float wc = cross2(b - a, p - a) / denominator;

    return vec3(
        1.0 - wb - wc,
        wb,
        wc
    );
}

/*
 * Reconstruct affine texture coordinates for one virtual
 * block face inside a greedy quad.
 *
 * The virtual face uses the same A-C diagonal as the
 * corresponding full-cube greedy mesh face.
 */

vec2 getVirtualBlockUV(
    vec3 position,
    vec3 normal,
    uint face,
    out vec2 perspectiveUV
)
{
    ivec3 cell = ivec3(
        floor(position - normal * 0.001)
    );

    vec3 a, b, c, d;

    getBlockFaceCorners(
        cell,
        face,
        a, b, c, d
    );

    if (face <= 1u)
    {
        a.x = position.x;
        b.x = position.x;
        c.x = position.x;
        d.x = position.x;
    }
    else if (face <= 3u)
    {
        a.y = position.y;
        b.y = position.y;
        c.y = position.y;
        d.y = position.y;
    }
    else
    {
        a.z = position.z;
        b.z = position.z;
        c.z = position.z;
        d.z = position.z;
    }

    // Get the original, signed UV coordinates.
    vec2 rawA = getFaceUV(a, face);
    vec2 rawB = getFaceUV(b, face);
    vec2 rawC = getFaceUV(c, face);
    vec2 rawD = getFaceUV(d, face);

    // Normalize the virtual face UVs to [0, 1].
    // This handles faces whose UV axes run backwards.
    vec2 uvMin = min(
        min(rawA, rawB),
        min(rawC, rawD)
    );

    vec2 uvA = rawA - uvMin;
    vec2 uvB = rawB - uvMin;
    vec2 uvC = rawC - uvMin;
    vec2 uvD = rawD - uvMin;

    // Do NOT use fract() here. It destroys the signed
    // coordinate relationship on negatively oriented faces.
    vec2 localUV = getFaceUV(position, face) - uvMin;
    perspectiveUV = localUV;

    vec2 screenA = projectToScreen(a);
    vec2 screenB = projectToScreen(b);
    vec2 screenC = projectToScreen(c);
    vec2 screenD = projectToScreen(d);

    float sideB = cross2(
        uvC - uvA,
        uvB - uvA
    );

    float sideP = cross2(
        uvC - uvA,
        localUV - uvA
    );

    // Measure the smaller projected dimension of this virtual block.
    // This captures both distance and shallow viewing angles.
    float projectedSize = min(
        min(
            length(screenB - screenA),
            length(screenC - screenB)
        ),
        min(
            length(screenD - screenC),
            length(screenA - screenD)
        )
    );

    // Preserve visible affine distortion as virtual blocks become
    // smaller on screen, without affecting neighboring blocks.
    float affineStrength = clamp(
        0.08 / max(projectedSize, 0.00001),
        1.0,
        8.0
    );

    vec2 affineUV;

    if (sideP * sideB >= 0.0)
    {
        vec3 weights = screenBarycentric(
            projectToScreen(position),
            screenA,
            screenB,
            screenC
        );

        affineUV = 
            uvA * weights.x +
            uvB * weights.y +
            uvC * weights.z;
    }
    else
    {
        vec3 weights = screenBarycentric(
            projectToScreen(position),
            screenA,
            screenC,
            screenD
        );

        affineUV = 
            uvA * weights.x +
            uvC * weights.y +
            uvD * weights.z;
    }

    return perspectiveUV + (affineUV - perspectiveUV) * affineStrength;
}

vec2 rotateTextureUV(vec2 uv, int rotation)
{
    if (rotation == 1)
        return vec2(uv.y, 1.0 - uv.x);

    if (rotation == 2)
        return vec2(1.0 - uv.x, 1.0 - uv.y);

    if (rotation == 3)
        return vec2(1.0 - uv.y, uv.x);

    return uv;
}

void main()
{
    if (dot(
        u_portalClipPlane.xyz,
        u_portalClipPlane.xyz
    ) > 0.5) {
        vec3 relativePosition =
            v_worldPosition - u_portalClipCenter.xyz;

        float distanceFromPlane = dot(
            relativePosition,
            u_portalClipPlane.xyz
        );

        float apertureX = abs(dot(
            relativePosition,
            u_portalClipRight.xyz
        ));

        float apertureY = abs(dot(
            relativePosition,
            u_portalClipUp.xyz
        ));

        bool insideAperture =
            apertureX < u_portalClipRight.w &&
            apertureY < u_portalClipUp.w;

        if (insideAperture && distanceFromPlane < -0.01)
            discard;
    }

    vec3 normal = normalize(v_normal);

    vec3 light_direction = normalize(vec3(0.5, 1.0, 0.5));

    float lighting = max(dot(normal, light_direction), 0.0);
    lighting = 0.2 + lighting * 0.8;

    float clipW = max(v_clipW, 0.000001);

    vec2 baseUV;
    vec4 atlasRect;

    if (u_graphicsParams.y > 0.5)
    {
        baseUV = v_texcoord0 / clipW;
        atlasRect = v_texcoord1 / clipW;
    }
    else
    {
        baseUV = v_texcoord0;
        atlasRect = v_texcoord1;
    }

    int textureMode = int(floor(v_texcoord2 + 0.5));
    int rotation = textureMode & 3;

    uint face = getFaceIndex(normal);

    ivec3 cell = ivec3(
        floor(v_position - normal * 0.001)
    );

    if ((textureMode & 4) != 0)
    {
        uint hash = hashTexturePosition(cell, face);
        rotation = (rotation + int(hash & 3u)) & 3;
    }

    vec2 repeatedUV;

    if (
        u_graphicsParams.y > 0.5 &&
        (textureMode & 8) != 0
    )
    {
        // Full-cube greedy face: affine mapping per virtual block.
        vec2 perspectiveUV;

        vec2 affineUV = getVirtualBlockUV(
            v_position,
            normal,
            face,
            perspectiveUV
        );

        repeatedUV = affineUV;
    }
    else
    {
        repeatedUV = fract(baseUV);
    }

    repeatedUV = rotateTextureUV(repeatedUV, rotation);

    if (u_graphicsParams.x > 0.5)
    {
        const float uvSteps = 32.0;

        repeatedUV =
            floor(repeatedUV * uvSteps + 0.5) / uvSteps;
    }

    vec2 uv = baseUV;

    if (atlasRect.z > 0.0 && atlasRect.w > 0.0)
    {
        vec2 halfTexel = 0.5 / vec2(textureSize(s_texColor, 0));

        vec2 minUV = atlasRect.xy + halfTexel;
        vec2 maxUV = atlasRect.xy + atlasRect.zw - halfTexel;

        vec2 atlasUV = clamp(
            repeatedUV,
            halfTexel / atlasRect.zw,
            vec2(1.0) - halfTexel / atlasRect.zw
        );

        uv = clamp(
            atlasRect.xy + atlasUV * atlasRect.zw,
            minUV,
            maxUV
        );
    }

    vec4 tex_color = texture2D(s_texColor, uv);

    gl_FragColor = vec4(
        tex_color.rgb * lighting,
        tex_color.a * u_meshParams.x
    ) * v_color0;
}