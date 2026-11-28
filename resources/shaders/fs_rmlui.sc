$input v_color0, v_texcoord0

#include "bgfx_shader.sh"
#include "shaderlib.sh"

SAMPLER2D(s_tex, 0);

void main()
{
    vec4 a = vec4(0.5, 0.5, 0.5, 1.0);
    gl_FragColor =
        texture2D(s_tex, v_texcoord0) * v_color0;
}