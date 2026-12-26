#include <bgfx_shader.sh>

SAMPLER2D(s_sceneColor, 0);
SAMPLER2D(s_sceneDepth, 1);

uniform vec4 u_fillParams;

// 1 - depth is proportional to 1 / distance, so bigger means nearer
float nearness(ivec2 p)
{
    ivec2 last = textureSize(s_sceneDepth, 0) - ivec2(1, 1);
    p = ivec2(clamp(p.x, 0, last.x), clamp(p.y, 0, last.y));
    return 1.0 - texelFetch(s_sceneDepth, p, 0).x;
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    ivec2 source = pixel;
    float center = nearness(pixel);
    bool found = false;

    if (u_fillParams.x > 0.5)
    {
        // A crack is farther than BOTH sides, and at most 2 pixels wide
        float limit = center * 1.01 + 0.000001;

        for (int axis = 0; axis < 2; ++axis)
        {
            ivec2 stepDir = axis == 0 ? ivec2(1, 0) : ivec2(0, 1);

            for (int i = 1; i <= 4; ++i)
            {
                for (int j = 1; j <= 5 - i; ++j) {
                    ivec2 a = pixel - stepDir * i;
                    ivec2 b = pixel + stepDir * j;

                   if (!found && nearness(a) > limit && nearness(b) > limit)
                    {
                        source = i <= j ? a : b;
                        found = true;
                    }
                }
            }
        }
    }

    //gl_FragColor = texelFetch(s_sceneColor, source, 0);
    gl_FragColor = found ? vec4(1.0, 0.0, 1.0, 1.0) : texelFetch(s_sceneColor, source, 0);
    gl_FragDepth = texelFetch(s_sceneDepth, source, 0).x;
}
