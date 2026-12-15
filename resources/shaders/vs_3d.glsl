$input a_position, a_normal, a_texcoord0, a_texcoord1, a_texcoord2, a_color0
$output v_position, v_normal, v_texcoord0, v_texcoord1, v_texcoord2, v_color0, v_clipW, v_worldPosition

#include <bgfx_shader.sh>

uniform vec4 u_graphicsParams;

void main()
{
    vec4 clipPosition = mul(
        u_modelViewProj,
        vec4(a_position, 1.0)
    );

    vec4 worldPosition = mul(
        u_model[0],
        vec4(a_position, 1.0)
    );

    v_worldPosition = worldPosition.xyz;

    // Simulate limited PS1-style subpixel vertex precision.
    if (u_graphicsParams.z > 0.5)
    {
        vec2 viewportSize = max(u_viewRect.zw, vec2(1.0));

        vec2 ndc = clipPosition.xy / clipPosition.w;

        vec2 pixelPosition =
            (ndc * 0.5 + 0.5) * viewportSize;

        const float subpixelPrecision = 1.333333;

        pixelPosition =
            floor(pixelPosition * subpixelPrecision + 0.5)
            / subpixelPrecision;

        ndc = (pixelPosition / viewportSize) * 2.0 - 1.0;

        clipPosition.xy = ndc * clipPosition.w;
    }

    gl_Position = clipPosition;

    v_position = a_position;
    v_normal = a_normal;

    float clipW = gl_Position.w;

    if (u_graphicsParams.y > 0.5)
    {
        v_texcoord0 = a_texcoord0 * clipW;
        v_texcoord1 = a_texcoord1 * clipW;
        v_clipW = clipW;
    }
    else
    {
        v_texcoord0 = a_texcoord0;
        v_texcoord1 = a_texcoord1;
        v_clipW = 1.0;
    }

    v_texcoord2 = a_texcoord2;
    v_color0 = a_color0;
}
