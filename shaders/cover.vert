#version 450
// 2D textured quad vertex shader for GameHub cover art (xost-compatible GLSL 450).
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec2 a_uv;
layout(location = 0) out vec2 v_uv;

// Push constant: rect = vec4(x_ndc, y_ndc, w_ndc, h_ndc) (1 float4 register).
layout(push_constant) uniform Push { vec4 rect; } pc;

void main()
{
    vec2 pos = pc.rect.xy + (a_position.xy * pc.rect.zw);
    gl_Position = vec4(pos, 0.0, 1.0);
    v_uv = a_uv;
}
