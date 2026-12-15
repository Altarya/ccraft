$input v_position, v_normal, v_texcoord0, v_texcoord1, v_texcoord2, v_color0, v_clipW

#include <bgfx_shader.sh>

SAMPLER2D(s_texColor, 0);

uniform vec4 u_meshParams;
uniform vec4 u_graphicsParams;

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
    vec3 normal = normalize(v_normal);

    vec3 light_direction = normalize(vec3(0.5, 1.0, 0.5));

    float lighting = max(dot(normal, light_direction), 0.0);
    lighting = 0.2 + lighting * 0.8;

    vec2 baseUV;
    vec4 atlasRect;

    if (u_graphicsParams.y > 0.5)
    {
        // Recover affine-interpolated UVs.
        float clipW = max(v_clipW, 0.000001);

        baseUV = v_texcoord0 / clipW;
        atlasRect = v_texcoord1 / clipW;
    }
    else
    {
        baseUV = v_texcoord0;
        atlasRect = v_texcoord1;
    }

    vec2 repeatedUV = fract(baseUV);

    int textureMode = int(floor(v_texcoord2 + 0.5));
    int rotation = textureMode & 3;

    if ((textureMode & 4) != 0)
    {
        ivec3 cell = ivec3(
            floor(v_position - normal * 0.001)
        );

        uint face = getFaceIndex(normal);
        uint hash = hashTexturePosition(cell, face);

        rotation = (rotation + int(hash & 3u)) & 3;
    }

    repeatedUV = rotateTextureUV(repeatedUV, rotation);

    if (u_graphicsParams.x > 0.5)
    {
        const float uvSteps = 16.0;

        repeatedUV =
            floor(repeatedUV * uvSteps + 0.5) / uvSteps;
    }

    vec2 uv = baseUV;

    if (atlasRect.z > 0.0 && atlasRect.w > 0.0)
    {
        uv =
            atlasRect.xy +
            repeatedUV * atlasRect.zw;
    }

    vec4 tex_color = texture2D(s_texColor, uv);

    gl_FragColor = vec4(
        tex_color.rgb * lighting,
        tex_color.a * u_meshParams.x
    ) * v_color0;
}
