$input a_position, a_normal, a_texcoord0, a_texcoord1, a_texcoord2, a_color0
$output v_position, v_normal, v_texcoord0, v_texcoord1, v_texcoord2, v_color0, v_clipW

#include <bgfx_shader.sh>

uniform vec4 u_graphicsParams;

void main()
{
    gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));

    v_position = a_position;
    v_normal = a_normal;

    float clipW = gl_Position.w;

    if (u_graphicsParams.y > 0.5)
    {
        // Prepare UVs for affine (non-perspective-correct) interpolation.
        v_texcoord0 = a_texcoord0 * clipW;
        v_texcoord1 = a_texcoord1 * clipW;
        v_clipW = clipW;
    }
    else
    {
        // Normal perspective-correct interpolation.
        v_texcoord0 = a_texcoord0;
        v_texcoord1 = a_texcoord1;
        v_clipW = 1.0;
    }

    v_texcoord2 = a_texcoord2;
    v_color0 = a_color0;
}
