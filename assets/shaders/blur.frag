#version 450
// Soft halo from a texture's alpha (text, icons), used for glow and drop
// shadows. RADIUS (screen pixels) is defined when compiling. The quad is drawn
// RADIUS pixels larger than the image on every side, so uv runs past 0..1
// there; that border is empty space.
layout(location = 0) in vec4 v_color;
layout(location = 1) in vec2 v_uv;
layout(location = 0) out vec4 o_color;
layout(set = 2, binding = 0) uniform sampler2D u_texture;

float alpha_at(vec2 uv) {
    if (uv.x < 0.0 || uv.y < 0.0 || uv.x > 1.0 || uv.y > 1.0) return 0.0;
    return texture(u_texture, uv).a;
}

void main() {
    // uv change per screen pixel, so the blur size is the same at any scale.
    vec2 px = vec2(abs(dFdx(v_uv.x)), abs(dFdy(v_uv.y)));
    const int STEPS = 5;
    float sum = 0.0, total = 0.0;
    for (int y = -STEPS; y <= STEPS; ++y) {
        for (int x = -STEPS; x <= STEPS; ++x) {
            vec2 o = vec2(x, y) / float(STEPS);
            float r2 = dot(o, o);
            if (r2 > 1.0) continue;
            float w = exp(-3.0 * r2);
            sum += alpha_at(v_uv + o * RADIUS * px) * w;
            total += w;
        }
    }
    float a = clamp(sum / total * 2.2, 0.0, 1.0);
    o_color = vec4(v_color.rgb, v_color.a * a);
}
