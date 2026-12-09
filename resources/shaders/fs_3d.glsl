$input v_normal, v_texcoord0, v_texcoord1, v_color0

#include <bgfx_shader.sh>

SAMPLER2D(s_texColor, 0);

uniform vec4 u_meshParams;

void main()
{
    vec3 normal = normalize(v_normal);

    vec3 light_direction = normalize(vec3(0.5, 1.0, 0.5));

    float lighting = max(dot(normal, light_direction), 0.0);
    lighting = 0.2 + lighting * 0.8;

    vec2 uv = v_texcoord0;

    if (v_texcoord1.z > 0.0 && v_texcoord1.w > 0.0)
    {
        vec2 repeatedUV = fract(v_texcoord0);

        uv = v_texcoord1.xy + repeatedUV * v_texcoord1.zw;
    }

    vec4 tex_color = texture2D(s_texColor, uv);

    gl_FragColor = vec4(
        tex_color.rgb * lighting,
        tex_color.a * u_meshParams.x
    ) * v_color0;
}