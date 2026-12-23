#version 450
// Anti-aliased disc: uv runs from the centre (0,0) to the edge (length 1).
// Rounded-rect corners use one quadrant of it, circles the whole disc.
layout(location = 0) in vec4 v_color;
layout(location = 1) in vec2 v_uv;
layout(location = 0) out vec4 o_color;
layout(set = 2, binding = 0) uniform sampler2D u_texture;

void main() {
    float d = length(v_uv);
    float aa = max(fwidth(d), 1e-4);
    float coverage = 1.0 - smoothstep(1.0 - aa, 1.0 + aa, d);
    o_color = vec4(v_color.rgb, v_color.a * coverage * texture(u_texture, vec2(0.5)).a);
}
