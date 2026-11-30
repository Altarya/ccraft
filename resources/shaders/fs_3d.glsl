$input v_normal, v_texcoord0, v_color0

#include <bgfx_shader.sh>

SAMPLER2D(s_texColor, 0);

void main()
{
    vec3 normal = normalize(v_normal);

    vec3 light_direction = normalize(vec3(0.5, 1.0, 0.5));

    float lighting = max(dot(normal, light_direction), 0.0);
    lighting = 0.2 + lighting * 0.8;

    vec4 tex_color = texture2D(s_texColor, v_texcoord0);

    gl_FragColor = vec4(
        tex_color.rgb * lighting,
        tex_color.a
    ) * v_color0;
}